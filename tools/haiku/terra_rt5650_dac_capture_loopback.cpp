/*
    Project: Haiku Terra Sound
    --------------------------

    File: terra_rt5650_dac_capture_loopback.cpp

    Purpose:

        Route the active RT5650 DAC mixer through Linux's documented stereo
        ADC filter and back to AIF1TX for one bounded diagnostic interval.

    Responsibilities:

        - confirm the Terra RT5650 identity and active playback state
        - save every codec register changed by the diagnostic
        - enable either the DAC MIX filter or direct DAC_REF AIF1TX path
        - verify each write and restore every saved value

    This file intentionally does NOT contain:

        - Intel SST firmware loading or IPC
        - playback stream creation
        - headphone mixer or amplifier changes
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
	RT5650_AD_DA_MIXER = 0x29,
	RT5650_STO_DAC_MIXER = 0x2a,
	RT5650_DIG_MIXER = 0x2c,
	RT5650_STO1_ADC_DIG_VOL = 0x1c,
	RT5650_STO1_ADC_MIXER = 0x27,
	RT5650_PWR_DIG1 = 0x61,
	RT5650_PWR_DIG2 = 0x62,
	RT5650_I2S1_SDP = 0x70,
	RT5650_TDM_CTRL1 = 0x77,
	RT5650_TDM_CTRL2 = 0x78,
	RT5650_TDM_CTRL4 = 0x7a,
	RT5650_GLB_CLK = 0x80,
	RT5650_ASRC1 = 0x83,
	RT5650_ASRC2 = 0x84,
	RT5650_VENDOR_ID1 = 0xfe,
	RT5650_VENDOR_ID2 = 0xff
};

#define RT5650_VENDOR_REALTEK 0x10ecU
#define RT5650_DEVICE_ID 0x6419U
#define RT5650_DIAGNOSTIC_HOLD_US 750000U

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

/*
    Linux rt5645.c defines this capture-side route:

        DAC MIXL/R
          -> Stereo1 ADC L1/R1 Mux
          -> Sto1 ADC MIXL/R
          -> adc stereo1 filter
          -> IF_ADC1
          -> RT5650 IF1 ADC Mux
          -> AIF1TX

    Mixer bits use inverted mute controls. ADC1 must therefore be clear,
    ADC2 stays set, and bit 12 selects DAC MIX instead of the analog ADC.
*/
#define RT5650_STO1_ADC_ROUTE_MASK 0x7060U
#define RT5650_STO1_ADC_DAC_MIX_ROUTE 0x2020U
#define RT5650_STO1_ADC_FILTER_POWER 0x8000U
#define RT5650_ADC_DIGITAL_MUTE_MASK 0x8080U
#define RT5650_AD_STO1_ASRC_MASK 0x000fU
#define RT5650_AD_STO1_ASRC_I2S1 0x0001U

/*
    DAC MIXL/R do not receive Stereo DAC MIXL/R at reset. The two controls in
    DIG_MIXER are active-low and must be opened for the documented loopback:

        DAC1 MIXL/R
          -> Stereo DAC MIXL/R
          -> DAC MIXL/R
          -> Stereo1 ADC L1/R1 Mux

    Omitting this step leaves RXD at zero even when the codec has received
    valid playback samples.
*/
#define RT5650_STEREO_DAC_TO_DAC_MIX_MUTE_MASK 0x8800U

/*
    TDM_CTRL2 value zero returns IF_ADC1 first with normal L/R ordering.
    Only the source-order and first stereo swap fields are changed.
*/
#define RT5650_IF1_TX_ROUTE_MASK 0xc01fU
#define RT5650_IF1_TX_IF_ADC1_FIRST 0x0000U

/*
    Linux configures Terra for DSP_B with an inverted bit clock. The other
    three PCM combinations are bounded diagnostics for a serializer whose
    physical frame or sampling edge does not match the command it accepted.
    No master bit is changed by these format selections.
*/
#define RT5650_I2S1_FORMAT_DIAGNOSTIC_MASK 0x0103U

/*
    The RT5650 branch of Linux's rt5645_set_tdm_slot() maps slot count to
    TDM_CTRL1 bits 11:8 and slot width to bits 7:4. The alternate values below
    are produced by that same calculation. They let the codec interpret the
    existing physical frame differently without changing the live SST engine.
*/

enum serial_selection_target {
	SERIAL_SELECTION_I2S1,
	SERIAL_SELECTION_TDM1,
	SERIAL_SELECTION_TDM2,
	SERIAL_SELECTION_TDM4
};

