/*
    Project: Haiku Terra Sound
    --------------------------

    File: terra_rt5650_haptic_headphone.cpp

    Purpose:

        Generate a bounded codec-local tone and route it through a selected
        path in Terra's already powered RT5650 headphone or speaker output.

    Responsibilities:

        - confirm the Terra RT5650 and the selected active output state
        - select the documented haptic generator as the DAC R2 source
        - route that source through a mono DAC2 path or the normal DAC1 path
        - isolate one class-D channel for a codec-local speaker test
        - optionally apply Linux UCM's 0 dB speaker-volume setting
        - optionally test GalliumOS's known-working Braswell speaker stack
        - optionally test Linux's complete RT5650 speaker-protection bundle
        - optionally reproduce Linux's synchronous combo-jack preparation
        - save, verify, and restore every register changed by the diagnostic
        - keep the signal interval strictly bounded

    This file intentionally does NOT contain:

        - Intel SST firmware loading or IPC
        - SSP controller changes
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
	RT5650_SPK_VOL = 0x01,
	RT5650_IN1_CTRL1 = 0x0a,
	RT5650_IN1_CTRL2 = 0x0b,
	RT5650_IN1_CTRL3 = 0x0c,
	RT5650_DAC2_DIG_VOL = 0x1a,
	RT5650_DAC_CTRL = 0x1b,
	RT5650_STO_DAC_MIXER = 0x2a,
	RT5650_MONO_DAC_MIXER = 0x2b,
	RT5650_A_DAC_SOUR = 0x2d,
	RT5650_HPOMIXL_CTRL = 0x40,
	RT5650_HPOMIXR_CTRL = 0x42,
	RT5650_HPO_MIXER = 0x45,
	RT5650_SPK_L_MIXER = 0x46,
	RT5650_SPK_R_MIXER = 0x47,
	RT5650_SPO_MIXER = 0x48,
	RT5650_HAPTIC_CTRL1 = 0x56,
	RT5650_HAPTIC_CTRL2 = 0x57,
	RT5650_PWR_DIG1 = 0x61,
	RT5650_PWR_DIG2 = 0x62,
	RT5650_PWR_MIXER = 0x65,
	RT5650_PWR_VOL = 0x66,
	RT5650_PRIV_INDEX = 0x6a,
	RT5650_PRIV_DATA = 0x6c,
	RT5650_I2S1_SDP = 0x70,
	RT5650_TDM_CTRL1 = 0x77,
	RT5650_GLB_CLK = 0x80,
	RT5650_ASRC1 = 0x83,
	RT5650_CLSD_OUTPUT_MODE = 0x8d,
	RT5650_CHARGE_PUMP = 0x91,
	RT5650_MICBIAS = 0x93,
	RT5650_CLSD_OUT_CTRL = 0xa0,
	RT5650_CLSD_OUT_CTRL1 = 0xa1,
	RT5650_EQ_CTRL2 = 0xb1,
	RT5650_JD_CTRL3 = 0xf8,
	RT5650_GEN_CTRL3 = 0xfc,
	RT5650_VENDOR_ID1 = 0xfe,
	RT5650_VENDOR_ID2 = 0xff
};

#define RT5650_VENDOR_REALTEK 0x10ecU
#define RT5650_DEVICE_ID 0x6419U
#define RT5650_DIAGNOSTIC_HOLD_US 2250000U

#define RT5650_PLAYBACK_DIG1_MASK 0x9800U
#define RT5650_STEREO_DAC_FILTER_POWER 0x0800U
#define RT5650_I2S1_TERRA_MASK 0x8133U
#define RT5650_I2S1_TERRA_VALUE 0x8123U
#define RT5650_TDM1_TERRA_MASK 0x8ff0U
#define RT5650_TDM1_TERRA_VALUE 0x85a0U
#define RT5650_SYSCLK_SOURCE_MASK 0xc000U
#define RT5650_SYSCLK_PLL1 0x4000U
#define RT5650_PLAYBACK_ASRC_POWER 0x0c00U

#define RT5650_HP_SWITCH_MASK 0xc0c0U
#define RT5650_HPO_PATH_MASK 0x6000U
#define RT5650_HPO_NORMAL_HPVOL 0x4000U
#define RT5650_HPO_DIRECT_DAC1 0x2000U
#define RT5650_SPK_SWITCH_MASK 0xc0c0U
/* Left and right speaker mixer registers use the same DAC mute bit positions. */
#define RT5650_SPK_DAC1_MUTE 0x0002U
#define RT5650_SPK_DAC2_MUTE 0x0004U
#define RT5650_SPK_L_DAC1_MUTE RT5650_SPK_DAC1_MUTE
#define RT5650_SPK_L_DAC2_MUTE RT5650_SPK_DAC2_MUTE
#define RT5650_SPK_R_DAC1_MUTE RT5650_SPK_DAC1_MUTE
#define RT5650_SPK_R_DAC2_MUTE RT5650_SPK_DAC2_MUTE
#define RT5650_SPO_L_SPKVOL_MUTE 0x2000U
#define RT5650_SPO_R_SPKVOL_MUTE 0x0001U
#define RT5650_SPO_DIRECT_DIAGNOSTIC_MASK 0xf005U
#define RT5650_SPO_NORMAL_SPKVOL_ROUTE 0xd004U
#define RT5650_SPO_DIRECT_DAC_R1_LEFT_ROUTE 0xb005U
#define RT5650_CLASS_D_POWER 0x0301U
#define RT5650_SPK_L_MIXER_POWER 0x2000U
#define RT5650_SPK_R_MIXER_POWER 0x1000U
#define RT5650_SPK_L_VOLUME_POWER 0x8000U
#define RT5650_SPK_R_VOLUME_POWER 0x4000U
#define RT5650_CLASS_D_OUTPUT_MODE_MASK 0x0c00U
#define RT5650_CLASS_D_MONO_LEFT 0x0000U
#define RT5650_SPEAKER_DETECT_CLOCK_MASK 0x0600U
#define RT5650_SPEAKER_DETECT_CLOCK_MODE1 0x0200U

#define RT5650_PRIVATE_SPEAKER_PROTECTION 0x1cU
#define RT5650_PRIVATE_SPEAKER_PROTECTION_R52 0xfd20U
#define RT5650_PRIVATE_SPEAKER_PROTECTION_LINUX 0xfd70U
#define RT5650_CLSD_PROTECTION_MASK 0x00c0U
#define RT5650_CLSD_PROTECTION_R52 0x0080U
#define RT5650_CLSD_PROTECTION_ENABLE 0x00c0U
#define RT5650_CLSD_PROTECTION_CONTROL1_R52 0x0059U
#define RT5650_CLSD_PROTECTION_CONTROL1 0x4059U

#define RT5650_CBJ_BST1_ENABLE 0x0004U
#define RT5650_CBJ_MANUAL_JD 0x1000U
#define RT5650_JD_CTRL3_TYPE_DETECT 0x00f0U
#define RT5650_CHARGE_PUMP_JACK_DETECT 0x0006U
#define RT5650_JACK_PREPARE_SETTLE_US 100000U
#define RT5650_JACK_CLASSIFY_SETTLE_US 600000U
#define RT5650_JACK_TYPE_MASK 0x0007U

/*
    Linux rt5645.c exposes "Haptic" as DAC R2 source value four. The codec
    register map defines HAPTIC_CTRL1[13:12] value one as one-shot mode and
    HAPTIC_CTRL1[11:0] value 0x888 as 800 Hz. This is the upper documented
    generator frequency and is easier to distinguish from mains hum and the
    low-frequency roll-off of a microphone input than the 100 Hz reset value.
    Leaving the actuator type bit clear selects the AC waveform.
*/
#define RT5650_DAC_R2_SOURCE_MASK 0x0007U
#define RT5650_DAC_R2_SOURCE_HAPTIC 0x0004U
#define RT5650_DAC_R2_MUTE 0x1000U
#define RT5650_HAPTIC_TRIGGER 0x8000U
#define RT5650_HAPTIC_ACTUATOR_TYPE_MASK 0x4000U
#define RT5650_HAPTIC_MODE_MASK 0x3000U
#define RT5650_HAPTIC_MODE_ONE_SHOT 0x1000U
#define RT5650_HAPTIC_FREQUENCY_MASK 0x0fffU
#define RT5650_HAPTIC_RESET_FREQUENCY_100_HZ 0x0111U
#define RT5650_HAPTIC_FREQUENCY_800_HZ 0x0888U
#define RT5650_HAPTIC_BUSY 0x4000U
#define RT5650_HAPTIC_DURATION_MASK 0x0fffU
#define RT5650_HAPTIC_DURATION_2000_MS 0x0c80U

/*
    The generic Linux RT5645/RT5650 UCM sets Speaker Playback Volume to
    logical step 31. The control is inverted, so step 31 is raw step eight,
    or 0 dB, in each channel. Linux's rt5645_spk_put_volsw() also requires
    the 25 MHz RC clock while changing this analog gain.
*/
#define RT5650_SPK_VOLUME_MASK 0x3f3fU
#define RT5650_SPK_UCM_VOLUME_0_DB 0x0808U
#define RT5650_SPK_VOLUME_RC_CLOCK 0x0010U
#define RT5650_SPK_VOLUME_SETTLE_US 200000U

