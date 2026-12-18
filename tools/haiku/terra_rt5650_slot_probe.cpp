/*
    Project: Haiku Terra Sound
    --------------------------

    File: terra_rt5650_slot_probe.cpp

    Purpose:

        Determine which active Terra SSP2 slot, PCM phase, sample length, or
        final headphone mixer path carries the RT5650 DAC1 playback stream.

    Responsibilities:

        - confirm the exact Terra RT5650 identity and active playback state
        - save and validate the complete RT5650 TDM Control 4 register
        - select the Linux-defined DAC1 slot combinations for bounded intervals
        - optionally test the four plausible DSP_A/DSP_B clock-edge states
        - optionally test each documented RT5650 serial sample length
        - optionally bypass HPVOL through the Linux-defined direct DAC1 path
        - optionally raise the documented headphone volume to 0 dB briefly
        - read back every diagnostic selection
        - restore and verify the complete saved register on every exit path

    This file intentionally does NOT contain:

        - Intel SST firmware loading or IPC
        - playback stream creation
        - codec clock, power, digital gain, or depop changes
        - permanent codec configuration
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
/* RT5650 register and playback-state constants                              */
/* ------------------------------------------------------------------------- */

enum {
	RT5650_HP_VOL = 0x02,
	RT5650_AD_DA_MIXER = 0x29,
	RT5650_STO_DAC_MIXER = 0x2a,
	RT5650_HPO_MIXER = 0x45,
	RT5650_PWR_DIG1 = 0x61,
	RT5650_PWR_DIG2 = 0x62,
	RT5650_I2S1_SDP = 0x70,
	RT5650_TDM_CTRL1 = 0x77,
	RT5650_TDM_CTRL4 = 0x7a,
	RT5650_GLB_CLK = 0x80,
	RT5650_ASRC1 = 0x83,
	RT5650_VENDOR_ID1 = 0xfe,
	RT5650_VENDOR_ID2 = 0xff
};

#define RT5650_VENDOR_REALTEK 0x10ecU
#define RT5650_DEVICE_ID 0x6419U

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
    RT5650 TDM Control 4 fields [14:12] and [10:8] select the source slots for
    IF1 DAC0 and IF1 DAC1. The direct DAC1 path consumes those two channels as
    its left and right inputs. Fields [6:4] and [2:0] are preserved at their
    Linux reset mapping throughout this diagnostic.
*/
#define RT5650_DAC1_SLOT_SELECTOR_MASK 0x7700U
#define RT5650_TERRA_TDM4_VALUE 0x0123U
#define RT5650_I2S1_FORMAT_DIAGNOSTIC_MASK 0x0103U
#define RT5650_I2S1_LENGTH_DIAGNOSTIC_MASK 0x0030U
#define RT5650_HPO_PATH_MASK 0x6000U
#define RT5650_HPO_NORMAL_VALUE 0x4000U
#define RT5650_HPO_DIRECT_DAC1_VALUE 0x2000U
#define RT5650_HP_SWITCH_MASK 0xc0c0U
#define RT5650_HP_VOLUME_MASK 0x3f3fU
#define RT5650_HP_ZERO_DB_VALUE 0x0808U
#define RT5650_SLOT_HOLD_US 1500000U

struct slot_selection {
	const char* name;
	uint16_t value;
};

static const slot_selection kSlotSelections[] = {
	{ "slot0_slot1", 0x0123 },
	{ "slot2_slot3", 0x2323 },
	{ "slot0_both", 0x0023 },
	{ "slot1_both", 0x1123 },
	{ "slot2_both", 0x2223 },
	{ "slot3_both", 0x3323 }
};

static const slot_selection kFormatSelections[] = {
	{ "dsp_b_inverted_bclk", 0x8123 },
	{ "dsp_b_normal_bclk", 0x8023 },
	{ "dsp_a_inverted_bclk", 0x8122 },
	{ "dsp_a_normal_bclk", 0x8022 }
};

