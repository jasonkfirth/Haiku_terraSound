/*
    Project: Haiku Terra Sound
    --------------------------

    File: terra_rt5650_dmic_headphone_loopback.cpp

    Purpose:

        Route Terra's internal RT5650 DMIC2 signal through the stereo ADC
        filter and the already powered DAC1 headphone path for one bounded
        diagnostic interval.

    Responsibilities:

        - confirm the Terra RT5650 and the active headphone playback state
        - apply the exact Linux DMIC2, stereo ADC, ASRC, and DAPM settings
        - optionally apply Linux-defined ADC boost and direct-DAC HPO routing
        - save, verify, and restore every register changed by the diagnostic
        - leave the SST firmware, SSP controller, and headphone amp untouched

    This file intentionally does NOT contain:

        - Intel SST firmware loading or IPC
        - playback stream creation
        - permanent codec policy
        - raw physical-memory access
*/


#include <OS.h>

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>


/* ------------------------------------------------------------------------- */
/* Haiku raw I2C interface                                                   */
/* ------------------------------------------------------------------------- */

typedef uint16_t i2c_addr;

enum {
	I2C_OP_READ_STOP = 1,
	I2C_OP_WRITE_STOP = 3,
	I2CEXEC = 10000
};

typedef struct i2c_ioctl_exec {
	int32_t		op;
	i2c_addr	addr;
	const void*	cmdBuffer;
	size_t		cmdLength;
	void*		buffer;
	size_t		bufferLength;
} i2c_ioctl_exec;


/* ------------------------------------------------------------------------- */
/* RT5650 register definitions                                               */
/* ------------------------------------------------------------------------- */

enum {
	RT5650_HP_VOL = 0x02,
	RT5650_ADC_BST_VOL1 = 0x1e,
	RT5650_STO1_ADC_MIXER = 0x27,
	RT5650_AD_DA_MIXER = 0x29,
	RT5650_HPO_MIXER = 0x45,
	RT5650_PWR_DIG1 = 0x61,
	RT5650_PWR_DIG2 = 0x62,
	RT5650_I2S1_SDP = 0x70,
	RT5650_DMIC_CTRL1 = 0x75,
	RT5650_TDM_CTRL1 = 0x77,
	RT5650_GLB_CLK = 0x80,
	RT5650_ASRC1 = 0x83,
	RT5650_GPIO_CTRL1 = 0xc0,
	RT5650_VENDOR_ID1 = 0xfe,
	RT5650_VENDOR_ID2 = 0xff
};

#define RT5650_VENDOR_REALTEK 0x10ecU
#define RT5650_DEVICE_ID 0x6419U
#define RT5650_DIAGNOSTIC_HOLD_US 7000000U

#define RT5650_PLAYBACK_DIG1_MASK 0x9800U
#define RT5650_STEREO_DAC_FILTER_POWER 0x0800U
#define RT5650_I2S1_TERRA_MASK 0x8133U
#define RT5650_I2S1_TERRA_VALUE 0x8123U
#define RT5650_TDM1_TERRA_MASK 0x8ff0U
#define RT5650_TDM1_TERRA_VALUE 0x85a0U
#define RT5650_SYSCLK_SOURCE_MASK 0xc000U
#define RT5650_SYSCLK_PLL1 0x4000U
#define RT5650_PLAYBACK_ASRC_POWER 0x0c00U

/*
    Linux Terra DMIC2 route

        DMIC L2/R2
          -> DMIC2
          -> Stereo1 DMIC Mux
          -> Stereo1 ADC L2/R2 Mux
          -> Sto1 ADC MIXL/R
          -> adc stereo1 filter
          -> DAC1 MIXL/R Stereo ADC Switch
          -> the normal DAC1 headphone path

    The codec already runs from a 24.576 MHz PLL. ADDA_CLK1 divides that by
    two, so rl6231_calc_dmic_clk() selects index 3, or a further divide by six.
    That produces the documented 2.048 MHz DMIC clock.
*/
#define RT5650_GPIO_DMIC_CLOCK_MASK 0x4000U
#define RT5650_GPIO_DMIC_CLOCK 0x4000U

#define RT5650_DMIC2_ROUTE_MASK 0x4ce0U
#define RT5650_DMIC2_ROUTE_VALUE 0x4c60U