typedef struct serial_selection {
	const char* argument;
	const char* name;
	serial_selection_target target;
	uint16_t mask;
	uint16_t value;
} serial_selection;

static const serial_selection kSerialSelections[] = {
	{ "--dsp-b-normal", "dsp_b_normal_bclk",
		SERIAL_SELECTION_I2S1, RT5650_I2S1_FORMAT_DIAGNOSTIC_MASK, 0x8023 },
	{ "--dsp-a-inverted", "dsp_a_inverted_bclk",
		SERIAL_SELECTION_I2S1, RT5650_I2S1_FORMAT_DIAGNOSTIC_MASK, 0x8122 },
	{ "--dsp-a-normal", "dsp_a_normal_bclk",
		SERIAL_SELECTION_I2S1, RT5650_I2S1_FORMAT_DIAGNOSTIC_MASK, 0x8022 },
	{ "--i2s-inverted", "i2s_inverted_bclk",
		SERIAL_SELECTION_I2S1, RT5650_I2S1_FORMAT_DIAGNOSTIC_MASK, 0x8120 },
	{ "--i2s-normal", "i2s_normal_bclk",
		SERIAL_SELECTION_I2S1, RT5650_I2S1_FORMAT_DIAGNOSTIC_MASK, 0x8020 },
	{ "--left-inverted", "left_justified_inverted_bclk",
		SERIAL_SELECTION_I2S1, RT5650_I2S1_FORMAT_DIAGNOSTIC_MASK, 0x8121 },
	{ "--left-normal", "left_justified_normal_bclk",
		SERIAL_SELECTION_I2S1, RT5650_I2S1_FORMAT_DIAGNOSTIC_MASK, 0x8021 },
	{ "--length-16", "sample_length_16",
		SERIAL_SELECTION_I2S1, 0x0030, 0x8103 },
	{ "--length-20", "sample_length_20",
		SERIAL_SELECTION_I2S1, 0x0030, 0x8113 },
	{ "--length-8", "sample_length_8",
		SERIAL_SELECTION_I2S1, 0x0030, 0x8133 },
	{ "--tdm-4x16", "tdm_4_slots_16_bits",
		SERIAL_SELECTION_TDM1, RT5650_TDM1_TERRA_MASK, 0x8500 },
	{ "--tdm-2x24", "tdm_2_slots_24_bits",
		SERIAL_SELECTION_TDM1, RT5650_TDM1_TERRA_MASK, 0x80a0 },
	{ "--tdm-2x16", "tdm_2_slots_16_bits",
		SERIAL_SELECTION_TDM1, RT5650_TDM1_TERRA_MASK, 0x8000 },
	{ "--tdm-disabled", "tdm_disabled",
		SERIAL_SELECTION_TDM1, RT5650_TDM1_TERRA_MASK, 0x0000 },
	/*
	    R52 exposes DAC_REF as a supported RT5650 IF1 ADC mux source.
	    Selection 12 places the DAC reference in the first stereo pair,
	    which reaches physical AIF1TX without relying on the temporary ADC
	    filter route used by the default diagnostic.
	*/
	{ "--dac-reference", "dac_reference_first",
		SERIAL_SELECTION_TDM2, 0x001f, 0x000c },
	{ "--slots-23", "dac1_slots_2_3",
		SERIAL_SELECTION_TDM4, 0x7700, 0x2323 },
	{ "--slots-00", "dac1_slots_0_0",
		SERIAL_SELECTION_TDM4, 0x7700, 0x0023 },
	{ "--slots-11", "dac1_slots_1_1",
		SERIAL_SELECTION_TDM4, 0x7700, 0x1123 },
	{ "--slots-22", "dac1_slots_2_2",
		SERIAL_SELECTION_TDM4, 0x7700, 0x2223 },
	{ "--slots-33", "dac1_slots_3_3",
		SERIAL_SELECTION_TDM4, 0x7700, 0x3323 }
};


typedef struct loopback_snapshot {
	uint16_t asrc2;
	uint16_t tdmControl2;
	uint16_t digitalMixer;
	uint16_t stereoAdcVolume;
	uint16_t stereoAdcMixer;
	uint16_t digitalPower2;
	uint16_t i2s1;
	uint16_t tdmControl1;
	uint16_t tdmControl4;
} loopback_snapshot;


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

	printf("TERRA_DAC_CAPTURE_PLAYBACK_CONFIRMED "
		"i2s1=0x%04x tdm1=0x%04x dig1=0x%04x dig2=0x%04x\n",
		i2s1, tdmControl1, digitalPower1, digitalPower2);
	return 0;
}


