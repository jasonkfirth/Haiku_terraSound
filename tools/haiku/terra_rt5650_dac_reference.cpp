/*
    Project: Haiku Terra Sound
    --------------------------

    File: terra_rt5650_dac_reference.cpp

    Purpose:

        Pulse the Linux-defined RT5650 DAC reference onto the codec's IF1
        transmit path during an already active Terra playback stream.

    Responsibilities:

        - confirm the exact Terra RT5650 identity and playback state
        - save the complete TDM Control 2 register
        - select DAC_REF in the first IF1 transmit position with a masked value
        - verify the diagnostic value and the exact saved-value restoration
        - keep the diagnostic interval strictly bounded

    This file intentionally does NOT contain:

        - Intel SST firmware loading or IPC
        - playback stream creation
        - headphone mixer or power changes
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
/* RT5650 register and state constants                                       */
/* ------------------------------------------------------------------------- */

enum {
	RT5650_AD_DA_MIXER = 0x29,
	RT5650_STO_DAC_MIXER = 0x2a,
	RT5650_PWR_DIG1 = 0x61,
	RT5650_PWR_DIG2 = 0x62,
	RT5650_I2S1_SDP = 0x70,
	RT5650_TDM_CTRL1 = 0x77,
	RT5650_TDM_CTRL2 = 0x78,
	RT5650_GLB_CLK = 0x80,
	RT5650_ASRC1 = 0x83,
	RT5650_VENDOR_ID1 = 0xfe,
	RT5650_VENDOR_ID2 = 0xff
};

/*
    Linux rt5645.c defines TDM_CTRL2[4:0] value 12 as:

        DAC_REF / IF_ADC1 / IF_ADC2 / Null

    Terra uses four 24-bit IF1 slots. Placing DAC_REF first makes it observable
    on the active SSP2 receive-data pin without powering the analog ADC path.
*/
#define RT5650_IF1_TRANSMIT_SOURCE_MASK 0x001fU
#define RT5650_IF1_TRANSMIT_DAC_REFERENCE 0x000cU

#define RT5650_VENDOR_REALTEK 0x10ecU
#define RT5650_DEVICE_ID 0x6419U
#define RT5650_DIAGNOSTIC_HOLD_US 750000U

/*
    These masks are the exact values already established by the R72 playback
    audit. The helper refuses to alter TDM_CTRL2 unless playback has powered
    I2S1, both stereo DAC channels, the stereo DAC filter, and the playback
    ASRC while retaining the Terra AIF1/TDM/PLL format.
*/
#define RT5650_PLAYBACK_DIG1_MASK 0x9800U
#define RT5650_STEREO_DAC_FILTER_POWER 0x0800U
#define RT5650_I2S1_TERRA_MASK 0x8133U
#define RT5650_I2S1_TERRA_VALUE 0x8123U
#define RT5650_TDM1_TERRA_MASK 0x8ff0U
#define RT5650_TDM1_TERRA_VALUE 0x85a0U
#define RT5650_SYSCLK_SOURCE_MASK 0xc000U
#define RT5650_SYSCLK_PLL1 0x4000U
#define RT5650_PLAYBACK_ASRC_POWER 0x0c00U
#define RT5650_DAC1_MUTE_MASK 0x4040U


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
read_required_register(int fd, i2c_addr address, uint8_t reg, uint16_t* value,
	const char* name)
{
	int status = read_codec_register(fd, address, reg, value);

	if (status != 0) {
		fprintf(stderr, "%s read failed: %s (%d)\n", name, strerror(status),
			status);
	}

	return status;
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
	uint16_t adDaMixer;
	uint16_t asrc1;
	uint16_t digitalPower1;
	uint16_t digitalPower2;
	uint16_t globalClock;
	uint16_t i2s1;
	uint16_t stereoDacMixer;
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
	READ_REQUIRED(RT5650_AD_DA_MIXER, adDaMixer, "AD_DA_MIXER");
	READ_REQUIRED(RT5650_STO_DAC_MIXER, stereoDacMixer, "STO_DAC_MIXER");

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
			RT5650_STEREO_DAC_FILTER_POWER)
		|| !masked_value_matches(adDaMixer, RT5650_DAC1_MUTE_MASK, 0)
		|| !masked_value_matches(stereoDacMixer, RT5650_DAC1_MUTE_MASK, 0)) {
		fprintf(stderr,
			"playback-state gate failed: i2s1=0x%04x tdm1=0x%04x "
			"clock=0x%04x asrc1=0x%04x dig1=0x%04x dig2=0x%04x "
			"ad_da=0x%04x sto_dac=0x%04x\n",
			i2s1, tdmControl1, globalClock, asrc1, digitalPower1,
			digitalPower2, adDaMixer, stereoDacMixer);
		return EBUSY;
	}

	printf("TERRA_DAC_REFERENCE_PLAYBACK_CONFIRMED "
		"i2s1=0x%04x tdm1=0x%04x dig1=0x%04x dig2=0x%04x\n",
		i2s1, tdmControl1, digitalPower1, digitalPower2);
	return 0;
}