/*
    GalliumOS Braswell commit 22bdfcca7f0b7c8826d2ddd567e41f22f02993c9
    supplied this block in usr/share/alsa/ucm/chtrt5650/HiFi.conf. Its
    v4.16.18-galliumos kernel commit
    01074641806887128099c1322b0fa817ba4f85ea also applies private class-D
    value 0xfd70 and CLSD_OUT_CTRL mask 0x00c0 at probe. Linux
    rt5645_enable_hweq() later writes the private EQ entries in order and
    writes EQ_CTRL2 last. The exact ChromeOS Terra UCM does not load codec
    HWEQ, so this complete alternate stack belongs only to the reversible
    diagnostic mode until an acoustic test proves that Terra needs it under
    Haiku.
*/
#define RT5650_GALLIUM_HWEQ_PRIVATE_COUNT 14U
#define RT5650_GALLIUM_HWEQ_CONTROL2 0x33e0U

static const uint8_t kGalliumHweqPrivateRegisters[
	RT5650_GALLIUM_HWEQ_PRIVATE_COUNT] = {
	0xa4U, 0xa5U, 0xa6U, 0xa7U,
	0xc0U, 0xc1U, 0xc2U, 0xc3U, 0xc4U, 0xc5U, 0xc6U, 0xc7U, 0xc8U, 0xc9U
};

static const uint16_t kGalliumHweqPrivateValues[
	RT5650_GALLIUM_HWEQ_PRIVATE_COUNT] = {
	0xed87U, 0x0000U, 0xed87U, 0x0000U,
	0x1ec4U, 0x0000U, 0x1ec4U, 0x0000U, 0x1fb4U, 0x004bU, 0x1fb4U,
	0x1fb4U, 0x004bU, 0x1fb4U
};

static_assert(sizeof(kGalliumHweqPrivateRegisters)
		/ sizeof(kGalliumHweqPrivateRegisters[0])
		== RT5650_GALLIUM_HWEQ_PRIVATE_COUNT,
	"Gallium HWEQ register count changed");
static_assert(sizeof(kGalliumHweqPrivateValues)
		/ sizeof(kGalliumHweqPrivateValues[0])
		== RT5650_GALLIUM_HWEQ_PRIVATE_COUNT,
	"Gallium HWEQ value count changed");

/*
    The haptic generator feeds only DAC R2. Linux's DAPM graph permits DAC R2
    in both mono mixers, after which RT5650's analog DAC2 input selectors can
    send the left and right mono mixers to DAC L2 and DAC R2 respectively.

    The helper enables only one headphone channel per invocation. Some PC
    microphone inputs interpret the tip and ring of a stereo plug as a
    differential pair. Driving identical samples on both headphone channels
    can then cancel at the recorder even though the codec is producing them.
    Separate left and right passes remove that ambiguity. The playback-right
    mode instead injects DAC R2 into the powered stereo mixer, selects that
    mixer for analog DAC R1, and leaves the normal HPVOL headphone path intact.
    It therefore tests the same analog DAC and output path used by SSP
    playback without depending on serial input data. The direct-right mode
    changes only the documented HPO MIX selection so the same signal bypasses
    HPOVOL. This separates the volume-mixer path from the final amplifier and
    physical output pins. The jack-prepared mode reproduces only Linux R52's
    synchronous insertion sequence before using normal DAC1 and HPOVOL. It
    does not enable the codec IRQ or button handling that Haiku does not own.

    The RT5650's untouched class-D output-mode value selects the mono-left
    leg. The speaker-left mode therefore provides the final-stage diagnostic;
    speaker-right remains useful for comparing the codec route before that
    selection. The speaker-direct-dac1-left mode sends the proven haptic to
    DAC1 R chain straight to SPOL. It disconnects both SPKVOL output routes,
    bypassing SPK MIX and SPKVOL while retaining the same class-D stage.
    Mixer switches are active-low.
*/
#define RT5650_MONO_DAC_R2_TO_LEFT_MUTE 0x0400U
#define RT5650_MONO_DAC_R2_TO_RIGHT_MUTE 0x0010U
#define RT5650_STEREO_DAC_R2_TO_RIGHT_MUTE 0x0010U
#define RT5650_A_DAC1_R_SOURCE_MASK 0x0004U
#define RT5650_A_DAC1_R_SOURCE_STEREO_MIXER 0x0004U
#define RT5650_A_DAC2_SOURCE_MASK 0x0003U
#define RT5650_HPOMIX_DAC2_MUTE 0x0002U

#define RT5650_PWR_DAC_L2 0x0080U
#define RT5650_PWR_DAC_R2 0x0040U
#define RT5650_PWR_MONO_DAC_FILTER_L 0x0400U
#define RT5650_PWR_MONO_DAC_FILTER_R 0x0200U
#define RT5650_PWR_MONO_DAC_ASRC_L 0x0200U
#define RT5650_PWR_MONO_DAC_ASRC_R 0x0100U


typedef struct codec_snapshot {
	uint16_t headphoneVolume;
	uint16_t speakerVolume;
	uint16_t input1Control1;
	uint16_t input1Control2;
	uint16_t dac2DigitalVolume;
	uint16_t dacControl;
	uint16_t stereoDacMixer;
	uint16_t monoDacMixer;
	uint16_t analogDacSource;
	uint16_t hpomixLeft;
	uint16_t hpomixRight;
	uint16_t hpoMixer;
	uint16_t speakerMixerLeft;
	uint16_t speakerMixerRight;
	uint16_t speakerOutputMixer;
	uint16_t classDOutputMode;
	uint16_t classDOutputControl;
	uint16_t classDOutputControl1;
	uint16_t privateSpeakerProtection;
	uint16_t equalizerControl2;
	uint16_t galliumHweqPrivate[RT5650_GALLIUM_HWEQ_PRIVATE_COUNT];
	uint16_t hapticControl1;
	uint16_t hapticControl2;
	uint16_t chargePump;
	uint16_t micBias;
	uint16_t jackDetectControl3;
	uint16_t digitalPower1;
	uint16_t digitalPower2;
	uint16_t asrcPower;
	uint16_t mixerPower;
	uint16_t volumePower;
	uint16_t generalControl3;
} codec_snapshot;

typedef enum diagnostic_channel {
	DIAGNOSTIC_CHANNEL_LEFT,
	DIAGNOSTIC_CHANNEL_RIGHT,
	DIAGNOSTIC_PLAYBACK_RIGHT,
	DIAGNOSTIC_DIRECT_RIGHT,
	DIAGNOSTIC_JACK_PREPARED_RIGHT,
	DIAGNOSTIC_SPEAKER_LEFT,
	DIAGNOSTIC_SPEAKER_LEFT_UCM_VOLUME,
	DIAGNOSTIC_SPEAKER_LEFT_GALLIUM_HWEQ,
	DIAGNOSTIC_SPEAKER_LEFT_LINUX_PROTECTION,
	DIAGNOSTIC_SPEAKER_DIRECT_DAC1_LEFT,
	DIAGNOSTIC_SPEAKER_RIGHT
} diagnostic_channel;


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


static int
write_and_verify_masked_register(int fd, i2c_addr address, uint8_t reg,
	uint16_t value, uint16_t mask, const char* name)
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
	if ((actual & mask) != (value & mask)) {
		fprintf(stderr,
			"%s verify mismatch: expected=0x%04x mask=0x%04x "
			"actual=0x%04x\n",
			name, value, mask, actual);
		return EIO;
	}

	return 0;
}


static int
read_private_register(int fd, i2c_addr address, uint8_t privateRegister,
	uint16_t* value)
{
	uint16_t savedIndex;
	int restoreStatus;
	int status;

	if (value == NULL)
		return EINVAL;

	status = read_required_register(fd, address, RT5650_PRIV_INDEX,
		&savedIndex, "PRIV_INDEX");
	if (status != 0)
		return status;

	status = write_and_verify_register(fd, address, RT5650_PRIV_INDEX,
		privateRegister, "PRIV_INDEX");
	if (status == 0) {
		status = read_required_register(fd, address, RT5650_PRIV_DATA,
			value, "PRIV_DATA");
	}

	restoreStatus = write_and_verify_register(fd, address,
		RT5650_PRIV_INDEX, savedIndex, "PRIV_INDEX restore");
	if (status == 0)
		status = restoreStatus;

	return status;
}


static int
write_and_verify_private_register(int fd, i2c_addr address,
	uint8_t privateRegister, uint16_t value)
{
	uint16_t savedIndex;
	int restoreStatus;
	int status;

	status = read_required_register(fd, address, RT5650_PRIV_INDEX,
		&savedIndex, "PRIV_INDEX");
	if (status != 0)
		return status;

	status = write_and_verify_register(fd, address, RT5650_PRIV_INDEX,
		privateRegister, "PRIV_INDEX");
	if (status == 0) {
		status = write_and_verify_register(fd, address, RT5650_PRIV_DATA,
			value, "PRIV_DATA");
	}

	restoreStatus = write_and_verify_register(fd, address,
		RT5650_PRIV_INDEX, savedIndex, "PRIV_INDEX restore");
	if (status == 0)
		status = restoreStatus;

	return status;
}