#define RT5650_DMIC_STEREO_ASRC_MASK 0x0088U
#define RT5650_DMIC_STEREO_ASRC_POWER 0x0088U

/*
    The stereo ADC mixer controls are active-low.

    ADC1 is disabled, ADC2 is enabled, ADC2 selects DMIC, and the stereo DMIC
    selector chooses DMIC2. Other mixer fields retain their saved values.
*/
#define RT5650_STO1_ADC_DMIC_ROUTE_MASK 0x6960U
#define RT5650_STO1_ADC_DMIC_ROUTE_VALUE 0x4940U

#define RT5650_STO1_ADC_FILTER_POWER 0x8000U

/*
    AD_DA_MIXER bits 15 and 7 are the active-low Stereo ADC Switch controls
    for DAC1 MIXL and DAC1 MIXR. DAC1 itself remains enabled.
*/
#define RT5650_DAC1_STEREO_ADC_MUTE_MASK 0x8080U

/*
    The Linux controls expose four stereo-ADC boost steps from 0 to +36 dB.
    A diagnostic can use the highest step to make ordinary room noise from the
    internal microphones visible at the cabled headphone output. Bits outside
    the two boost fields are preserved.
*/
#define RT5650_ADC_BOOST_MASK 0xf000U
#define RT5650_ADC_BOOST_36_DB 0xf000U

/*
    Both HPO mixer switches are active-low. Linux's normal route selects HPVOL
    and mutes the parallel DAC1 input. The direct route reverses those switches
    without changing any headphone amplifier or depop state.
*/
#define RT5650_HPO_PATH_MASK 0x6000U
#define RT5650_HPO_NORMAL_VALUE 0x4000U
#define RT5650_HPO_DIRECT_DAC1_VALUE 0x2000U

#define RT5650_HP_SWITCH_MASK 0xc0c0U
#define RT5650_HP_VOLUME_MASK 0x3f3fU
#define RT5650_HP_ZERO_DB_VALUE 0x0808U


typedef struct codec_snapshot {
	uint16_t headphoneVolume;
	uint16_t adcBoostVolume1;
	uint16_t gpioControl1;
	uint16_t dmicControl1;
	uint16_t asrc1;
	uint16_t stereoAdcMixer;
	uint16_t digitalPower2;
	uint16_t adDaMixer;
	uint16_t headphoneMixer;
} codec_snapshot;


typedef struct diagnostic_options {
	bool directHeadphone;
	bool highGain;
} diagnostic_options;


/* ------------------------------------------------------------------------- */
/* Codec register access                                                     */
/* ------------------------------------------------------------------------- */

static int
read_codec_register(int fd, i2c_addr address, uint8_t reg, uint16_t* value)
{
	uint8_t buffer[2] = { 0, 0 };
	i2c_ioctl_exec exec;

	if (fd < 0 || value == NULL)
		return EINVAL;

	memset(&exec, 0, sizeof(exec));
	exec.op = I2C_OP_READ_STOP;
	exec.addr = address;
	exec.cmdBuffer = &reg;
	exec.cmdLength = sizeof(reg);
	exec.buffer = buffer;
	exec.bufferLength = sizeof(buffer);

	if (ioctl(fd, I2CEXEC, &exec, sizeof(exec)) != 0)
		return errno;

	*value = static_cast<uint16_t>((static_cast<uint16_t>(buffer[0]) << 8)
		| static_cast<uint16_t>(buffer[1]));
	return 0;
}


static int
write_codec_register(int fd, i2c_addr address, uint8_t reg, uint16_t value)
{
	uint8_t buffer[2];
	i2c_ioctl_exec exec;

	if (fd < 0)
		return EINVAL;

	buffer[0] = static_cast<uint8_t>(value >> 8);
	buffer[1] = static_cast<uint8_t>(value & 0xff);

	memset(&exec, 0, sizeof(exec));
	exec.op = I2C_OP_WRITE_STOP;
	exec.addr = address;
	exec.cmdBuffer = &reg;
	exec.cmdLength = sizeof(reg);
	exec.buffer = buffer;
	exec.bufferLength = sizeof(buffer);

	if (ioctl(fd, I2CEXEC, &exec, sizeof(exec)) != 0)
		return errno;

	return 0;
}


static int
read_required_register(int fd, i2c_addr address, uint8_t reg,
	uint16_t* value, const char* name)
{
	int status = read_codec_register(fd, address, reg, value);

	if (status != 0) {
		fprintf(stderr, "%s read failed: %s (%d)\n", name, strerror(status),
			status);
	}

	return status;
}