/* ------------------------------------------------------------------------- */
/* Exact snapshot and restoration                                            */
/* ------------------------------------------------------------------------- */

static int
read_loopback_snapshot(int fd, i2c_addr address, loopback_snapshot* snapshot)
{
	if (snapshot == NULL)
		return EINVAL;

#define READ_SNAPSHOT(reg, member, name) \
	do { \
		int readStatus = read_required_register(fd, address, reg, \
			&snapshot->member, name); \
		if (readStatus != 0) \
			return readStatus; \
	} while (0)

	READ_SNAPSHOT(RT5650_ASRC2, asrc2, "ASRC2");
	READ_SNAPSHOT(RT5650_TDM_CTRL2, tdmControl2, "TDM_CTRL2");
	READ_SNAPSHOT(RT5650_DIG_MIXER, digitalMixer, "DIG_MIXER");
	READ_SNAPSHOT(RT5650_STO1_ADC_DIG_VOL, stereoAdcVolume,
		"STO1_ADC_DIG_VOL");
	READ_SNAPSHOT(RT5650_STO1_ADC_MIXER, stereoAdcMixer,
		"STO1_ADC_MIXER");
	READ_SNAPSHOT(RT5650_PWR_DIG2, digitalPower2, "PWR_DIG2");
	READ_SNAPSHOT(RT5650_I2S1_SDP, i2s1, "I2S1_SDP");
	READ_SNAPSHOT(RT5650_TDM_CTRL1, tdmControl1, "TDM_CTRL1");
	READ_SNAPSHOT(RT5650_TDM_CTRL4, tdmControl4, "TDM_CTRL4");

#undef READ_SNAPSHOT

	return 0;
}


static int
restore_loopback_snapshot(int fd, i2c_addr address,
	const loopback_snapshot* snapshot)
{
	int firstStatus = 0;
	int status;

	if (snapshot == NULL)
		return EINVAL;

#define RESTORE_REGISTER(reg, value, name) \
	do { \
		status = write_and_verify_register(fd, address, reg, value, name); \
		if (status != 0 && firstStatus == 0) \
			firstStatus = status; \
	} while (0)

	/*
	    Power the diagnostic filter down first. The remaining register
	    restoration then occurs while the temporary return path is inactive.
	*/
	RESTORE_REGISTER(RT5650_PWR_DIG2, snapshot->digitalPower2,
		"PWR_DIG2 restore");
	RESTORE_REGISTER(RT5650_STO1_ADC_MIXER, snapshot->stereoAdcMixer,
		"STO1_ADC_MIXER restore");
	RESTORE_REGISTER(RT5650_STO1_ADC_DIG_VOL, snapshot->stereoAdcVolume,
		"STO1_ADC_DIG_VOL restore");
	RESTORE_REGISTER(RT5650_DIG_MIXER, snapshot->digitalMixer,
		"DIG_MIXER restore");
	RESTORE_REGISTER(RT5650_TDM_CTRL4, snapshot->tdmControl4,
		"TDM_CTRL4 restore");
	RESTORE_REGISTER(RT5650_TDM_CTRL1, snapshot->tdmControl1,
		"TDM_CTRL1 restore");
	RESTORE_REGISTER(RT5650_I2S1_SDP, snapshot->i2s1,
		"I2S1_SDP restore");
	RESTORE_REGISTER(RT5650_TDM_CTRL2, snapshot->tdmControl2,
		"TDM_CTRL2 restore");
	RESTORE_REGISTER(RT5650_ASRC2, snapshot->asrc2, "ASRC2 restore");

#undef RESTORE_REGISTER

	if (firstStatus == 0) {
		printf("TERRA_DAC_CAPTURE_RESTORED "
			"asrc2=0x%04x tdm2=0x%04x digmix=0x%04x adcvol=0x%04x "
			"adcmix=0x%04x dig2=0x%04x i2s1=0x%04x tdm1=0x%04x "
			"tdm4=0x%04x\n",
			snapshot->asrc2, snapshot->tdmControl2,
			snapshot->digitalMixer, snapshot->stereoAdcVolume,
			snapshot->stereoAdcMixer, snapshot->digitalPower2,
			snapshot->i2s1, snapshot->tdmControl1,
			snapshot->tdmControl4);
	}

	return firstStatus;
}