static uint16_t
replace_masked_value(uint16_t saved, uint16_t mask, uint16_t value)
{
	return static_cast<uint16_t>((saved & static_cast<uint16_t>(~mask))
		| (value & mask));
}


static bool
masked_value_matches(uint16_t actual, uint16_t mask, uint16_t expected)
{
	return (actual & mask) == (expected & mask);
}


/* ------------------------------------------------------------------------- */
/* Playback-state gate                                                       */
/* ------------------------------------------------------------------------- */

static int
confirm_active_playback(int fd, i2c_addr address)
{
	uint16_t asrc1;
	uint16_t digitalPower1;
	uint16_t digitalPower2;
	uint16_t globalClock;
	uint16_t headphoneMixer;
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
	READ_REQUIRED(RT5650_HPO_MIXER, headphoneMixer, "HPO_MIXER");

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
		|| !masked_value_matches(headphoneMixer, RT5650_HPO_PATH_MASK,
			RT5650_HPO_NORMAL_HPVOL)) {
		fprintf(stderr,
			"playback-state gate failed: i2s1=0x%04x tdm1=0x%04x "
			"clock=0x%04x asrc1=0x%04x dig1=0x%04x dig2=0x%04x "
			"hpo=0x%04x\n",
			i2s1, tdmControl1, globalClock, asrc1, digitalPower1,
			digitalPower2, headphoneMixer);
		return EBUSY;
	}

	printf("TERRA_HAPTIC_HP_PLAYBACK_CONFIRMED "
		"i2s1=0x%04x tdm1=0x%04x dig1=0x%04x dig2=0x%04x "
		"hpo=0x%04x\n",
		i2s1, tdmControl1, digitalPower1, digitalPower2,
		headphoneMixer);
	return 0;
}


/* ------------------------------------------------------------------------- */
/* Bounded haptic-generator route                                            */
/* ------------------------------------------------------------------------- */

static int
read_snapshot(int fd, i2c_addr address, codec_snapshot* snapshot,
	bool readGalliumHweq)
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
	READ_SNAPSHOT(RT5650_SPK_VOL, speakerVolume, "SPK_VOL");
	READ_SNAPSHOT(RT5650_IN1_CTRL1, input1Control1, "IN1_CTRL1");
	READ_SNAPSHOT(RT5650_IN1_CTRL2, input1Control2, "IN1_CTRL2");
	READ_SNAPSHOT(RT5650_DAC2_DIG_VOL, dac2DigitalVolume,
		"DAC2_DIG_VOL");
	READ_SNAPSHOT(RT5650_DAC_CTRL, dacControl, "DAC_CTRL");
	READ_SNAPSHOT(RT5650_STO_DAC_MIXER, stereoDacMixer,
		"STO_DAC_MIXER");
	READ_SNAPSHOT(RT5650_MONO_DAC_MIXER, monoDacMixer,
		"MONO_DAC_MIXER");
	READ_SNAPSHOT(RT5650_A_DAC_SOUR, analogDacSource, "A_DAC_SOUR");
	READ_SNAPSHOT(RT5650_HPOMIXL_CTRL, hpomixLeft, "HPOMIXL_CTRL");
	READ_SNAPSHOT(RT5650_HPOMIXR_CTRL, hpomixRight, "HPOMIXR_CTRL");
	READ_SNAPSHOT(RT5650_HPO_MIXER, hpoMixer, "HPO_MIXER");
	READ_SNAPSHOT(RT5650_SPK_L_MIXER, speakerMixerLeft,
		"SPK_L_MIXER");
	READ_SNAPSHOT(RT5650_SPK_R_MIXER, speakerMixerRight,
		"SPK_R_MIXER");
	READ_SNAPSHOT(RT5650_SPO_MIXER, speakerOutputMixer, "SPO_MIXER");
	READ_SNAPSHOT(RT5650_CLSD_OUTPUT_MODE, classDOutputMode,
		"CLSD_OUTPUT_MODE");
	READ_SNAPSHOT(RT5650_CLSD_OUT_CTRL, classDOutputControl,
		"CLSD_OUT_CTRL");
	READ_SNAPSHOT(RT5650_CLSD_OUT_CTRL1, classDOutputControl1,
		"CLSD_OUT_CTRL1");
	{
		int readStatus = read_private_register(fd, address,
			RT5650_PRIVATE_SPEAKER_PROTECTION,
			&snapshot->privateSpeakerProtection);
		if (readStatus != 0)
			return readStatus;
	}
	READ_SNAPSHOT(RT5650_EQ_CTRL2, equalizerControl2, "EQ_CTRL2");
	if (readGalliumHweq) {
		for (size_t i = 0;
				i < static_cast<size_t>(RT5650_GALLIUM_HWEQ_PRIVATE_COUNT);
				i++) {
			int readStatus = read_private_register(fd, address,
				kGalliumHweqPrivateRegisters[i],
				&snapshot->galliumHweqPrivate[i]);
			if (readStatus != 0)
				return readStatus;
		}
	}
	READ_SNAPSHOT(RT5650_HAPTIC_CTRL1, hapticControl1,
		"HAPTIC_CTRL1");
	READ_SNAPSHOT(RT5650_HAPTIC_CTRL2, hapticControl2,
		"HAPTIC_CTRL2");
	READ_SNAPSHOT(RT5650_CHARGE_PUMP, chargePump, "CHARGE_PUMP");
	READ_SNAPSHOT(RT5650_MICBIAS, micBias, "MICBIAS");
	READ_SNAPSHOT(RT5650_JD_CTRL3, jackDetectControl3, "JD_CTRL3");
	READ_SNAPSHOT(RT5650_PWR_DIG1, digitalPower1, "PWR_DIG1");
	READ_SNAPSHOT(RT5650_PWR_DIG2, digitalPower2, "PWR_DIG2");
	READ_SNAPSHOT(RT5650_ASRC1, asrcPower, "ASRC1");
	READ_SNAPSHOT(RT5650_PWR_MIXER, mixerPower, "PWR_MIXER");
	READ_SNAPSHOT(RT5650_PWR_VOL, volumePower, "PWR_VOL");
	READ_SNAPSHOT(RT5650_GEN_CTRL3, generalControl3, "GEN_CTRL3");

#undef READ_SNAPSHOT

	return 0;
}