static int
write_and_verify_register(int fd, i2c_addr address, uint8_t reg,
	uint16_t value, const char* name)
{
	uint16_t actual;
	int status = write_codec_register(fd, address, reg, value);

	if (status != 0) {
		fprintf(stderr, "%s write failed: %s (%d)\n", name,
			strerror(status), status);
		return status;
	}

	status = read_codec_register(fd, address, reg, &actual);
	if (status != 0) {
		fprintf(stderr, "%s verify read failed: %s (%d)\n", name,
			strerror(status), status);
		return status;
	}
	if (actual != value) {
		fprintf(stderr,
			"%s verify mismatch: expected=0x%04x actual=0x%04x\n",
			name, value, actual);
		return EIO;
	}

	return 0;
}


static uint16_t
replace_masked_value(uint16_t saved, uint16_t mask, uint16_t value)
{
	return static_cast<uint16_t>((saved & static_cast<uint16_t>(~mask))
		| (value & mask));
}


/* ------------------------------------------------------------------------- */
/* Playback-state gate                                                       */
/* ------------------------------------------------------------------------- */

static bool
masked_value_matches(uint16_t actual, uint16_t mask, uint16_t expected)
{
	return (actual & mask) == (expected & mask);
}


static int
confirm_active_playback(int fd, i2c_addr address)
{
	uint16_t asrc1;
	uint16_t digitalPower1;
	uint16_t digitalPower2;
	uint16_t globalClock;
	uint16_t i2s1;
	uint16_t tdmControl1;
	uint16_t vendorId1;
	uint16_t vendorId2;

#define READ_REQUIRED(reg, value, name) \
	do { \
		int readStatus = read_required_register(fd, address, reg, &value, \
			name); \
		if (readStatus != 0) \
			return readStatus; \
	} while (0)

	READ_REQUIRED(RT5650_VENDOR_ID1, vendorId1, "VENDOR_ID1");
	READ_REQUIRED(RT5650_VENDOR_ID2, vendorId2, "VENDOR_ID2");
	if (vendorId1 != RT5650_VENDOR_REALTEK || vendorId2 != RT5650_DEVICE_ID) {
		fprintf(stderr, "unexpected codec identity: 0x%04x/0x%04x\n",
			vendorId1, vendorId2);
		return ENODEV;
	}

	READ_REQUIRED(RT5650_I2S1_SDP, i2s1, "I2S1_SDP");
	READ_REQUIRED(RT5650_TDM_CTRL1, tdmControl1, "TDM_CTRL1");
	READ_REQUIRED(RT5650_GLB_CLK, globalClock, "GLB_CLK");
	READ_REQUIRED(RT5650_ASRC1, asrc1, "ASRC1");
	READ_REQUIRED(RT5650_PWR_DIG1, digitalPower1, "PWR_DIG1");
	READ_REQUIRED(RT5650_PWR_DIG2, digitalPower2, "PWR_DIG2");

#undef READ_REQUIRED

	if (!masked_value_matches(i2s1, RT5650_I2S1_TERRA_MASK,
			RT5650_I2S1_TERRA_VALUE)
		|| !masked_value_matches(tdmControl1, RT5650_TDM1_TERRA_MASK,
			RT5650_TDM1_TERRA_VALUE)
		|| !masked_value_matches(globalClock, RT5650_SYSCLK_SOURCE_MASK,
			RT5650_SYSCLK_PLL1)
		|| !masked_value_matches(asrc1, RT5650_PLAYBACK_ASRC_POWER,
			RT5650_PLAYBACK_ASRC_POWER)
		|| !masked_value_matches(digitalPower1, RT5650_PLAYBACK_DIG1_MASK,
			RT5650_PLAYBACK_DIG1_MASK)
		|| !masked_value_matches(digitalPower2,
			RT5650_STEREO_DAC_FILTER_POWER,
			RT5650_STEREO_DAC_FILTER_POWER)) {
		fprintf(stderr,
			"playback-state gate failed: i2s1=0x%04x tdm1=0x%04x "
			"clock=0x%04x asrc1=0x%04x dig1=0x%04x dig2=0x%04x\n",
			i2s1, tdmControl1, globalClock, asrc1, digitalPower1,
			digitalPower2);
		return EBUSY;
	}

	printf("TERRA_DMIC_HP_PLAYBACK_CONFIRMED "
		"i2s1=0x%04x tdm1=0x%04x dig1=0x%04x dig2=0x%04x\n",
		i2s1, tdmControl1, digitalPower1, digitalPower2);
	return 0;
}