/*
    RT5650 moves the generic RT5645 data-length field to I2S1_SDP[5:4].
    Linux selects 24 bits for Terra. The other settings are diagnostic only
    and determine whether the firmware has left the S16 front-end samples
    unshifted within each verified 24-bit SSP slot.
*/
static const slot_selection kLengthSelections[] = {
	{ "24_bit", 0x8123 },
	{ "16_bit", 0x8103 },
	{ "20_bit", 0x8113 },
	{ "8_bit", 0x8133 }
};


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


static int
write_and_verify_register(int fd, i2c_addr address, uint8_t reg,
	uint16_t value, const char* name)
{
	uint16_t actual;
	int status;

	status = write_codec_register(fd, address, reg, value);
	if (status != 0) {
		fprintf(stderr, "%s write failed: %s (%d)\n", name, strerror(status),
			status);
		return status;
	}

	status = read_codec_register(fd, address, reg, &actual);
	if (status != 0) {
		fprintf(stderr, "%s read-back failed: %s (%d)\n", name,
			strerror(status), status);
		return status;
	}
	if (actual != value) {
		fprintf(stderr,
			"%s read-back mismatch: expected=0x%04x actual=0x%04x\n",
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

	printf("TERRA_SLOT_PROBE_PLAYBACK_CONFIRMED "
		"i2s1=0x%04x tdm1=0x%04x dig1=0x%04x dig2=0x%04x\n",
		i2s1, tdmControl1, digitalPower1, digitalPower2);
	return 0;
}


/* ------------------------------------------------------------------------- */
/* Bounded slot selection                                                    */
/* ------------------------------------------------------------------------- */

static int
restore_tdm_control4(int fd, i2c_addr address, uint16_t saved)
{
	int status = write_and_verify_register(fd, address, RT5650_TDM_CTRL4,
		saved, "TDM_CTRL4 restore");

	if (status == 0)
		printf("TERRA_SLOT_PROBE_RESTORED value=0x%04x\n", saved);
	return status;
}


static int
probe_dac1_slots(int fd, i2c_addr address)
{
	uint16_t diagnosticValue;
	uint16_t saved;
	int operationStatus = 0;
	int restoreStatus;
	int status;
	bool writeAttempted = false;

	status = read_required_register(fd, address, RT5650_TDM_CTRL4, &saved,
		"TDM_CTRL4");
	if (status != 0)
		return status;
	if (saved != RT5650_TERRA_TDM4_VALUE) {
		fprintf(stderr,
			"unexpected active TDM_CTRL4 value: expected=0x%04x "
			"actual=0x%04x\n", RT5650_TERRA_TDM4_VALUE, saved);
		return EBUSY;
	}

	for (size_t index = 0;
			index < sizeof(kSlotSelections) / sizeof(kSlotSelections[0]);
			index++) {
		diagnosticValue = static_cast<uint16_t>(
			(saved & ~RT5650_DAC1_SLOT_SELECTOR_MASK)
			| (kSlotSelections[index].value
				& RT5650_DAC1_SLOT_SELECTOR_MASK));
		writeAttempted = true;
		status = write_and_verify_register(fd, address, RT5650_TDM_CTRL4,
			diagnosticValue, kSlotSelections[index].name);
		if (status != 0) {
			operationStatus = status;
			break;
		}

		printf("TERRA_SLOT_PROBE_STAGE index=%zu name=%s value=0x%04x "
			"hold_us=%u\n", index, kSlotSelections[index].name,
			diagnosticValue, RT5650_SLOT_HOLD_US);
		/* snooze returns a Haiku status directly; it does not set errno. */
		operationStatus = snooze(RT5650_SLOT_HOLD_US);
		if (operationStatus != B_OK) {
			fprintf(stderr, "slot hold interrupted: %s (%d)\n",
				strerror(operationStatus), operationStatus);
			break;
		}
	}

	if (!writeAttempted)
		return operationStatus;

	restoreStatus = restore_tdm_control4(fd, address, saved);
	if (operationStatus != 0)
		return operationStatus;
	return restoreStatus;
}


static int
restore_i2s1_control(int fd, i2c_addr address, uint16_t saved,
	const char* completionMarker)
{
	int status = write_and_verify_register(fd, address, RT5650_I2S1_SDP,
		saved, "I2S1_SDP restore");

	if (status == 0 && completionMarker != NULL)
		printf("%s value=0x%04x\n", completionMarker, saved);
	return status;
}


static int
probe_dai_formats(int fd, i2c_addr address)
{
	uint16_t diagnosticValue;
	uint16_t saved;
	int operationStatus = 0;
	int restoreStatus;
	int status;
	bool writeAttempted = false;

	status = read_required_register(fd, address, RT5650_I2S1_SDP, &saved,
		"I2S1_SDP");
	if (status != 0)
		return status;
	if (saved != RT5650_I2S1_TERRA_VALUE) {
		fprintf(stderr,
			"unexpected active I2S1_SDP value: expected=0x%04x "
			"actual=0x%04x\n", RT5650_I2S1_TERRA_VALUE, saved);
		return EBUSY;
	}

	/*
	    Linux selects DSP_B with inverted BCLK. If the physical stream is
	    shifted by one clock or sampled on the opposite edge, these are the
	    only three alternative PCM states which can restore alignment. The
	    slave/master and 24-bit-length fields are never changed.
	*/
	for (size_t index = 0;
			index < sizeof(kFormatSelections) / sizeof(kFormatSelections[0]);
			index++) {
		diagnosticValue = static_cast<uint16_t>(
			(saved & ~RT5650_I2S1_FORMAT_DIAGNOSTIC_MASK)
			| (kFormatSelections[index].value
				& RT5650_I2S1_FORMAT_DIAGNOSTIC_MASK));
		writeAttempted = true;
		status = write_and_verify_register(fd, address, RT5650_I2S1_SDP,
			diagnosticValue, kFormatSelections[index].name);
		if (status != 0) {
			operationStatus = status;
			break;
		}

		printf("TERRA_FORMAT_PROBE_STAGE index=%zu name=%s value=0x%04x "
			"hold_us=%u\n", index, kFormatSelections[index].name,
			diagnosticValue, RT5650_SLOT_HOLD_US);
		operationStatus = snooze(RT5650_SLOT_HOLD_US);
		if (operationStatus != B_OK) {
			fprintf(stderr, "format hold interrupted: %s (%d)\n",
				strerror(operationStatus), operationStatus);
			break;
		}
	}

	if (!writeAttempted)
		return operationStatus;

	restoreStatus = restore_i2s1_control(fd, address, saved,
		"TERRA_FORMAT_PROBE_RESTORED");
	if (operationStatus != 0)
		return operationStatus;
	return restoreStatus;
}


static int
probe_dai_lengths(int fd, i2c_addr address)
{
	uint16_t diagnosticValue;
	uint16_t saved;
	int operationStatus = 0;
	int restoreStatus;
	int status;
	bool writeAttempted = false;

	status = read_required_register(fd, address, RT5650_I2S1_SDP, &saved,
		"I2S1_SDP");
	if (status != 0)
		return status;
	if (saved != RT5650_I2S1_TERRA_VALUE) {
		fprintf(stderr,
			"unexpected active I2S1_SDP value: expected=0x%04x "
			"actual=0x%04x\n", RT5650_I2S1_TERRA_VALUE, saved);
		return EBUSY;
	}

	for (size_t index = 0;
			index < sizeof(kLengthSelections) / sizeof(kLengthSelections[0]);
			index++) {
		diagnosticValue = static_cast<uint16_t>(
			(saved & ~RT5650_I2S1_LENGTH_DIAGNOSTIC_MASK)
			| (kLengthSelections[index].value
				& RT5650_I2S1_LENGTH_DIAGNOSTIC_MASK));
		writeAttempted = true;
		status = write_and_verify_register(fd, address, RT5650_I2S1_SDP,
			diagnosticValue, kLengthSelections[index].name);
		if (status != 0) {
			operationStatus = status;
			break;
		}

		printf("TERRA_LENGTH_PROBE_STAGE index=%zu name=%s value=0x%04x "
			"hold_us=%u\n", index, kLengthSelections[index].name,
			diagnosticValue, RT5650_SLOT_HOLD_US);
		operationStatus = snooze(RT5650_SLOT_HOLD_US);
		if (operationStatus != B_OK) {
			fprintf(stderr, "sample-length hold interrupted: %s (%d)\n",
				strerror(operationStatus), operationStatus);
			break;
		}
	}

	if (!writeAttempted)
		return operationStatus;

	restoreStatus = restore_i2s1_control(fd, address, saved,
		"TERRA_LENGTH_PROBE_RESTORED");
	if (operationStatus != 0)
		return operationStatus;
	return restoreStatus;
}


/* ------------------------------------------------------------------------- */
/* Bounded direct headphone path                                             */
/* ------------------------------------------------------------------------- */

static int
restore_headphone_mixer(int fd, i2c_addr address, uint16_t saved)
{
	int status = write_and_verify_register(fd, address, RT5650_HPO_MIXER,
		saved, "HPO_MIXER restore");

	if (status == 0)
		printf("TERRA_DIRECT_PROBE_RESTORED value=0x%04x\n", saved);
	return status;
}


static int
probe_direct_headphone_path(int fd, i2c_addr address)
{
	uint16_t diagnosticValue;
	uint16_t saved;
	int operationStatus = 0;
	int restoreStatus;
	int status;

	status = read_required_register(fd, address, RT5650_HPO_MIXER, &saved,
		"HPO_MIXER");
	if (status != 0)
		return status;
	if ((saved & RT5650_HPO_PATH_MASK) != RT5650_HPO_NORMAL_VALUE) {
		fprintf(stderr,
			"unexpected active HPO_MIXER value: expected path=0x%04x "
			"actual=0x%04x\n", RT5650_HPO_NORMAL_VALUE, saved);
		return EBUSY;
	}

	/*
	    Both Linux HPO mixer switches are active-low. The normal DAPM route
	    enables HPVOL and mutes the parallel direct DAC1 input. Reversing only
	    those two switches identifies whether silence is introduced by the
	    HPOVOL mixers or volume stage. All other HPO_MIXER bits are preserved.
	*/
	diagnosticValue = static_cast<uint16_t>(
		(saved & ~RT5650_HPO_PATH_MASK) | RT5650_HPO_DIRECT_DAC1_VALUE);
	status = write_and_verify_register(fd, address, RT5650_HPO_MIXER,
		diagnosticValue, "direct DAC1 headphone path");
	if (status != 0)
		operationStatus = status;
	else {
		printf("TERRA_DIRECT_PROBE_STAGE index=0 name=direct_dac1 "
			"value=0x%04x hold_us=%u\n", diagnosticValue,
			RT5650_SLOT_HOLD_US);
		operationStatus = snooze(RT5650_SLOT_HOLD_US);
		if (operationStatus != B_OK) {
			fprintf(stderr, "direct-path hold interrupted: %s (%d)\n",
				strerror(operationStatus), operationStatus);
		}
	}

	restoreStatus = restore_headphone_mixer(fd, address, saved);
	if (operationStatus != 0)
		return operationStatus;
	return restoreStatus;
}


/* ------------------------------------------------------------------------- */
/* Bounded headphone-volume probe                                            */
/* ------------------------------------------------------------------------- */

static int
restore_headphone_volume(int fd, i2c_addr address, uint16_t saved)
{
	int status = write_and_verify_register(fd, address, RT5650_HP_VOL,
		saved, "HP_VOL restore");

	if (status == 0)
		printf("TERRA_VOLUME_PROBE_RESTORED value=0x%04x\n", saved);
	return status;
}


static int
probe_headphone_volume(int fd, i2c_addr address)
{
	uint16_t diagnosticValue;
	uint16_t saved;
	int operationStatus = 0;
	int restoreStatus;
	int status;

	status = read_required_register(fd, address, RT5650_HP_VOL, &saved,
		"HP_VOL");
	if (status != 0)
		return status;
	if ((saved & RT5650_HP_SWITCH_MASK) != 0) {
		fprintf(stderr,
			"headphone channels are muted: HP_VOL=0x%04x\n", saved);
		return EBUSY;
	}

	/*
	    Linux exposes raw step 8 as 0 dB for this inverted 1.5 dB control.
	    Terra normally limits the endpoint to -13.5 dB. Raising only the
	    volume field for one bounded observation distinguishes a genuinely
	    silent DAC path from valid audio hidden below the microphone input's
	    noise floor. The channel switches and every unrelated bit remain
	    unchanged.
	*/
	diagnosticValue = static_cast<uint16_t>(
		(saved & ~RT5650_HP_VOLUME_MASK) | RT5650_HP_ZERO_DB_VALUE);
	status = write_and_verify_register(fd, address, RT5650_HP_VOL,
		diagnosticValue, "0 dB headphone volume");
	if (status != 0)
		operationStatus = status;
	else {
		printf("TERRA_VOLUME_PROBE_STAGE index=0 name=headphone_0db "
			"value=0x%04x hold_us=%u\n", diagnosticValue,
			RT5650_SLOT_HOLD_US);
		operationStatus = snooze(RT5650_SLOT_HOLD_US);
		if (operationStatus != B_OK) {
			fprintf(stderr, "volume hold interrupted: %s (%d)\n",
				strerror(operationStatus), operationStatus);
		}
	}

	restoreStatus = restore_headphone_volume(fd, address, saved);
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
	bool probeDirectPath = false;
	bool probeFormats = false;
	bool probeLengths = false;
	bool probeVolume = false;
	int closeStatus;
	int fd;
	int status;

	setvbuf(stdout, NULL, _IONBF, 0);
	setvbuf(stderr, NULL, _IONBF, 0);

	if (argc == 2 && strcmp(argv[1], "--format") == 0)
		probeFormats = true;
	else if (argc == 2 && strcmp(argv[1], "--length") == 0)
		probeLengths = true;
	else if (argc == 2 && strcmp(argv[1], "--direct") == 0)
		probeDirectPath = true;
	else if (argc == 2 && strcmp(argv[1], "--volume") == 0)
		probeVolume = true;
	else if (argc != 1) {
		fprintf(stderr,
			"usage: %s [--format|--length|--direct|--volume]\n", argv[0]);
		return 1;
	}

	fd = open(busPath, O_RDWR);
	if (fd < 0) {
		status = errno;
		fprintf(stderr, "%s open failed: %s (%d)\n", busPath,
			strerror(status), status);
		return 1;
	}

	status = confirm_active_playback(fd, address);
	if (status == 0 && probeFormats)
		status = probe_dai_formats(fd, address);
	else if (status == 0 && probeLengths)
		status = probe_dai_lengths(fd, address);
	else if (status == 0 && probeDirectPath)
		status = probe_direct_headphone_path(fd, address);
	else if (status == 0 && probeVolume)
		status = probe_headphone_volume(fd, address);
	else if (status == 0)
		status = probe_dac1_slots(fd, address);

	closeStatus = close(fd);
	if (closeStatus != 0 && status == 0) {
		status = errno;
		fprintf(stderr, "%s close failed: %s (%d)\n", busPath,
			strerror(status), status);
	}

	if (status != 0)
		return 1;

	if (probeFormats)
		printf("TERRA_FORMAT_PROBE_COMPLETE\n");
	else if (probeLengths)
		printf("TERRA_LENGTH_PROBE_COMPLETE\n");
	else if (probeDirectPath)
		printf("TERRA_DIRECT_PROBE_COMPLETE\n");
	else if (probeVolume)
		printf("TERRA_VOLUME_PROBE_COMPLETE\n");
	else
		printf("TERRA_SLOT_PROBE_COMPLETE\n");
	return 0;
}

/* end of terra_rt5650_slot_probe.cpp */