/* ------------------------------------------------------------------------- */
/* Bounded DAC reference pulse                                               */
/* ------------------------------------------------------------------------- */

static int
restore_tdm_control2(int fd, i2c_addr address, uint16_t saved)
{
	uint16_t actual;
	int status;

	status = write_codec_register(fd, address, RT5650_TDM_CTRL2, saved);
	if (status != 0) {
		fprintf(stderr, "TDM_CTRL2 restore write failed: %s (%d)\n",
			strerror(status), status);
		return status;
	}

	status = read_codec_register(fd, address, RT5650_TDM_CTRL2, &actual);
	if (status != 0) {
		fprintf(stderr, "TDM_CTRL2 restore read failed: %s (%d)\n",
			strerror(status), status);
		return status;
	}
	if (actual != saved) {
		fprintf(stderr,
			"TDM_CTRL2 restore mismatch: expected=0x%04x actual=0x%04x\n",
			saved, actual);
		return EIO;
	}

	printf("TERRA_DAC_REFERENCE_RESTORED value=0x%04x\n", actual);
	return 0;
}


static int
pulse_dac_reference(int fd, i2c_addr address)
{
	uint16_t active;
	uint16_t actual;
	uint16_t saved;
	int operationStatus = 0;
	int restoreStatus;
	int status;
	bool writeAttempted = false;

	status = read_required_register(fd, address, RT5650_TDM_CTRL2, &saved,
		"TDM_CTRL2");
	if (status != 0)
		return status;
	if ((saved & RT5650_IF1_TRANSMIT_SOURCE_MASK) != 0) {
		fprintf(stderr,
			"unexpected active IF1 transmit source: TDM_CTRL2=0x%04x\n",
			saved);
		return EBUSY;
	}

	active = static_cast<uint16_t>(
		(saved & ~RT5650_IF1_TRANSMIT_SOURCE_MASK)
		| RT5650_IF1_TRANSMIT_DAC_REFERENCE);
	writeAttempted = true;
	status = write_codec_register(fd, address, RT5650_TDM_CTRL2, active);
	if (status != 0) {
		fprintf(stderr, "TDM_CTRL2 diagnostic write failed: %s (%d)\n",
			strerror(status), status);
		operationStatus = status;
		goto restore;
	}

	status = read_codec_register(fd, address, RT5650_TDM_CTRL2, &actual);
	if (status != 0) {
		fprintf(stderr, "TDM_CTRL2 diagnostic read failed: %s (%d)\n",
			strerror(status), status);
		operationStatus = status;
		goto restore;
	}
	if (actual != active) {
		fprintf(stderr,
			"TDM_CTRL2 diagnostic mismatch: expected=0x%04x actual=0x%04x\n",
			active, actual);
		operationStatus = EIO;
		goto restore;
	}

	printf("TERRA_DAC_REFERENCE_ENABLED saved=0x%04x active=0x%04x "
		"hold_us=%u\n", saved, actual, RT5650_DIAGNOSTIC_HOLD_US);
	fflush(stdout);

	/* snooze returns a Haiku status directly; it does not set errno. */
	operationStatus = snooze(RT5650_DIAGNOSTIC_HOLD_US);
	if (operationStatus != B_OK) {
		fprintf(stderr, "diagnostic hold interrupted: %s (%d)\n",
			strerror(operationStatus), operationStatus);
	}

restore:
	if (!writeAttempted)
		return operationStatus;

	restoreStatus = restore_tdm_control2(fd, address, saved);
	if (operationStatus != 0)
		return operationStatus;
	return restoreStatus;
}


/* ------------------------------------------------------------------------- */
/* Program entry                                                             */
/* ------------------------------------------------------------------------- */

int
main(void)
{
	const char* busPath = "/dev/bus/i2c/1/bus_raw";
	const i2c_addr address = 0x1a;
	int closeStatus;
	int fd;
	int status;

	setvbuf(stdout, NULL, _IONBF, 0);
	setvbuf(stderr, NULL, _IONBF, 0);

	fd = open(busPath, O_RDWR);
	if (fd < 0) {
		status = errno;
		fprintf(stderr, "%s open failed: %s (%d)\n", busPath,
			strerror(status), status);
		return 1;
	}

	status = confirm_active_playback(fd, address);
	if (status == 0)
		status = pulse_dac_reference(fd, address);

	closeStatus = close(fd);
	if (closeStatus != 0 && status == 0) {
		status = errno;
		fprintf(stderr, "%s close failed: %s (%d)\n", busPath,
			strerror(status), status);
	}

	if (status != 0)
		return 1;

	printf("TERRA_DAC_REFERENCE_COMPLETE\n");
	return 0;
}

/* end of terra_rt5650_dac_reference.cpp */