/* ------------------------------------------------------------------------- */
/* Bounded DMIC2 to headphone route                                          */
/* ------------------------------------------------------------------------- */

static int
read_snapshot(int fd, i2c_addr address, codec_snapshot* snapshot)
{
	if (snapshot == NULL)
		return EINVAL;

#define READ_SNAPSHOT(reg, field, name) \
	do { \
		int readStatus = read_required_register(fd, address, reg, \
			&snapshot->field, name); \
		if (readStatus != 0) \
			return readStatus; \
	} while (0)

	READ_SNAPSHOT(RT5650_HP_VOL, headphoneVolume, "HP_VOL");
	READ_SNAPSHOT(RT5650_ADC_BST_VOL1, adcBoostVolume1,
		"ADC_BST_VOL1");
	READ_SNAPSHOT(RT5650_GPIO_CTRL1, gpioControl1, "GPIO_CTRL1");
	READ_SNAPSHOT(RT5650_DMIC_CTRL1, dmicControl1, "DMIC_CTRL1");
	READ_SNAPSHOT(RT5650_ASRC1, asrc1, "ASRC1");
	READ_SNAPSHOT(RT5650_STO1_ADC_MIXER, stereoAdcMixer,
		"STO1_ADC_MIXER");
	READ_SNAPSHOT(RT5650_PWR_DIG2, digitalPower2, "PWR_DIG2");
	READ_SNAPSHOT(RT5650_AD_DA_MIXER, adDaMixer, "AD_DA_MIXER");
	READ_SNAPSHOT(RT5650_HPO_MIXER, headphoneMixer, "HPO_MIXER");

#undef READ_SNAPSHOT

	return 0;
}


static int
restore_snapshot(int fd, i2c_addr address, const codec_snapshot* snapshot)
{
	int firstError = 0;
	int status;

	if (snapshot == NULL)
		return EINVAL;

#define RESTORE_REGISTER(reg, field, name) \
	do { \
		status = write_and_verify_register(fd, address, reg, \
			snapshot->field, name); \
		if (status != 0 && firstError == 0) \
			firstError = status; \
	} while (0)

	/*
	    Return to the normal headphone path before closing the ADC-to-DAC
	    mixer and removing its source clocks and supplies. This is the reverse
	    of the Linux DAPM power-up order.
	*/
	RESTORE_REGISTER(RT5650_HPO_MIXER, headphoneMixer, "HPO_MIXER");
	RESTORE_REGISTER(RT5650_HP_VOL, headphoneVolume, "HP_VOL");
	RESTORE_REGISTER(RT5650_AD_DA_MIXER, adDaMixer, "AD_DA_MIXER");
	RESTORE_REGISTER(RT5650_PWR_DIG2, digitalPower2, "PWR_DIG2");
	RESTORE_REGISTER(RT5650_STO1_ADC_MIXER, stereoAdcMixer,
		"STO1_ADC_MIXER");
	RESTORE_REGISTER(RT5650_ADC_BST_VOL1, adcBoostVolume1,
		"ADC_BST_VOL1");
	RESTORE_REGISTER(RT5650_ASRC1, asrc1, "ASRC1");
	RESTORE_REGISTER(RT5650_DMIC_CTRL1, dmicControl1, "DMIC_CTRL1");
	RESTORE_REGISTER(RT5650_GPIO_CTRL1, gpioControl1, "GPIO_CTRL1");

#undef RESTORE_REGISTER

	if (firstError == 0) {
		printf("TERRA_DMIC_HP_RESTORED hp=0x%04x adcboost=0x%04x "
			"gpio=0x%04x dmic=0x%04x asrc1=0x%04x adcmix=0x%04x "
			"dig2=0x%04x ad_da=0x%04x hpo=0x%04x\n",
			snapshot->headphoneVolume, snapshot->adcBoostVolume1,
			snapshot->gpioControl1, snapshot->dmicControl1,
			snapshot->asrc1, snapshot->stereoAdcMixer,
			snapshot->digitalPower2, snapshot->adDaMixer,
			snapshot->headphoneMixer);
	}

	return firstError;
}