static int
restore_snapshot(int fd, i2c_addr address, const codec_snapshot* snapshot,
	bool restoreGalliumHweq, bool restoreLinuxProtection,
	bool restoreSpeakerVolume)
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
	    Stop the local source before disconnecting its output route. Power is
	    restored last, in reverse order from the setup below.
	*/
	RESTORE_REGISTER(RT5650_HAPTIC_CTRL1, hapticControl1,
		"HAPTIC_CTRL1");
	RESTORE_REGISTER(RT5650_HAPTIC_CTRL2, hapticControl2,
		"HAPTIC_CTRL2");
	RESTORE_REGISTER(RT5650_CHARGE_PUMP, chargePump, "CHARGE_PUMP");
	RESTORE_REGISTER(RT5650_JD_CTRL3, jackDetectControl3, "JD_CTRL3");
	RESTORE_REGISTER(RT5650_IN1_CTRL2, input1Control2, "IN1_CTRL2");
	RESTORE_REGISTER(RT5650_IN1_CTRL1, input1Control1, "IN1_CTRL1");
	RESTORE_REGISTER(RT5650_SPO_MIXER, speakerOutputMixer, "SPO_MIXER");
	RESTORE_REGISTER(RT5650_SPK_L_MIXER, speakerMixerLeft,
		"SPK_L_MIXER");
	RESTORE_REGISTER(RT5650_SPK_R_MIXER, speakerMixerRight,
		"SPK_R_MIXER");
	RESTORE_REGISTER(RT5650_HPO_MIXER, hpoMixer, "HPO_MIXER");
	RESTORE_REGISTER(RT5650_HPOMIXR_CTRL, hpomixRight, "HPOMIXR_CTRL");
	RESTORE_REGISTER(RT5650_HPOMIXL_CTRL, hpomixLeft, "HPOMIXL_CTRL");
	RESTORE_REGISTER(RT5650_A_DAC_SOUR, analogDacSource, "A_DAC_SOUR");
	RESTORE_REGISTER(RT5650_MONO_DAC_MIXER, monoDacMixer,
		"MONO_DAC_MIXER");
	RESTORE_REGISTER(RT5650_STO_DAC_MIXER, stereoDacMixer,
		"STO_DAC_MIXER");
	RESTORE_REGISTER(RT5650_DAC_CTRL, dacControl, "DAC_CTRL");

	if (restoreGalliumHweq) {
		/*
		    Linux disables EQ_CTRL2 before removing class-D power. Muting
		    both speaker control layers first prevents a coefficient change
		    from reaching the speakers while the diagnostic state is being
		    unwound. The saved private coefficients are restored only while
		    all three class-D power bits are clear.
		*/
		status = write_and_verify_register(fd, address, RT5650_SPK_VOL,
			static_cast<uint16_t>(snapshot->speakerVolume
				| RT5650_SPK_SWITCH_MASK), "SPK_VOL HWEQ restore mute");
		if (status != 0 && firstError == 0)
			firstError = status;
		status = write_and_verify_register(fd, address, RT5650_EQ_CTRL2, 0,
			"EQ_CTRL2 disable");
		if (status != 0 && firstError == 0)
			firstError = status;
		status = write_and_verify_register(fd, address, RT5650_PWR_DIG1,
			static_cast<uint16_t>(snapshot->digitalPower1
				& static_cast<uint16_t>(~RT5650_CLASS_D_POWER)),
			"PWR_DIG1 HWEQ restore");
		if (status != 0 && firstError == 0)
			firstError = status;
		for (size_t i = 0;
				i < static_cast<size_t>(RT5650_GALLIUM_HWEQ_PRIVATE_COUNT);
				i++) {
			status = write_and_verify_private_register(fd, address,
				kGalliumHweqPrivateRegisters[i],
				snapshot->galliumHweqPrivate[i]);
			if (status != 0 && firstError == 0)
				firstError = status;
		}
		status = write_and_verify_private_register(fd, address,
			RT5650_PRIVATE_SPEAKER_PROTECTION,
			snapshot->privateSpeakerProtection);
		if (status != 0 && firstError == 0)
			firstError = status;
		RESTORE_REGISTER(RT5650_CLSD_OUT_CTRL, classDOutputControl,
			"CLSD_OUT_CTRL");
		RESTORE_REGISTER(RT5650_EQ_CTRL2, equalizerControl2, "EQ_CTRL2");
	}

	if (restoreLinuxProtection) {
		/*
		    Linux programs speaker protection while class-D is off. Mute
		    and remove all three class-D power bits before restoring the
		    prior protection state, then restore power and the exact mute
		    state last.
		*/
		status = write_and_verify_register(fd, address, RT5650_SPK_VOL,
			static_cast<uint16_t>(snapshot->speakerVolume
				| RT5650_SPK_SWITCH_MASK), "SPK_VOL protection restore");
		if (status != 0 && firstError == 0)
			firstError = status;
		status = write_and_verify_register(fd, address, RT5650_PWR_DIG1,
			static_cast<uint16_t>(snapshot->digitalPower1
				& static_cast<uint16_t>(~RT5650_CLASS_D_POWER)),
			"PWR_DIG1 protection restore");
		if (status != 0 && firstError == 0)
			firstError = status;
		status = write_and_verify_private_register(fd, address,
			RT5650_PRIVATE_SPEAKER_PROTECTION,
			snapshot->privateSpeakerProtection);
		if (status != 0 && firstError == 0)
			firstError = status;
		RESTORE_REGISTER(RT5650_CLSD_OUT_CTRL1, classDOutputControl1,
			"CLSD_OUT_CTRL1");
		RESTORE_REGISTER(RT5650_GEN_CTRL3, generalControl3, "GEN_CTRL3");
		RESTORE_REGISTER(RT5650_CLSD_OUT_CTRL, classDOutputControl,
			"CLSD_OUT_CTRL");
	}

	RESTORE_REGISTER(RT5650_PWR_DIG2, digitalPower2, "PWR_DIG2");
	if (restoreSpeakerVolume) {
		status = write_and_verify_register(fd, address, RT5650_MICBIAS,
			static_cast<uint16_t>(snapshot->micBias
				| RT5650_SPK_VOLUME_RC_CLOCK), "MICBIAS volume restore");
		if (status != 0 && firstError == 0)
			firstError = status;
		status = write_and_verify_register(fd, address, RT5650_SPK_VOL,
			snapshot->speakerVolume, "SPK_VOL");
		if (status != 0 && firstError == 0)
			firstError = status;
		if (status == 0 && snooze(RT5650_SPK_VOLUME_SETTLE_US) != 0
				&& firstError == 0) {
			firstError = errno;
		}
		RESTORE_REGISTER(RT5650_MICBIAS, micBias, "MICBIAS");
	}
	/*
	    Gallium HWEQ restoration leaves the speaker route and exact channel
	    mute state in place before recreating Linux's class-D power edge.
	*/
	RESTORE_REGISTER(RT5650_PWR_DIG1, digitalPower1, "PWR_DIG1");
	RESTORE_REGISTER(RT5650_ASRC1, asrcPower, "ASRC1");

#undef RESTORE_REGISTER

	if (firstError == 0) {
		printf("TERRA_HAPTIC_HP_RESTORED hp=0x%04x spk=0x%04x "
			"spkmix=0x%04x/0x%04x spo=0x%04x clsdmode=0x%04x "
			"clsd=0x%04x/0x%04x private1c=0x%04x eq2=0x%04x "
			"dac2vol=0x%04x "
			"dacctrl=0x%04x stodac=0x%04x monomix=0x%04x adac=0x%04x "
			"hpomix=0x%04x/0x%04x hpo=0x%04x "
			"haptic=0x%04x/0x%04x "
			"cbj=0x%04x/0x%04x jd3=0x%04x cp=0x%04x "
			"dig1=0x%04x dig2=0x%04x asrc1=0x%04x\n",
			snapshot->headphoneVolume, snapshot->speakerVolume,
			snapshot->speakerMixerLeft, snapshot->speakerMixerRight,
			snapshot->speakerOutputMixer, snapshot->classDOutputMode,
			snapshot->classDOutputControl,
			snapshot->classDOutputControl1,
			snapshot->privateSpeakerProtection,
			snapshot->equalizerControl2,
			snapshot->dac2DigitalVolume,
			snapshot->dacControl, snapshot->stereoDacMixer,
			snapshot->monoDacMixer,
			snapshot->analogDacSource, snapshot->hpomixLeft,
			snapshot->hpomixRight, snapshot->hpoMixer,
			snapshot->hapticControl1,
			snapshot->hapticControl2,
			snapshot->input1Control1, snapshot->input1Control2,
			snapshot->jackDetectControl3, snapshot->chargePump,
			snapshot->digitalPower1, snapshot->digitalPower2,
			snapshot->asrcPower);
	}

	return firstError;
}


static int
prepare_combo_jack(int fd, i2c_addr address, const codec_snapshot* saved,
	uint16_t* jackType, uint16_t* activeInput1Control1,
	uint16_t* activeInput1Control2)
{
	uint16_t input1Control3;
	uint16_t manualInput1Control2;
	uint16_t registerValue;
	int status;

	if (saved == NULL || jackType == NULL || activeInput1Control1 == NULL
			|| activeInput1Control2 == NULL) {
		return EINVAL;
	}

	/*
	    This is the synchronous insertion half of Linux R52
	    rt5645_jack_detect(). The playback helper deliberately does not
	    enable the codec IRQ, GPIO IRQ routing, or button handling.
	*/
	status = write_and_verify_register(fd, address, RT5650_CHARGE_PUMP,
		RT5650_CHARGE_PUMP_JACK_DETECT, "CHARGE_PUMP jack detect");
	if (status != 0)
		return status;
	/*
	    JD_CTRL3[15:12] reports comparator status while [7:4] is writable.
	    Linux uses regmap_write() here, so verify only the programmed field.
	*/
	status = write_and_verify_masked_register(fd, address, RT5650_JD_CTRL3,
		RT5650_JD_CTRL3_TYPE_DETECT, RT5650_JD_CTRL3_TYPE_DETECT,
		"JD_CTRL3 jack detect");
	if (status != 0)
		return status;

	status = read_required_register(fd, address, RT5650_IN1_CTRL2,
		&registerValue, "IN1_CTRL2");
	if (status != 0)
		return status;
	manualInput1Control2 = replace_masked_value(registerValue,
		RT5650_CBJ_MANUAL_JD, RT5650_CBJ_MANUAL_JD);
	status = write_and_verify_masked_register(fd, address, RT5650_IN1_CTRL2,
		manualInput1Control2, RT5650_CBJ_MANUAL_JD,
		"IN1_CTRL2 manual jack detect");
	if (status != 0)
		return status;

	status = read_required_register(fd, address, RT5650_IN1_CTRL1,
		&registerValue, "IN1_CTRL1");
	if (status != 0)
		return status;
	*activeInput1Control1 = replace_masked_value(registerValue,
		RT5650_CBJ_BST1_ENABLE, RT5650_CBJ_BST1_ENABLE);
	status = write_and_verify_masked_register(fd, address, RT5650_IN1_CTRL1,
		*activeInput1Control1, RT5650_CBJ_BST1_ENABLE,
		"IN1_CTRL1 combo-jack enable");
	if (status != 0)
		return status;

	/* snooze returns a Haiku status directly; it does not set errno. */
	status = snooze(RT5650_JACK_PREPARE_SETTLE_US);
	if (status != B_OK)
		return status;

	status = read_required_register(fd, address, RT5650_IN1_CTRL2,
		&registerValue, "IN1_CTRL2");
	if (status != 0)
		return status;
	*activeInput1Control2 = replace_masked_value(registerValue,
		RT5650_CBJ_MANUAL_JD, 0);
	status = write_and_verify_masked_register(fd, address, RT5650_IN1_CTRL2,
		*activeInput1Control2, RT5650_CBJ_MANUAL_JD,
		"IN1_CTRL2 automatic jack detect");
	if (status != 0)
		return status;

	status = snooze(RT5650_JACK_CLASSIFY_SETTLE_US);
	if (status != B_OK)
		return status;

	status = read_required_register(fd, address, RT5650_IN1_CTRL3,
		&input1Control3, "IN1_CTRL3");
	if (status != 0)
		return status;
	*jackType = static_cast<uint16_t>(input1Control3
		& RT5650_JACK_TYPE_MASK);

	/*
	    Linux's later headphone-amp event replaces the jack-detect charge
	    pump value with the active 0x0e06 setting. The amp is already active
	    here, so restore its exact saved value before generating audio.
	*/
	status = write_and_verify_register(fd, address, RT5650_CHARGE_PUMP,
		saved->chargePump, "CHARGE_PUMP headphone restore");
	if (status != 0)
		return status;

	printf("TERRA_HAPTIC_HP_JACK_PREPARED cbj=0x%04x/0x%04x "
		"jd3=0x%04x cp=0x%04x type=0x%04x\n",
		*activeInput1Control1, *activeInput1Control2,
		RT5650_JD_CTRL3_TYPE_DETECT, saved->chargePump, *jackType);
	return 0;
}