/* ------------------------------------------------------------------------- */
/* Bounded DAC capture loopback                                              */
/* ------------------------------------------------------------------------- */

static int
pulse_dac_capture_loopback(int fd, i2c_addr address,
	const serial_selection* selection)
{
	loopback_snapshot saved;
	uint16_t activeAdcMixer;
	uint16_t activeAdcVolume;
	uint16_t activeAsrc2;
	uint16_t activeDigitalPower2;
	uint16_t activeDigitalMixer;
	uint16_t activeI2s1;
	uint16_t activeTdmControl1;
	uint16_t activeTdmControl2;
	uint16_t activeTdmControl4;
	int operationStatus;
	int restoreStatus;

	operationStatus = read_loopback_snapshot(fd, address, &saved);
	if (operationStatus != 0)
		return operationStatus;

	activeAsrc2 = static_cast<uint16_t>(
		(saved.asrc2 & ~RT5650_AD_STO1_ASRC_MASK)
		| RT5650_AD_STO1_ASRC_I2S1);
	activeTdmControl2 = static_cast<uint16_t>(
		(saved.tdmControl2 & ~RT5650_IF1_TX_ROUTE_MASK)
		| RT5650_IF1_TX_IF_ADC1_FIRST);
	activeDigitalMixer = static_cast<uint16_t>(
		saved.digitalMixer & ~RT5650_STEREO_DAC_TO_DAC_MIX_MUTE_MASK);
	activeAdcVolume = static_cast<uint16_t>(
		saved.stereoAdcVolume & ~RT5650_ADC_DIGITAL_MUTE_MASK);
	activeAdcMixer = static_cast<uint16_t>(
		(saved.stereoAdcMixer & ~RT5650_STO1_ADC_ROUTE_MASK)
		| RT5650_STO1_ADC_DAC_MIX_ROUTE);
	activeDigitalPower2 = static_cast<uint16_t>(
		saved.digitalPower2 | RT5650_STO1_ADC_FILTER_POWER);
	activeI2s1 = saved.i2s1;
	activeTdmControl1 = saved.tdmControl1;
	activeTdmControl4 = saved.tdmControl4;
	if (selection != NULL && selection->target == SERIAL_SELECTION_I2S1) {
		activeI2s1 = static_cast<uint16_t>(
			(saved.i2s1 & ~selection->mask)
			| (selection->value & selection->mask));
	} else if (selection != NULL
			&& selection->target == SERIAL_SELECTION_TDM1) {
		activeTdmControl1 = static_cast<uint16_t>(
			(saved.tdmControl1 & ~selection->mask)
			| (selection->value & selection->mask));
	} else if (selection != NULL
			&& selection->target == SERIAL_SELECTION_TDM2) {
		activeTdmControl2 = static_cast<uint16_t>(
			(activeTdmControl2 & ~selection->mask)
			| (selection->value & selection->mask));
	} else if (selection != NULL
			&& selection->target == SERIAL_SELECTION_TDM4) {
		activeTdmControl4 = static_cast<uint16_t>(
			(saved.tdmControl4 & ~selection->mask)
			| (selection->value & selection->mask));
	}

	operationStatus = write_and_verify_register(fd, address, RT5650_ASRC2,
		activeAsrc2, "ASRC2 diagnostic");
	if (operationStatus != 0)
		goto restore;
	operationStatus = write_and_verify_register(fd, address,
		RT5650_TDM_CTRL2, activeTdmControl2, "TDM_CTRL2 diagnostic");
	if (operationStatus != 0)
		goto restore;
	operationStatus = write_and_verify_register(fd, address,
		RT5650_DIG_MIXER, activeDigitalMixer, "DIG_MIXER diagnostic");
	if (operationStatus != 0)
		goto restore;
	operationStatus = write_and_verify_register(fd, address,
		RT5650_STO1_ADC_DIG_VOL, activeAdcVolume,
		"STO1_ADC_DIG_VOL diagnostic");
	if (operationStatus != 0)
		goto restore;
	operationStatus = write_and_verify_register(fd, address,
		RT5650_STO1_ADC_MIXER, activeAdcMixer,
		"STO1_ADC_MIXER diagnostic");
	if (operationStatus != 0)
		goto restore;
	operationStatus = write_and_verify_register(fd, address, RT5650_PWR_DIG2,
		activeDigitalPower2, "PWR_DIG2 diagnostic");
	if (operationStatus != 0)
		goto restore;
	if (selection != NULL && selection->target == SERIAL_SELECTION_I2S1) {
		operationStatus = write_and_verify_register(fd, address,
			RT5650_I2S1_SDP, activeI2s1, selection->name);
		if (operationStatus != 0)
			goto restore;
	} else if (selection != NULL
			&& selection->target == SERIAL_SELECTION_TDM1) {
		operationStatus = write_and_verify_register(fd, address,
			RT5650_TDM_CTRL1, activeTdmControl1, selection->name);
		if (operationStatus != 0)
			goto restore;
	} else if (selection != NULL
			&& selection->target == SERIAL_SELECTION_TDM4) {
		operationStatus = write_and_verify_register(fd, address,
			RT5650_TDM_CTRL4, activeTdmControl4, selection->name);
		if (operationStatus != 0)
			goto restore;
	}

	printf("TERRA_DAC_CAPTURE_ENABLED "
		"asrc2=0x%04x tdm2=0x%04x digmix=0x%04x adcvol=0x%04x "
		"adcmix=0x%04x dig2=0x%04x i2s1=0x%04x tdm1=0x%04x "
		"tdm4=0x%04x serial=%s hold_us=%u\n",
		activeAsrc2, activeTdmControl2, activeDigitalMixer, activeAdcVolume,
		activeAdcMixer, activeDigitalPower2, activeI2s1, activeTdmControl1,
		activeTdmControl4,
		selection != NULL ? selection->name : "linux_default",
		RT5650_DIAGNOSTIC_HOLD_US);

	/* snooze returns a Haiku status directly; it does not set errno. */
	operationStatus = snooze(RT5650_DIAGNOSTIC_HOLD_US);
	if (operationStatus != B_OK) {
		fprintf(stderr, "diagnostic hold interrupted: %s (%d)\n",
			strerror(operationStatus), operationStatus);
	}

restore:
	restoreStatus = restore_loopback_snapshot(fd, address, &saved);
	if (operationStatus != 0)
		return operationStatus;
	return restoreStatus;
}