static int
run_loopback(int fd, i2c_addr address,
	const diagnostic_options* options)
{
	codec_snapshot saved;
	uint16_t active;
	int operationStatus;
	int restoreStatus;

	if (options == NULL)
		return EINVAL;

	operationStatus = read_snapshot(fd, address, &saved);
	if (operationStatus != 0)
		return operationStatus;
	if (options->directHeadphone
		&& !masked_value_matches(saved.headphoneMixer,
			RT5650_HPO_PATH_MASK, RT5650_HPO_NORMAL_VALUE)) {
		fprintf(stderr,
			"direct-path gate failed: expected HPO path=0x%04x "
			"actual=0x%04x\n", RT5650_HPO_NORMAL_VALUE,
			saved.headphoneMixer);
		return EBUSY;
	}
	if ((saved.headphoneVolume & RT5650_HP_SWITCH_MASK) != 0) {
		fprintf(stderr,
			"headphone-volume gate failed: muted channels=0x%04x\n",
			saved.headphoneVolume & RT5650_HP_SWITCH_MASK);
		return EBUSY;
	}

	active = replace_masked_value(saved.gpioControl1,
		RT5650_GPIO_DMIC_CLOCK_MASK, RT5650_GPIO_DMIC_CLOCK);
	operationStatus = write_and_verify_register(fd, address,
		RT5650_GPIO_CTRL1, active, "GPIO_CTRL1");
	if (operationStatus != 0)
		goto restore;

	active = replace_masked_value(saved.dmicControl1,
		RT5650_DMIC2_ROUTE_MASK, RT5650_DMIC2_ROUTE_VALUE);
	operationStatus = write_and_verify_register(fd, address,
		RT5650_DMIC_CTRL1, active, "DMIC_CTRL1");
	if (operationStatus != 0)
		goto restore;

	active = replace_masked_value(saved.asrc1,
		RT5650_DMIC_STEREO_ASRC_MASK, RT5650_DMIC_STEREO_ASRC_POWER);
	operationStatus = write_and_verify_register(fd, address,
		RT5650_ASRC1, active, "ASRC1");
	if (operationStatus != 0)
		goto restore;

	active = replace_masked_value(saved.stereoAdcMixer,
		RT5650_STO1_ADC_DMIC_ROUTE_MASK,
		RT5650_STO1_ADC_DMIC_ROUTE_VALUE);
	operationStatus = write_and_verify_register(fd, address,
		RT5650_STO1_ADC_MIXER, active, "STO1_ADC_MIXER");
	if (operationStatus != 0)
		goto restore;

	if (options->highGain) {
		active = replace_masked_value(saved.adcBoostVolume1,
			RT5650_ADC_BOOST_MASK, RT5650_ADC_BOOST_36_DB);
		operationStatus = write_and_verify_register(fd, address,
			RT5650_ADC_BST_VOL1, active, "ADC_BST_VOL1");
		if (operationStatus != 0)
			goto restore;

		active = replace_masked_value(saved.headphoneVolume,
			RT5650_HP_VOLUME_MASK, RT5650_HP_ZERO_DB_VALUE);
		operationStatus = write_and_verify_register(fd, address,
			RT5650_HP_VOL, active, "HP_VOL");
		if (operationStatus != 0)
			goto restore;
	}

	active = static_cast<uint16_t>(saved.digitalPower2
		| RT5650_STO1_ADC_FILTER_POWER);
	operationStatus = write_and_verify_register(fd, address,
		RT5650_PWR_DIG2, active, "PWR_DIG2");
	if (operationStatus != 0)
		goto restore;

	active = static_cast<uint16_t>(saved.adDaMixer
		& static_cast<uint16_t>(~RT5650_DAC1_STEREO_ADC_MUTE_MASK));
	operationStatus = write_and_verify_register(fd, address,
		RT5650_AD_DA_MIXER, active, "AD_DA_MIXER");
	if (operationStatus != 0)
		goto restore;

	if (options->directHeadphone) {
		active = replace_masked_value(saved.headphoneMixer,
			RT5650_HPO_PATH_MASK, RT5650_HPO_DIRECT_DAC1_VALUE);
		operationStatus = write_and_verify_register(fd, address,
			RT5650_HPO_MIXER, active, "HPO_MIXER");
		if (operationStatus != 0)
			goto restore;
	}

	printf("TERRA_DMIC_HP_ENABLED route=%s gain=%s "
		"hp=0x%04x adcboost=0x%04x hpo=0x%04x "
		"gpio=0x%04x dmic=0x%04x "
		"asrc1=0x%04x adcmix=0x%04x dig2=0x%04x ad_da=0x%04x "
		"hold_us=%u\n",
		options->directHeadphone ? "direct_dac1" : "normal_hpvol",
		options->highGain ? "adc_plus_36_hp_zero" : "saved",
		options->highGain
			? replace_masked_value(saved.headphoneVolume,
				RT5650_HP_VOLUME_MASK, RT5650_HP_ZERO_DB_VALUE)
			: saved.headphoneVolume,
		options->highGain
			? replace_masked_value(saved.adcBoostVolume1,
				RT5650_ADC_BOOST_MASK, RT5650_ADC_BOOST_36_DB)
			: saved.adcBoostVolume1,
		options->directHeadphone
			? replace_masked_value(saved.headphoneMixer,
				RT5650_HPO_PATH_MASK, RT5650_HPO_DIRECT_DAC1_VALUE)
			: saved.headphoneMixer,
		replace_masked_value(saved.gpioControl1,
			RT5650_GPIO_DMIC_CLOCK_MASK, RT5650_GPIO_DMIC_CLOCK),
		replace_masked_value(saved.dmicControl1,
			RT5650_DMIC2_ROUTE_MASK, RT5650_DMIC2_ROUTE_VALUE),
		replace_masked_value(saved.asrc1,
			RT5650_DMIC_STEREO_ASRC_MASK, RT5650_DMIC_STEREO_ASRC_POWER),
		replace_masked_value(saved.stereoAdcMixer,
			RT5650_STO1_ADC_DMIC_ROUTE_MASK,
			RT5650_STO1_ADC_DMIC_ROUTE_VALUE),
		static_cast<uint16_t>(saved.digitalPower2
			| RT5650_STO1_ADC_FILTER_POWER),
		static_cast<uint16_t>(saved.adDaMixer
			& static_cast<uint16_t>(~RT5650_DAC1_STEREO_ADC_MUTE_MASK)),
		RT5650_DIAGNOSTIC_HOLD_US);
	fflush(stdout);

	/* snooze returns a Haiku status directly; it does not set errno. */
	operationStatus = snooze(RT5650_DIAGNOSTIC_HOLD_US);
	if (operationStatus != B_OK) {
		fprintf(stderr, "diagnostic hold interrupted: %s (%d)\n",
			strerror(operationStatus), operationStatus);
	}

restore:
	restoreStatus = restore_snapshot(fd, address, &saved);
	if (operationStatus != 0)
		return operationStatus;
	return restoreStatus;
}