static int
run_haptic_tone(int fd, i2c_addr address, diagnostic_channel channel)
{
	codec_snapshot saved;
	const char* channelName;
	uint16_t activeAnalogDacValue;
	uint16_t activeAnalogDacSource;
	uint16_t activeDacControl;
	uint16_t activeDigitalPower1;
	uint16_t activeDigitalPower2;
	uint16_t activeAsrcPower;
	uint16_t activeHapticControl1;
	uint16_t activeHpoMixer;
	uint16_t activeHpomixLeft;
	uint16_t activeHpomixRight;
	uint16_t activeInput1Control1;
	uint16_t activeInput1Control2;
	uint16_t activeMonoDacMixer;
	uint16_t activeSpeakerMixerLeft;
	uint16_t activeSpeakerOutputMixer;
	uint16_t activeStereoDacMixer;
	uint16_t activeSpeakerMixerRight;
	uint16_t activeSpeakerVolume;
	uint16_t hapticReadback;
	uint16_t hapticStatus;
	uint16_t jackType;
	uint16_t monoDacMuteBit;
	bool useDirectOutput;
	bool useGalliumHweq;
	bool useJackPrepare;
	bool useLinuxProtection;
	bool usePlaybackPath;
	bool useSpeakerDirectDac1;
	bool useSpeakerLeft;
	bool useSpeakerOutput;
	bool useUcmSpeakerVolume;
	int operationStatus;
	int restoreStatus;

	usePlaybackPath = channel == DIAGNOSTIC_PLAYBACK_RIGHT
		|| channel == DIAGNOSTIC_DIRECT_RIGHT
		|| channel == DIAGNOSTIC_JACK_PREPARED_RIGHT
		|| channel == DIAGNOSTIC_SPEAKER_DIRECT_DAC1_LEFT;
	useSpeakerDirectDac1
		= channel == DIAGNOSTIC_SPEAKER_DIRECT_DAC1_LEFT;
	useGalliumHweq
		= channel == DIAGNOSTIC_SPEAKER_LEFT_GALLIUM_HWEQ;
	useSpeakerLeft = channel == DIAGNOSTIC_SPEAKER_LEFT
		|| channel == DIAGNOSTIC_SPEAKER_LEFT_UCM_VOLUME
		|| useGalliumHweq
		|| channel == DIAGNOSTIC_SPEAKER_LEFT_LINUX_PROTECTION
		|| useSpeakerDirectDac1;
	useSpeakerOutput = useSpeakerLeft
		|| channel == DIAGNOSTIC_SPEAKER_RIGHT;
	useDirectOutput = channel == DIAGNOSTIC_DIRECT_RIGHT;
	useJackPrepare = channel == DIAGNOSTIC_JACK_PREPARED_RIGHT;
	useLinuxProtection
		= channel == DIAGNOSTIC_SPEAKER_LEFT_LINUX_PROTECTION;
	useUcmSpeakerVolume
		= channel == DIAGNOSTIC_SPEAKER_LEFT_UCM_VOLUME
		|| useGalliumHweq;
	channelName = useLinuxProtection ? "speaker-left-linux-protection"
		: useGalliumHweq ? "speaker-left-gallium-hweq"
		: useUcmSpeakerVolume ? "speaker-left-ucm-volume"
		: useSpeakerDirectDac1 ? "speaker-direct-dac1-left"
		: useSpeakerLeft ? "speaker-left"
		: useSpeakerOutput ? "speaker-right"
		: useJackPrepare ? "jack-prepared-right"
		: useDirectOutput ? "direct-right"
		: usePlaybackPath ? "playback-right"
		: channel == DIAGNOSTIC_CHANNEL_LEFT ? "left" : "right";
	activeAnalogDacValue = 0;
	activeInput1Control1 = 0;
	activeInput1Control2 = 0;
	jackType = 0;
	monoDacMuteBit = 0;
	if (!usePlaybackPath) {
		activeAnalogDacValue = (channel == DIAGNOSTIC_CHANNEL_LEFT
				|| useSpeakerLeft)
			? 0x0002U : 0x0001U;
		monoDacMuteBit = (channel == DIAGNOSTIC_CHANNEL_LEFT
				|| useSpeakerLeft)
			? RT5650_MONO_DAC_R2_TO_LEFT_MUTE
			: RT5650_MONO_DAC_R2_TO_RIGHT_MUTE;
	}

	operationStatus = read_snapshot(fd, address, &saved, useGalliumHweq);
	if (operationStatus != 0)
		return operationStatus;
	activeInput1Control1 = saved.input1Control1;
	activeInput1Control2 = saved.input1Control2;
	activeSpeakerVolume = saved.speakerVolume;

	if ((!useSpeakerOutput
			&& ((saved.headphoneVolume & RT5650_HP_SWITCH_MASK) != 0
				|| !masked_value_matches(saved.hpomixLeft, 0x0003U,
					0x0002U)
				|| !masked_value_matches(saved.hpomixRight, 0x0003U,
					0x0002U)))
		|| (useSpeakerOutput
			&& ((saved.speakerVolume & RT5650_SPK_SWITCH_MASK) != 0
				|| ((useSpeakerLeft ? saved.speakerMixerLeft
						: saved.speakerMixerRight)
					& RT5650_SPK_DAC1_MUTE)
					!= 0
				|| ((useSpeakerLeft ? saved.speakerMixerLeft
						: saved.speakerMixerRight)
					& RT5650_SPK_DAC2_MUTE)
					== 0
				|| (saved.speakerOutputMixer
						& (useSpeakerLeft ? RT5650_SPO_L_SPKVOL_MUTE
							: RT5650_SPO_R_SPKVOL_MUTE)) != 0
				|| (useSpeakerDirectDac1
					&& !masked_value_matches(saved.speakerOutputMixer,
						RT5650_SPO_DIRECT_DIAGNOSTIC_MASK,
						RT5650_SPO_NORMAL_SPKVOL_ROUTE))
				|| !masked_value_matches(saved.digitalPower1,
					RT5650_CLASS_D_POWER, RT5650_CLASS_D_POWER)
				|| !masked_value_matches(saved.mixerPower,
					useSpeakerLeft ? RT5650_SPK_L_MIXER_POWER
						: RT5650_SPK_R_MIXER_POWER,
					useSpeakerLeft ? RT5650_SPK_L_MIXER_POWER
						: RT5650_SPK_R_MIXER_POWER)
				|| !masked_value_matches(saved.volumePower,
					useSpeakerLeft ? RT5650_SPK_L_VOLUME_POWER
						: RT5650_SPK_R_VOLUME_POWER,
					useSpeakerLeft ? RT5650_SPK_L_VOLUME_POWER
						: RT5650_SPK_R_VOLUME_POWER)
				|| (useSpeakerLeft
					&& !masked_value_matches(saved.classDOutputMode,
						RT5650_CLASS_D_OUTPUT_MODE_MASK,
						RT5650_CLASS_D_MONO_LEFT))
				|| !masked_value_matches(saved.generalControl3,
					RT5650_SPEAKER_DETECT_CLOCK_MASK,
					RT5650_SPEAKER_DETECT_CLOCK_MODE1)
				|| (useLinuxProtection
					&& (saved.privateSpeakerProtection
							!= RT5650_PRIVATE_SPEAKER_PROTECTION_R52
						|| !masked_value_matches(
							saved.classDOutputControl,
							RT5650_CLSD_PROTECTION_MASK,
							RT5650_CLSD_PROTECTION_R52)
						|| saved.classDOutputControl1
							!= RT5650_CLSD_PROTECTION_CONTROL1_R52))
				|| (useGalliumHweq
					&& (saved.equalizerControl2 != 0
						|| saved.privateSpeakerProtection
							!= RT5650_PRIVATE_SPEAKER_PROTECTION_R52
						|| !masked_value_matches(
							saved.classDOutputControl,
							RT5650_CLSD_PROTECTION_MASK,
							RT5650_CLSD_PROTECTION_R52)))))
		|| !masked_value_matches(saved.analogDacSource,
			RT5650_A_DAC2_SOURCE_MASK, 0)
		|| !masked_value_matches(saved.analogDacSource,
			RT5650_A_DAC1_R_SOURCE_MASK, 0)
		|| !masked_value_matches(saved.stereoDacMixer,
			RT5650_STEREO_DAC_R2_TO_RIGHT_MUTE,
			RT5650_STEREO_DAC_R2_TO_RIGHT_MUTE)
		|| (saved.dacControl & RT5650_DAC_R2_MUTE) != 0
		|| !masked_value_matches(saved.hapticControl1,
			RT5650_HAPTIC_ACTUATOR_TYPE_MASK | RT5650_HAPTIC_MODE_MASK
				| RT5650_HAPTIC_FREQUENCY_MASK,
			RT5650_HAPTIC_RESET_FREQUENCY_100_HZ)
		|| saved.hapticControl2 != 0x0064U) {
		fprintf(stderr,
			"route-state gate failed: hp=0x%04x spk=0x%04x "
			"hpomix=0x%04x/0x%04x spkmix=0x%04x/0x%04x "
			"spo=0x%04x clsdmode=0x%04x "
			"clsd=0x%04x/0x%04x private1c=0x%04x eq2=0x%04x "
			"power=0x%04x/0x%04x/0x%04x gen3=0x%04x "
			"stodac=0x%04x adac=0x%04x dacctrl=0x%04x "
			"haptic=0x%04x/0x%04x\n",
			saved.headphoneVolume, saved.speakerVolume,
			saved.hpomixLeft, saved.hpomixRight,
			saved.speakerMixerLeft, saved.speakerMixerRight,
			saved.speakerOutputMixer, saved.classDOutputMode,
			saved.classDOutputControl, saved.classDOutputControl1,
			saved.privateSpeakerProtection,
			saved.equalizerControl2,
			saved.digitalPower1, saved.mixerPower, saved.volumePower,
			saved.generalControl3,
			saved.stereoDacMixer, saved.analogDacSource, saved.dacControl,
			saved.hapticControl1, saved.hapticControl2);
		return EBUSY;
	}

	if (useGalliumHweq) {
		/*
		    GalliumOS's codec probe applies its class-D private patch before
		    the speaker event loads HWEQ and enables any of the three
		    class-D power bits. Mute both speaker-control layers and remove
		    class-D power before reproducing that ordering. The later
		    PWR_DIG1 route write recreates the normal powered state.
		*/
		operationStatus = write_and_verify_register(fd, address,
			RT5650_SPK_VOL, static_cast<uint16_t>(saved.speakerVolume
				| RT5650_SPK_SWITCH_MASK), "SPK_VOL HWEQ setup mute");
		if (operationStatus != 0)
			goto restore;
		operationStatus = write_and_verify_register(fd, address,
			RT5650_PWR_DIG1,
			static_cast<uint16_t>(saved.digitalPower1
				& static_cast<uint16_t>(~RT5650_CLASS_D_POWER)),
			"PWR_DIG1 HWEQ setup");
		if (operationStatus != 0)
			goto restore;
		operationStatus = write_and_verify_private_register(fd, address,
			RT5650_PRIVATE_SPEAKER_PROTECTION,
			RT5650_PRIVATE_SPEAKER_PROTECTION_LINUX);
		if (operationStatus != 0)
			goto restore;
		operationStatus = write_and_verify_register(fd, address,
			RT5650_CLSD_OUT_CTRL,
			replace_masked_value(saved.classDOutputControl,
				RT5650_CLSD_PROTECTION_MASK,
				RT5650_CLSD_PROTECTION_ENABLE),
			"CLSD_OUT_CTRL Gallium setup");
		if (operationStatus != 0)
			goto restore;
		for (size_t i = 0;
				i < static_cast<size_t>(RT5650_GALLIUM_HWEQ_PRIVATE_COUNT);
				i++) {
			operationStatus = write_and_verify_private_register(fd, address,
				kGalliumHweqPrivateRegisters[i],
				kGalliumHweqPrivateValues[i]);
			if (operationStatus != 0)
				goto restore;
		}
		operationStatus = write_and_verify_register(fd, address,
			RT5650_EQ_CTRL2, RT5650_GALLIUM_HWEQ_CONTROL2,
			"EQ_CTRL2 Gallium HWEQ");
		if (operationStatus != 0)
			goto restore;

		printf("TERRA_HAPTIC_HP_GALLIUM_HWEQ private1c=0x%04x->0x%04x "
			"clsd=0x%04x->0x%04x private_count=%u eq2=0x%04x\n",
			saved.privateSpeakerProtection,
			RT5650_PRIVATE_SPEAKER_PROTECTION_LINUX,
			saved.classDOutputControl,
			replace_masked_value(saved.classDOutputControl,
				RT5650_CLSD_PROTECTION_MASK,
				RT5650_CLSD_PROTECTION_ENABLE),
			RT5650_GALLIUM_HWEQ_PRIVATE_COUNT,
			RT5650_GALLIUM_HWEQ_CONTROL2);
	}

	if (useUcmSpeakerVolume) {
		operationStatus = write_and_verify_register(fd, address,
			RT5650_MICBIAS,
			static_cast<uint16_t>(saved.micBias
				| RT5650_SPK_VOLUME_RC_CLOCK), "MICBIAS volume setup");
		if (operationStatus != 0)
			goto restore;
		activeSpeakerVolume = replace_masked_value(saved.speakerVolume,
			RT5650_SPK_VOLUME_MASK, RT5650_SPK_UCM_VOLUME_0_DB);
		operationStatus = write_and_verify_register(fd, address,
			RT5650_SPK_VOL, activeSpeakerVolume, "SPK_VOL UCM volume");
		if (operationStatus != 0)
			goto restore;
		operationStatus = snooze(RT5650_SPK_VOLUME_SETTLE_US);
		if (operationStatus != B_OK) {
			goto restore;
		}
		operationStatus = write_and_verify_register(fd, address,
			RT5650_MICBIAS, saved.micBias, "MICBIAS volume setup release");
		if (operationStatus != 0)
			goto restore;
	}

	if (useLinuxProtection) {
		uint16_t activeClassDOutputControl = replace_masked_value(
			saved.classDOutputControl, RT5650_CLSD_PROTECTION_MASK,
			RT5650_CLSD_PROTECTION_ENABLE);

		/*
		    Linux's 2017 speaker-protection change updated private 0x1c
		    and CLSD_OUT_CTRL together. Its 2026 RT5650 safety fix added
		    CLSD_OUT_CTRL1 and made detector-clock mode 1 persistent.
		    Treat the four settings as one bundle and apply them only
		    while the class-D blocks are muted and powered down.
		*/
		operationStatus = write_and_verify_register(fd, address,
			RT5650_SPK_VOL, static_cast<uint16_t>(saved.speakerVolume
				| RT5650_SPK_SWITCH_MASK), "SPK_VOL protection setup");
		if (operationStatus != 0)
			goto restore;
		operationStatus = write_and_verify_register(fd, address,
			RT5650_PWR_DIG1,
			static_cast<uint16_t>(saved.digitalPower1
				& static_cast<uint16_t>(~RT5650_CLASS_D_POWER)),
			"PWR_DIG1 protection setup");
		if (operationStatus != 0)
			goto restore;
		operationStatus = write_and_verify_private_register(fd, address,
			RT5650_PRIVATE_SPEAKER_PROTECTION,
			RT5650_PRIVATE_SPEAKER_PROTECTION_LINUX);
		if (operationStatus != 0)
			goto restore;
		operationStatus = write_and_verify_register(fd, address,
			RT5650_CLSD_OUT_CTRL1, RT5650_CLSD_PROTECTION_CONTROL1,
			"CLSD_OUT_CTRL1");
		if (operationStatus != 0)
			goto restore;
		operationStatus = write_and_verify_register(fd, address,
			RT5650_GEN_CTRL3, RT5650_SPEAKER_DETECT_CLOCK_MODE1,
			"GEN_CTRL3");
		if (operationStatus != 0)
			goto restore;
		operationStatus = write_and_verify_register(fd, address,
			RT5650_CLSD_OUT_CTRL, activeClassDOutputControl,
			"CLSD_OUT_CTRL");
		if (operationStatus != 0)
			goto restore;
		operationStatus = write_and_verify_register(fd, address,
			RT5650_PWR_DIG1, saved.digitalPower1,
			"PWR_DIG1 protection setup");
		if (operationStatus != 0)
			goto restore;
		operationStatus = write_and_verify_register(fd, address,
			RT5650_SPK_VOL, saved.speakerVolume,
			"SPK_VOL protection setup");
		if (operationStatus != 0)
			goto restore;

		printf("TERRA_HAPTIC_HP_LINUX_PROTECTION "
			"private1c=0x%04x->0x%04x clsd=0x%04x->0x%04x "
			"clsd1=0x%04x->0x%04x gen3=0x%04x->0x%04x\n",
			saved.privateSpeakerProtection,
			RT5650_PRIVATE_SPEAKER_PROTECTION_LINUX,
			saved.classDOutputControl, activeClassDOutputControl,
			saved.classDOutputControl1,
			RT5650_CLSD_PROTECTION_CONTROL1,
			saved.generalControl3,
			RT5650_SPEAKER_DETECT_CLOCK_MODE1);
	}

	if (useJackPrepare) {
		operationStatus = prepare_combo_jack(fd, address, &saved, &jackType,
			&activeInput1Control1, &activeInput1Control2);
		if (operationStatus != 0)
			goto restore;
	}

	/*
	    Terra selects I2S1 ASRC in ASRC2 for both mono filters. Linux's
	    is_using_asrc() consequently requires their ASRC1 supplies as well
	    as PWR_DIG2 filter power. The stereo bypass still uses DAC R2 Volume
	    and its right mono-filter dependency.
	*/
	activeAsrcPower = static_cast<uint16_t>(saved.asrcPower
		| RT5650_PWR_MONO_DAC_ASRC_R);
	if (!usePlaybackPath) {
		activeAsrcPower = static_cast<uint16_t>(activeAsrcPower
			| RT5650_PWR_MONO_DAC_ASRC_L);
	}
	operationStatus = write_and_verify_register(fd, address,
		RT5650_ASRC1, activeAsrcPower, "ASRC1");
	if (operationStatus != 0)
		goto restore;

	if (usePlaybackPath) {
		/*
		    Linux DAPM requires the mono-right filter for DAC R2 Volume,
		    even when that volume feeds the already powered stereo mixer.
		*/
		activeDigitalPower2 = static_cast<uint16_t>(saved.digitalPower2
			| RT5650_PWR_MONO_DAC_FILTER_R);
	} else {
		activeDigitalPower2 = static_cast<uint16_t>(saved.digitalPower2
			| RT5650_PWR_MONO_DAC_FILTER_L
			| RT5650_PWR_MONO_DAC_FILTER_R);
	}
	operationStatus = write_and_verify_register(fd, address,
		RT5650_PWR_DIG2, activeDigitalPower2, "PWR_DIG2");
	if (operationStatus != 0)
		goto restore;

	activeDigitalPower1 = static_cast<uint16_t>(saved.digitalPower1
		| RT5650_PWR_DAC_R2);
	if (!usePlaybackPath) {
		activeDigitalPower1 = static_cast<uint16_t>(activeDigitalPower1
			| RT5650_PWR_DAC_L2);
	}
	operationStatus = write_and_verify_register(fd, address,
		RT5650_PWR_DIG1, activeDigitalPower1, "PWR_DIG1");
	if (operationStatus != 0)
		goto restore;

	activeDacControl = replace_masked_value(saved.dacControl,
		RT5650_DAC_R2_SOURCE_MASK, RT5650_DAC_R2_SOURCE_HAPTIC);
	operationStatus = write_and_verify_register(fd, address,
		RT5650_DAC_CTRL, activeDacControl, "DAC_CTRL");
	if (operationStatus != 0)
		goto restore;

	activeMonoDacMixer = saved.monoDacMixer;
	if (!usePlaybackPath) {
		activeMonoDacMixer = static_cast<uint16_t>(saved.monoDacMixer
			& static_cast<uint16_t>(~monoDacMuteBit));
	}
	operationStatus = write_and_verify_register(fd, address,
		RT5650_MONO_DAC_MIXER, activeMonoDacMixer, "MONO_DAC_MIXER");
	if (operationStatus != 0)
		goto restore;

	activeStereoDacMixer = saved.stereoDacMixer;
	if (usePlaybackPath) {
		activeStereoDacMixer = static_cast<uint16_t>(saved.stereoDacMixer
			& static_cast<uint16_t>(
				~RT5650_STEREO_DAC_R2_TO_RIGHT_MUTE));
	}
	operationStatus = write_and_verify_register(fd, address,
		RT5650_STO_DAC_MIXER, activeStereoDacMixer, "STO_DAC_MIXER");
	if (operationStatus != 0)
		goto restore;

	activeAnalogDacSource = usePlaybackPath
		? replace_masked_value(saved.analogDacSource,
			RT5650_A_DAC1_R_SOURCE_MASK,
			RT5650_A_DAC1_R_SOURCE_STEREO_MIXER)
		: replace_masked_value(saved.analogDacSource,
			RT5650_A_DAC2_SOURCE_MASK, activeAnalogDacValue);
	operationStatus = write_and_verify_register(fd, address,
		RT5650_A_DAC_SOUR, activeAnalogDacSource, "A_DAC_SOUR");
	if (operationStatus != 0)
		goto restore;

	activeSpeakerMixerLeft = saved.speakerMixerLeft;
	if (useGalliumHweq) {
		/* GalliumOS enables both DAC1 and DAC2 speaker-mixer branches. */
		activeSpeakerMixerLeft = static_cast<uint16_t>(
			saved.speakerMixerLeft
			& static_cast<uint16_t>(~(RT5650_SPK_L_DAC1_MUTE
				| RT5650_SPK_L_DAC2_MUTE)));
	}
	else if (useSpeakerLeft && !useSpeakerDirectDac1) {
		/*
		    The RT5650 mixer switches are active-low. Disconnect normal
		    DAC L1 before connecting diagnostic DAC L2 so only the
		    codec-local source can reach the selected class-D channel.
		*/
		activeSpeakerMixerLeft = static_cast<uint16_t>(
			(saved.speakerMixerLeft | RT5650_SPK_L_DAC1_MUTE)
				& static_cast<uint16_t>(~RT5650_SPK_L_DAC2_MUTE));
	}
	operationStatus = write_and_verify_register(fd, address,
		RT5650_SPK_L_MIXER, activeSpeakerMixerLeft, "SPK_L_MIXER");
	if (operationStatus != 0)
		goto restore;

	activeSpeakerMixerRight = saved.speakerMixerRight;
	if (useGalliumHweq) {
		activeSpeakerMixerRight = static_cast<uint16_t>(
			saved.speakerMixerRight
			& static_cast<uint16_t>(~(RT5650_SPK_R_DAC1_MUTE
				| RT5650_SPK_R_DAC2_MUTE)));
	}
	else if (useSpeakerOutput && !useSpeakerLeft) {
		/*
		    Keep the right-leg diagnostic for comparisons before the
		    mono-left selector, but never connect both diagnostic legs.
		*/
		activeSpeakerMixerRight = static_cast<uint16_t>(
			(saved.speakerMixerRight | RT5650_SPK_R_DAC1_MUTE)
				& static_cast<uint16_t>(~RT5650_SPK_R_DAC2_MUTE));
	}
	operationStatus = write_and_verify_register(fd, address,
		RT5650_SPK_R_MIXER, activeSpeakerMixerRight, "SPK_R_MIXER");
	if (operationStatus != 0)
		goto restore;

	activeSpeakerOutputMixer = saved.speakerOutputMixer;
	if (useSpeakerDirectDac1) {
		/*
		    Linux exposes the direct DAC R1 to SPOL switch in the normal
		    DAPM graph. Disconnect every SPKVOL output leg and the other
		    direct DAC legs so this pass tests only DAC1 R, the left
		    class-D stage, and the physical speaker connection.
		*/
		activeSpeakerOutputMixer = replace_masked_value(
			saved.speakerOutputMixer, RT5650_SPO_DIRECT_DIAGNOSTIC_MASK,
			RT5650_SPO_DIRECT_DAC_R1_LEFT_ROUTE);
		operationStatus = write_and_verify_register(fd, address,
			RT5650_SPO_MIXER, activeSpeakerOutputMixer, "SPO_MIXER");
		if (operationStatus != 0)
			goto restore;
	}

	activeHpomixLeft = saved.hpomixLeft;
	if (channel == DIAGNOSTIC_CHANNEL_LEFT) {
		activeHpomixLeft = static_cast<uint16_t>(saved.hpomixLeft
			& static_cast<uint16_t>(~RT5650_HPOMIX_DAC2_MUTE));
	}
	operationStatus = write_and_verify_register(fd, address,
		RT5650_HPOMIXL_CTRL, activeHpomixLeft, "HPOMIXL_CTRL");
	if (operationStatus != 0)
		goto restore;

	activeHpomixRight = saved.hpomixRight;
	if (channel == DIAGNOSTIC_CHANNEL_RIGHT) {
		activeHpomixRight = static_cast<uint16_t>(saved.hpomixRight
			& static_cast<uint16_t>(~RT5650_HPOMIX_DAC2_MUTE));
	}
	operationStatus = write_and_verify_register(fd, address,
		RT5650_HPOMIXR_CTRL, activeHpomixRight, "HPOMIXR_CTRL");
	if (operationStatus != 0)
		goto restore;

	activeHpoMixer = useDirectOutput
		? replace_masked_value(saved.hpoMixer, RT5650_HPO_PATH_MASK,
			RT5650_HPO_DIRECT_DAC1)
		: saved.hpoMixer;
	operationStatus = write_and_verify_register(fd, address,
		RT5650_HPO_MIXER, activeHpoMixer, "HPO_MIXER");
	if (operationStatus != 0)
		goto restore;

	operationStatus = write_and_verify_register(fd, address,
		RT5650_HAPTIC_CTRL2, RT5650_HAPTIC_DURATION_2000_MS,
		"HAPTIC_CTRL2");
	if (operationStatus != 0)
		goto restore;

	activeHapticControl1 = replace_masked_value(saved.hapticControl1,
		RT5650_HAPTIC_ACTUATOR_TYPE_MASK | RT5650_HAPTIC_MODE_MASK
			| RT5650_HAPTIC_FREQUENCY_MASK,
		RT5650_HAPTIC_MODE_ONE_SHOT | RT5650_HAPTIC_FREQUENCY_800_HZ);
	operationStatus = write_and_verify_register(fd, address,
		RT5650_HAPTIC_CTRL1, activeHapticControl1, "HAPTIC_CTRL1");
	if (operationStatus != 0)
		goto restore;

	/*
	    HAPTIC_CTRL1[15] is a write-one trigger. It can clear before software
	    reads the register, so verify the retained mode, type, and frequency
	    fields while deliberately ignoring only that command bit.
	*/
	operationStatus = write_codec_register(fd, address, RT5650_HAPTIC_CTRL1,
		static_cast<uint16_t>(activeHapticControl1 | RT5650_HAPTIC_TRIGGER));
	if (operationStatus != 0) {
		fprintf(stderr, "HAPTIC_CTRL1 trigger write failed: %s (%d)\n",
			strerror(operationStatus), operationStatus);
		goto restore;
	}
	operationStatus = snooze(10000U);
	if (operationStatus != B_OK) {
		fprintf(stderr, "haptic trigger settle interrupted: %s (%d)\n",
			strerror(operationStatus), operationStatus);
		goto restore;
	}
	operationStatus = read_required_register(fd, address,
		RT5650_HAPTIC_CTRL1, &hapticReadback, "HAPTIC_CTRL1");
	if (operationStatus != 0)
		goto restore;
	if (!masked_value_matches(hapticReadback,
			static_cast<uint16_t>(~RT5650_HAPTIC_TRIGGER),
			activeHapticControl1)) {
		fprintf(stderr,
			"HAPTIC_CTRL1 trigger readback mismatch: expected=0x%04x "
			"actual=0x%04x\n", activeHapticControl1, hapticReadback);
		operationStatus = EIO;
		goto restore;
	}
	operationStatus = read_required_register(fd, address,
		RT5650_HAPTIC_CTRL2, &hapticStatus, "HAPTIC_CTRL2");
	if (operationStatus != 0)
		goto restore;
	if (!masked_value_matches(hapticStatus,
			RT5650_HAPTIC_BUSY | RT5650_HAPTIC_DURATION_MASK,
			RT5650_HAPTIC_BUSY | RT5650_HAPTIC_DURATION_2000_MS)) {
		fprintf(stderr,
			"HAPTIC_CTRL2 busy-state mismatch: expected=0x%04x "
			"actual=0x%04x\n",
			RT5650_HAPTIC_BUSY | RT5650_HAPTIC_DURATION_2000_MS,
			hapticStatus);
		operationStatus = EIO;
		goto restore;
	}

	printf("TERRA_HAPTIC_HP_TRIGGERED write=0x%04x read=0x%04x "
		"busy=0x%04x\n",
		static_cast<uint16_t>(activeHapticControl1
			| RT5650_HAPTIC_TRIGGER),
		hapticReadback, hapticStatus);
	printf("TERRA_HAPTIC_HP_ENABLED channel=%s frequency_hz=800 "
		"duration_ms=2000 "
		"dac2vol=0x%04x dacctrl=0x%04x monomix=0x%04x stodac=0x%04x "
		"adac=0x%04x hpomix=0x%04x/0x%04x hpo=0x%04x "
		"spkvol=0x%04x spkmix=0x%04x/0x%04x spo=0x%04x clsdmode=0x%04x "
		"haptic=0x%04x/0x%04x "
		"cbj=0x%04x/0x%04x jack_type=0x%04x "
		"dig1=0x%04x dig2=0x%04x asrc1=0x%04x hold_us=%u\n",
		channelName, saved.dac2DigitalVolume, activeDacControl,
		activeMonoDacMixer, activeStereoDacMixer,
		activeAnalogDacSource, activeHpomixLeft, activeHpomixRight,
		activeHpoMixer, activeSpeakerVolume, activeSpeakerMixerLeft,
		activeSpeakerMixerRight,
		activeSpeakerOutputMixer, saved.classDOutputMode,
		activeHapticControl1,
		hapticStatus,
		activeInput1Control1, activeInput1Control2, jackType,
		activeDigitalPower1,
		activeDigitalPower2,
		activeAsrcPower,
		RT5650_DIAGNOSTIC_HOLD_US);
	fflush(stdout);

	operationStatus = snooze(RT5650_DIAGNOSTIC_HOLD_US);
	if (operationStatus != B_OK) {
		fprintf(stderr, "diagnostic hold interrupted: %s (%d)\n",
			strerror(operationStatus), operationStatus);
	}

restore:
	restoreStatus = restore_snapshot(fd, address, &saved,
		useGalliumHweq, useLinuxProtection,
		useLinuxProtection || useUcmSpeakerVolume);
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
	diagnostic_channel channel;
	int closeStatus;
	int fd;
	int status;

	setvbuf(stdout, NULL, _IONBF, 0);
	setvbuf(stderr, NULL, _IONBF, 0);

	if (argc != 2
		|| (strcmp(argv[1], "--left") != 0
			&& strcmp(argv[1], "--right") != 0
			&& strcmp(argv[1], "--playback-right") != 0
			&& strcmp(argv[1], "--direct-right") != 0
			&& strcmp(argv[1], "--jack-prepared-right") != 0
			&& strcmp(argv[1], "--speaker-left") != 0
			&& strcmp(argv[1], "--speaker-left-ucm-volume") != 0
			&& strcmp(argv[1], "--speaker-left-gallium-hweq") != 0
			&& strcmp(argv[1],
				"--speaker-left-linux-protection") != 0
			&& strcmp(argv[1], "--speaker-direct-dac1-left") != 0
			&& strcmp(argv[1], "--speaker-right") != 0)) {
		fprintf(stderr,
			"usage: %s --left|--right|--playback-right|--direct-right|"
			"--jack-prepared-right|--speaker-left|"
			"--speaker-left-ucm-volume|"
			"--speaker-left-gallium-hweq|"
			"--speaker-left-linux-protection|--speaker-direct-dac1-left|"
			"--speaker-right\n",
			argv[0]);
		return 2;
	}
	if (strcmp(argv[1], "--left") == 0)
		channel = DIAGNOSTIC_CHANNEL_LEFT;
	else if (strcmp(argv[1], "--right") == 0)
		channel = DIAGNOSTIC_CHANNEL_RIGHT;
	else if (strcmp(argv[1], "--playback-right") == 0)
		channel = DIAGNOSTIC_PLAYBACK_RIGHT;
	else if (strcmp(argv[1], "--direct-right") == 0)
		channel = DIAGNOSTIC_DIRECT_RIGHT;
	else if (strcmp(argv[1], "--speaker-left") == 0)
		channel = DIAGNOSTIC_SPEAKER_LEFT;
	else if (strcmp(argv[1], "--speaker-left-ucm-volume") == 0)
		channel = DIAGNOSTIC_SPEAKER_LEFT_UCM_VOLUME;
	else if (strcmp(argv[1], "--speaker-left-gallium-hweq") == 0)
		channel = DIAGNOSTIC_SPEAKER_LEFT_GALLIUM_HWEQ;
	else if (strcmp(argv[1],
			"--speaker-left-linux-protection") == 0) {
		channel = DIAGNOSTIC_SPEAKER_LEFT_LINUX_PROTECTION;
	}
	else if (strcmp(argv[1], "--speaker-direct-dac1-left") == 0)
		channel = DIAGNOSTIC_SPEAKER_DIRECT_DAC1_LEFT;
	else if (strcmp(argv[1], "--speaker-right") == 0)
		channel = DIAGNOSTIC_SPEAKER_RIGHT;
	else
		channel = DIAGNOSTIC_JACK_PREPARED_RIGHT;

	fd = open(busPath, O_RDWR);
	if (fd < 0) {
		status = errno;
		fprintf(stderr, "%s open failed: %s (%d)\n", busPath,
			strerror(status), status);
		return 1;
	}

	status = confirm_active_playback(fd, address);
	if (status == 0)
		status = run_haptic_tone(fd, address, channel);

	closeStatus = close(fd);
	if (closeStatus != 0 && status == 0) {
		status = errno;
		fprintf(stderr, "%s close failed: %s (%d)\n", busPath,
			strerror(status), status);
	}

	if (status != 0)
		return 1;

	printf("TERRA_HAPTIC_HP_COMPLETE\n");
	return 0;
}

/* end of terra_rt5650_haptic_headphone.cpp */