/* ------------------------------------------------------------------------- */
/* Program entry                                                             */
/* ------------------------------------------------------------------------- */

static const serial_selection*
find_serial_selection(const char* argument)
{
	if (argument == NULL)
		return NULL;

	for (size_t index = 0;
			index < sizeof(kSerialSelections) / sizeof(kSerialSelections[0]);
			index++) {
		if (strcmp(argument, kSerialSelections[index].argument) == 0)
			return &kSerialSelections[index];
	}

	return NULL;
}


int
main(int argc, char** argv)
{
	const char* busPath = "/dev/bus/i2c/1/bus_raw";
	const i2c_addr address = 0x1a;
	const serial_selection* selection = NULL;
	int fd;
	int status;

	setvbuf(stdout, NULL, _IONBF, 0);
	setvbuf(stderr, NULL, _IONBF, 0);

	if (argc == 2)
		selection = find_serial_selection(argv[1]);
	if (argc > 2 || (argc == 2 && selection == NULL)) {
		fprintf(stderr,
			"usage: %s [--dsp-b-normal|--dsp-a-inverted|"
			"--dsp-a-normal|--i2s-inverted|--i2s-normal|"
			"--left-inverted|--left-normal|--length-16|--length-20|"
			"--length-8|--tdm-4x16|--tdm-2x24|--tdm-2x16|"
			"--tdm-disabled|--dac-reference|"
			"--slots-23|--slots-00|--slots-11|--slots-22|--slots-33]\n",
			argv[0]);
		return 1;
	}

	printf("TERRA_DAC_CAPTURE_BEGIN\n");
	fd = open(busPath, O_RDWR);
	if (fd < 0) {
		status = errno;
		fprintf(stderr, "%s open failed: %s (%d)\n", busPath,
			strerror(status), status);
		return 1;
	}

	status = confirm_active_playback(fd, address);
	if (status == 0)
		status = pulse_dac_capture_loopback(fd, address, selection);

	if (close(fd) != 0 && status == 0) {
		status = errno;
		fprintf(stderr, "%s close failed: %s (%d)\n", busPath,
			strerror(status), status);
	}

	printf("TERRA_DAC_CAPTURE_END status=%d\n", status);
	return status == 0 ? 0 : 1;
}

/* end of terra_rt5650_dac_capture_loopback.cpp */