/* ------------------------------------------------------------------------- */
/* Program entry                                                             */
/* ------------------------------------------------------------------------- */

int
main(int argc, char** argv)
{
	const char* busPath = "/dev/bus/i2c/1/bus_raw";
	const i2c_addr address = 0x1a;
	diagnostic_options options = { false, false };
	int closeStatus;
	int fd;
	int status;

	setvbuf(stdout, NULL, _IONBF, 0);
	setvbuf(stderr, NULL, _IONBF, 0);

	for (int index = 1; index < argc; index++) {
		if (strcmp(argv[index], "--direct") == 0)
			options.directHeadphone = true;
		else if (strcmp(argv[index], "--high-gain") == 0)
			options.highGain = true;
		else {
			fprintf(stderr,
				"usage: %s [--direct] [--high-gain]\n", argv[0]);
			return 1;
		}
	}

	fd = open(busPath, O_RDWR);
	if (fd < 0) {
		status = errno;
		fprintf(stderr, "%s open failed: %s (%d)\n", busPath,
			strerror(status), status);
		return 1;
	}

	status = confirm_active_playback(fd, address);
	if (status == 0)
		status = run_loopback(fd, address, &options);

	closeStatus = close(fd);
	if (closeStatus != 0 && status == 0) {
		status = errno;
		fprintf(stderr, "%s close failed: %s (%d)\n", busPath,
			strerror(status), status);
	}

	if (status != 0)
		return 1;

	printf("TERRA_DMIC_HP_COMPLETE\n");
	return 0;
}

/* end of terra_rt5650_dmic_headphone_loopback.cpp */
