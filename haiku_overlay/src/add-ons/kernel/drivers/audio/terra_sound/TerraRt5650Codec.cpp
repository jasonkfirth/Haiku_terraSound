/*
    Project: Haiku Terra Sound
    --------------------------

    File: TerraRt5650Codec.cpp

    Purpose:

        Program the Asus C202S RT5650 using the ChromiumOS R52 codec
        headphone sequence, with internal speakers quarantined after damage.

    Responsibilities:

        * perform checked 8-bit-register, 16-bit-value I2C operations
        * apply the Linux RT5650 reset and private-register patches
        * configure the Terra AIF1, TDM, ASRC, and PLL settings
        * poll jack state without enabling codec interrupts
        * keep SPOL/SPOR muted and class-D power disabled
        * reject speaker diagnostics without touching the hardware
        * recover the programmed playback path after a codec reset
        * reverse the powered path without touching firmware-owned MCLK
        * collect bounded read-only evidence from public codec registers

    This file intentionally does NOT contain:

        * Intel SST firmware, DMA, IPC, or interrupt handling
        * a generic RT5645/RT5650 codec driver
        * capture, codec IRQ handling, or mixer UI support
*/


#include "TerraRt5650Codec.h"

#include <string.h>


/* ------------------------------------------------------------------------- */
/* Codec identity and register addresses                                     */
/* ------------------------------------------------------------------------- */

#define TERRA_RT5650_VENDOR_ID_REG 0xfd
#define TERRA_RT5650_VENDOR_ID1_REG 0xfe
#define TERRA_RT5650_VENDOR_ID2_REG 0xff
#define TERRA_RT5650_DEVICE_ID 0x6419

#define RT5650_RESET 0x00
#define RT5650_SPK_VOL 0x01
#define RT5650_HP_VOL 0x02
#define RT5650_IN1_CTRL1 0x0a
#define RT5650_IN1_CTRL2 0x0b
#define RT5650_IN1_CTRL3 0x0c
#define RT5650_DAC1_DIG_VOL 0x19
#define RT5650_DAC_CTRL 0x1b
#define RT5650_AD_DA_MIXER 0x29
#define RT5650_STO_DAC_MIXER 0x2a
#define RT5650_MONO_DAC_MIXER 0x2b
#define RT5650_A_DAC_SOURCE 0x2d
#define RT5650_HPOMIXL_CTRL 0x40
#define RT5650_HPOMIXR_CTRL 0x42
#define RT5650_HPO_MIXER 0x45
#define RT5650_SPK_L_MIXER 0x46
#define RT5650_SPK_R_MIXER 0x47
#define RT5650_SPO_MIXER 0x48
#define RT5650_SPO_CLSD_RATIO 0x4a
#define RT5650_HAPTIC_CTRL1 0x56
#define RT5650_HAPTIC_CTRL2 0x57
#define RT5650_PWR_DIG1 0x61
#define RT5650_PWR_DIG2 0x62
#define RT5650_PWR_ANLG1 0x63
#define RT5650_PWR_ANLG2 0x64
#define RT5650_PWR_MIXER 0x65
#define RT5650_PWR_VOL 0x66
#define RT5650_PRIV_INDEX 0x6a
#define RT5650_PRIV_DATA 0x6c
#define RT5650_I2S1_SDP 0x70
#define RT5650_ADDA_CLK1 0x73
#define RT5650_DMIC_CTRL1 0x75
#define RT5650_TDM_CTRL1 0x77
#define RT5650_TDM_CTRL2 0x78
#define RT5650_TDM_CTRL3 0x79
#define RT5650_TDM_CTRL4 0x7a
#define RT5650_GLB_CLK 0x80
#define RT5650_PLL_CTRL1 0x81
#define RT5650_PLL_CTRL2 0x82
#define RT5650_ASRC1 0x83
#define RT5650_ASRC2 0x84
#define RT5650_ASRC4 0x8a
#define RT5650_DEPOP_M1 0x8e
#define RT5650_DEPOP_M2 0x8f
#define RT5650_DEPOP_M3 0x90
#define RT5650_CHARGE_PUMP 0x91
#define RT5650_MICBIAS 0x93
#define RT5650_A_JD_CTRL1 0x94
#define RT5650_CLSD_OUT_CTRL 0xa0
#define RT5650_CLSD_OUT_CTRL1 0xa1
#define RT5650_EQ_CTRL2 0xb1
#define RT5650_IRQ_CTRL2 0xbd
#define RT5650_GPIO_CTRL1 0xc0
#define RT5650_HP_CALIB_AMP_DET 0xd6
#define RT5650_SV_ZCD1 0xd9
#define RT5650_SV_ZCD2 0xda
#define RT5650_IL_CMD3 0xdd
#define RT5650_VENDOR_PATCH 0xf6
#define RT5650_JD_CTRL3 0xf8
#define RT5650_GEN_CTRL1 0xfa
#define RT5650_GEN_CTRL3 0xfc


/* ------------------------------------------------------------------------- */
/* R52 field values                                                          */
/* ------------------------------------------------------------------------- */

/*
    The values in this section are the results of the named Linux fields, not
    unexplained register dumps. Keeping the masks beside the values makes
    read-modify-write behavior reviewable without depending on Linux regmap.
*/

#define RT5650_HEADPHONE_SWITCH_MASK 0xc0c0
#define RT5650_HEADPHONE_CHANNEL_SWITCH_MASK 0x4040
#define RT5650_HEADPHONE_DAPM_SWITCH_MASK 0x8080
#define RT5650_HEADPHONE_VOLUME_MASK 0x3f3f
#define RT5650_HEADPHONE_TERRA_MAX_VOLUME 0x1111
#define RT5650_SPEAKER_CHANNEL_SWITCH_MASK 0x4040
#define RT5650_SPEAKER_DAPM_SWITCH_MASK 0x8080
#define RT5650_SPEAKER_SWITCH_MASK \
	(RT5650_SPEAKER_CHANNEL_SWITCH_MASK | RT5650_SPEAKER_DAPM_SWITCH_MASK)
#define RT5650_SPEAKER_VOLUME_MASK 0x3f3f
#define RT5650_SPEAKER_TERRA_MAX_VOLUME 0x0c0c
#define RT5650_SPEAKER_VOLUME_CLOCK_POWER 0x0010
#define RT5650_SPEAKER_VOLUME_CLOCK_SETTLE_US 200000
#define RT5650_DAC1_MIX_MASK 0x4040
#define RT5650_STEREO_DAC_MIX_MASK 0x4040
#define RT5650_STEREO_DAC_R2_TO_RIGHT_MUTE 0x0010
#define RT5650_HPOVOL_DAC1_MASK 0x0001
#define RT5650_HPO_HPVOL_MASK 0x2000
#define RT5650_SPEAKER_DAC1_MASK 0x0002
#define RT5650_SPEAKER_DAC2_MASK 0x0004
#define RT5650_SPEAKER_OUTPUT_VOLUME_MASK 0x2001
#define RT5650_SPEAKER_DIRECT_ROUTE_MASK 0xf005
#define RT5650_SPEAKER_NORMAL_VOLUME_ROUTE 0xd004
#define RT5650_SPEAKER_DIRECT_DAC_R1_LEFT_ROUTE 0xb005

#define RT5650_DAC_R2_SOURCE_MASK 0x0007
#define RT5650_DAC_R2_SOURCE_HAPTIC 0x0004
#define RT5650_MONO_DAC_R2_TO_LEFT_MUTE 0x0400
#define RT5650_A_DAC2_SOURCE_MASK 0x0003
#define RT5650_A_DAC2_SOURCE_MONO_LEFT 0x0002
#define RT5650_A_DAC1_R_SOURCE_MASK 0x0004
#define RT5650_A_DAC1_R_SOURCE_STEREO_MIXER 0x0004
#define RT5650_DAC_L2_POWER 0x0080
#define RT5650_DAC_R2_POWER 0x0040
#define RT5650_MONO_DAC_FILTER_POWER 0x0600
#define RT5650_MONO_DAC_RIGHT_FILTER_POWER 0x0200
#define RT5650_MONO_DAC_ASRC_POWER 0x0300
#define RT5650_MONO_DAC_RIGHT_ASRC_POWER 0x0100

#define RT5650_HAPTIC_TRIGGER 0x8000
#define RT5650_HAPTIC_ACTUATOR_TYPE_MASK 0x4000
#define RT5650_HAPTIC_MODE_MASK 0x3000
#define RT5650_HAPTIC_MODE_ONE_SHOT 0x1000
#define RT5650_HAPTIC_FREQUENCY_MASK 0x0fff
#define RT5650_HAPTIC_FREQUENCY_800_HZ 0x0888
#define RT5650_HAPTIC_BUSY 0x4000
#define RT5650_HAPTIC_DURATION_MASK 0x0fff
#define RT5650_HAPTIC_DURATION_2000_MS 0x0c80
#define RT5650_HAPTIC_TRIGGER_SETTLE_US 10000
#define RT5650_HAPTIC_DIAGNOSTIC_HOLD_US 2250000
#define RT5650_SPEAKER_SELF_TEST_VOLUME 0x0808

#define RT5650_I2S1_TERRA_MASK 0x8133
#define RT5650_I2S1_TERRA_VALUE 0x8123
#define RT5650_TDM_TERRA_MASK 0x8ff0
#define RT5650_TDM_TERRA_VALUE 0x85a0
#define RT5650_ADDA_PRE_DIV_MASK 0x7000
#define RT5650_ADDA_PRE_DIV_TWO 0x1000
#define RT5650_ASRC_SOURCE_MASK 0xffff
#define RT5650_ASRC_SOURCE_I2S1 0x1111

#define RT5650_PLL_SOURCE_MASK 0x3800
#define RT5650_PLL_SOURCE_MCLK 0x0000
#define RT5650_SYSCLK_SOURCE_MASK 0xc000
#define RT5650_SYSCLK_PLL1 0x4000
#define RT5650_SYSCLK_RCCLK 0x8000
#define RT5650_PLL_POWER 0x0200

#define RT5650_BIAS_REFERENCE_MASK 0xa810
#define RT5650_BIAS_FAST_REFERENCE_MASK 0x4008
#define RT5650_BIAS_ALL_MASK 0xe818
#define RT5650_HEADPHONE_AMP_POWER_MASK 0x00c0
#define RT5650_DIGITAL_GATE 0x0001
#define RT5650_PLAYBACK_ASRC_POWER 0x0c00
#define RT5650_PLAYBACK_DIG1_POWER 0x9800
#define RT5650_I2S1_POWER 0x8000
#define RT5650_STEREO_DAC_POWER 0x1800
#define RT5650_CLASS_D_POWER 0x0301
#define RT5650_STEREO_DAC_FILTER_POWER 0x0800
#define RT5650_HEADPHONE_JD_POWER 0x0004
#define RT5650_HEADPHONE_MIXER_POWER 0x00c2
#define RT5650_HEADPHONE_VOLUME_POWER 0x0c20
#define RT5650_HEADPHONE_MIXER_BLOCK_POWER 0x00c0
#define RT5650_HEADPHONE_VOLUME_BLOCK_POWER 0x0c00
#define RT5650_JACK_LDO_POWER 0x0002
#define RT5650_MIC_DETECT_POWER 0x0020
#define RT5650_SPEAKER_MIXER_POWER 0x3000
#define RT5650_SPEAKER_VOLUME_POWER 0xc000
#define RT5650_CLASS_D_DETECTOR_CLOCK_MASK 0x0600
#define RT5650_CLASS_D_DETECTOR_CLOCK_MODE1 0x0200
#define RT5650_CBJ_BST1_ENABLE 0x0004
#define RT5650_CBJ_MANUAL_JD 0x1000
#define RT5650_JD_CTRL3_TYPE_DETECT 0x00f0
#define RT5650_CHARGE_PUMP_JACK_DETECT 0x0006
#define RT5650_JACK_TYPE_MASK 0x0007
#define RT5650_JACK_ABSENT_STATUS 0x0020
#define RT5650_JACK_MODE_MASK 0x0003
#define RT5650_JACK_MODE_TERRA 0x0002
#define RT5650_JACK_PREPARE_SETTLE_US 100000
#define RT5650_JACK_CLASSIFY_SETTLE_US 600000

#define RT5650_DEPOP_HP_PREPARE 0x3100
#define RT5650_CHARGE_PUMP_HP 0x0e06
#define RT5650_DEPOP_HP_START 0x000d
#define RT5650_DEPOP_HP_CO_ENABLE 0x0010
#define RT5650_DEPOP_HP_STOP 0x0001
#define RT5650_DEPOP_HP_PARAMETERS 0x0737
#define RT5650_DEPOP_STANDBY 0x1140
#define RT5650_DEPOP_OFF 0x1100

#define RT5650_PRIVATE_HP_DCC_INT1 0x77
#define RT5650_PRIVATE_HP_DCC_VALUE 0x9f01
#define RT5650_PRIVATE_HP_DCC_BUSY 0x8000
#define RT5650_PRIVATE_HP_CALIBRATION 0x3e
#define RT5650_PRIVATE_HP_CALIBRATION_VALUE 0x7400
#define RT5650_PRIVATE_MAMP_INT_REG2 0x37
#define RT5650_PRIVATE_MAMP_INT_VALUE 0xfc00

/* Current Linux bounds the RT5650 DCC completion wait to about 20 ms. */
#define RT5650_HP_DCC_POLL_ATTEMPTS 20
#define RT5650_HP_DCC_POLL_DELAY_US 1000


/* ------------------------------------------------------------------------- */
/* Register access                                                           */
/* ------------------------------------------------------------------------- */

/*
    Haiku's I2C device interface separates bus ownership from a transfer.
    Every command must therefore be bracketed by acquire_bus() and
    release_bus(), even though the Terra playback semaphore already serializes
    this driver's codec state. The bus lock also excludes unrelated devices
    using the same controller.
*/
static status_t
rt5650_read(terra_rt5650_codec* codec, uint8 reg, uint16* value)
{
	uint8 buffer[2] = { 0, 0 };
	status_t status;

	if (codec == NULL || codec->bus == NULL || value == NULL)
		return B_BAD_VALUE;
	if (codec->bus->exec_command == NULL
			|| codec->bus->acquire_bus == NULL
			|| codec->bus->release_bus == NULL) {
		return B_NO_INIT;
	}

	status = codec->bus->acquire_bus(codec->cookie);
	codec->lastRegister = reg;
	codec->lastStatus = status;
	if (status != B_OK)
		return status;
	status = codec->bus->exec_command(codec->cookie, I2C_OP_READ_STOP,
		&reg, sizeof(reg), buffer, sizeof(buffer));
	codec->bus->release_bus(codec->cookie);
	codec->lastStatus = status;
	if (status != B_OK)
		return status;

	*value = static_cast<uint16>((static_cast<uint16>(buffer[0]) << 8)
		| static_cast<uint16>(buffer[1]));
	codec->lastValue = *value;
	return B_OK;
}


static status_t
rt5650_write(terra_rt5650_codec* codec, uint8 reg, uint16 value)
{
	uint8 buffer[2];
	status_t status;

	if (codec == NULL || codec->bus == NULL)
		return B_BAD_VALUE;
	if (codec->bus->exec_command == NULL
			|| codec->bus->acquire_bus == NULL
			|| codec->bus->release_bus == NULL) {
		return B_NO_INIT;
	}

	/*
	    Defense in depth below route selection: no retained diagnostic or new
	    caller may energize class D, open a speaker mute, or trigger haptics.
	    Reject the write rather than silently changing the caller's value.
	*/
	if (kTerraRt5650SpeakerQuarantined
			&& ((reg == RT5650_PWR_DIG1 && (value & RT5650_CLASS_D_POWER) != 0)
				|| (reg == RT5650_SPK_VOL
					&& (value & RT5650_SPEAKER_SWITCH_MASK)
						!= RT5650_SPEAKER_SWITCH_MASK)
				|| (reg == RT5650_HAPTIC_CTRL1
					&& (value & RT5650_HAPTIC_TRIGGER) != 0))) {
		codec->lastRegister = reg;
		codec->lastValue = value;
		codec->lastStatus = B_NOT_ALLOWED;
		return B_NOT_ALLOWED;
	}

	buffer[0] = static_cast<uint8>(value >> 8);
	buffer[1] = static_cast<uint8>(value & 0xff);
	status = codec->bus->acquire_bus(codec->cookie);
	codec->lastRegister = reg;
	codec->lastValue = value;
	codec->lastStatus = status;
	if (status != B_OK)
		return status;
	status = codec->bus->exec_command(codec->cookie, I2C_OP_WRITE_STOP,
		&reg, sizeof(reg), buffer, sizeof(buffer));
	codec->bus->release_bus(codec->cookie);
	codec->lastStatus = status;
	return status;
}


static status_t
rt5650_write_checked(terra_rt5650_codec* codec, uint8 reg, uint16 value)
{
	uint16 actual;
	status_t status;

	status = rt5650_write(codec, reg, value);
	if (status != B_OK)
		return status;

	status = rt5650_read(codec, reg, &actual);
	if (status != B_OK)
		return status;
	if (actual != value) {
		codec->lastStatus = B_BAD_DATA;
		return B_BAD_DATA;
	}

	return B_OK;
}


static status_t
rt5650_update_checked(terra_rt5650_codec* codec, uint8 reg, uint16 mask,
	uint16 value)
{
	uint16 before;
	uint16 after;
	uint16 next;
	status_t status;

	status = rt5650_read(codec, reg, &before);
	if (status != B_OK)
		return status;

	next = static_cast<uint16>((before & ~mask) | (value & mask));
	if (next != before) {
		status = rt5650_write(codec, reg, next);
		if (status != B_OK)
			return status;
	}

	status = rt5650_read(codec, reg, &after);
	if (status != B_OK)
		return status;
	if ((after & mask) != (value & mask)) {
		codec->lastStatus = B_BAD_DATA;
		return B_BAD_DATA;
	}

	return B_OK;
}


/*
    Private RT5650 registers are selected through public register 0x6a and
    transferred through the single data window at 0x6c. Linux regmap hides
    this selector transaction; Haiku must perform and verify it explicitly.
*/
static status_t
rt5650_private_write_checked(terra_rt5650_codec* codec, uint8 privateReg,
	uint16 value)
{
	uint16 actual;
	status_t status;

	status = rt5650_write(codec, RT5650_PRIV_INDEX, privateReg);
	if (status != B_OK)
		return status;
	status = rt5650_write(codec, RT5650_PRIV_DATA, value);
	if (status != B_OK)
		return status;

	status = rt5650_write(codec, RT5650_PRIV_INDEX, privateReg);
	if (status != B_OK)
		return status;
	status = rt5650_read(codec, RT5650_PRIV_DATA, &actual);
	if (status != B_OK)
		return status;
	if (actual != value) {
		codec->lastStatus = B_BAD_DATA;
		return B_BAD_DATA;
	}

	return B_OK;
}


/*
    Linux uses regmap_write(), without a readback, for the headphone depop
    private registers. These registers drive an active analog sequence rather
    than retaining ordinary mixer configuration. Reading them immediately can
    observe a transitional value or add an unsupported bus transaction while
    the analog hardware is settling.
*/
static status_t
rt5650_private_write(terra_rt5650_codec* codec, uint8 privateReg, uint16 value)
{
	status_t status;

	status = rt5650_write(codec, RT5650_PRIV_INDEX, privateReg);
	if (status != B_OK)
		return status;

	return rt5650_write(codec, RT5650_PRIV_DATA, value);
}


static status_t
rt5650_private_read(terra_rt5650_codec* codec, uint8 privateReg, uint16* value)
{
	status_t status;

	if (value == NULL)
		return B_BAD_VALUE;

	status = rt5650_write(codec, RT5650_PRIV_INDEX, privateReg);
	if (status != B_OK)
		return status;

	return rt5650_read(codec, RT5650_PRIV_DATA, value);
}


static void
rt5650_record_playback_failure(terra_rt5650_codec* codec,
	terra_rt5650_playback_stage stage, status_t status)
{
	if (codec == NULL)
		return;

	codec->lastPlaybackFailureStage = static_cast<uint8>(stage);
	codec->lastPlaybackFailureRegister = codec->lastRegister;
	codec->lastPlaybackFailureValue = codec->lastValue;
	if (stage == TERRA_RT5650_STAGE_TRANSPORT_CLOCK
			|| stage == TERRA_RT5650_STAGE_TRANSPORT_ROUTE) {
		/* The failing operation was external, not the previous I2C access. */
		codec->lastPlaybackFailureRegister = 0;
		codec->lastPlaybackFailureValue = 0;
	}
	codec->lastPlaybackFailureStatus = status;
}


/*
    Shutdown continues after an I2C error. Keep the first transfer's evidence
    across later successful steps, including nested output shutdown helpers.
*/
struct rt5650_failure {
	status_t status;
	uint8 reg;
	uint16 value;
};


static void
rt5650_keep_first_failure(const terra_rt5650_codec* codec, status_t status,
	rt5650_failure* failure)
{
	if (status != B_OK && failure->status == B_OK) {
		failure->status = status;
		failure->reg = codec->lastRegister;
		failure->value = codec->lastValue;
	}
}


static status_t
rt5650_restore_failure(terra_rt5650_codec* codec,
	const rt5650_failure& failure)
{
	if (failure.status != B_OK) {
		codec->lastRegister = failure.reg;
		codec->lastValue = failure.value;
		codec->lastStatus = failure.status;
	}
	return failure.status;
}


/* ------------------------------------------------------------------------- */
/* Codec identification and R52 probe patch                                  */
/* ------------------------------------------------------------------------- */

void
terra_rt5650_bind(terra_rt5650_codec* codec, i2c_device_interface* bus,
	i2c_device cookie, uint16 address)
{
	if (codec == NULL)
		return;

	memset(codec, 0, sizeof(*codec));
	codec->bus = bus;
	codec->cookie = cookie;
	codec->address = address;
	codec->lastStatus = B_NO_INIT;
	codec->lastJackDetectStatus = B_NO_INIT;
	codec->resetCheckStatus = B_NO_INIT;
	codec->lastOutputSwitchStatus = B_NO_INIT;
	codec->lastShutdownStatus = B_NO_INIT;
	codec->lastSpeakerSelfTestStatus = B_NO_INIT;
	codec->lastSpeakerSelfTestRestoreStatus = B_NO_INIT;
}


status_t
terra_rt5650_confirm(terra_rt5650_codec* codec)
{
	status_t status;

	if (codec == NULL || codec->bus == NULL)
		return B_BAD_VALUE;

	/* A failed read must not retain a previous successful identification. */
	codec->confirmed = false;
	status = rt5650_read(codec, TERRA_RT5650_VENDOR_ID_REG, &codec->vendor);
	if (status != B_OK)
		return status;
	status = rt5650_read(codec, TERRA_RT5650_VENDOR_ID1_REG, &codec->vendor1);
	if (status != B_OK)
		return status;
	status = rt5650_read(codec, TERRA_RT5650_VENDOR_ID2_REG, &codec->deviceId);
	if (status != B_OK)
		return status;

	codec->confirmed = codec->vendor1 == 0x10ec
		&& codec->deviceId == TERRA_RT5650_DEVICE_ID;
	codec->lastStatus = codec->confirmed ? B_OK : B_DEVICE_NOT_FOUND;
	return codec->lastStatus;
}


status_t
terra_rt5650_snapshot(terra_rt5650_codec* codec,
	terra_rt5650_register_snapshot* snapshot)
{
	static const uint8 kRegisters[] = {
		RT5650_SPK_VOL,
		RT5650_HP_VOL,
		RT5650_DAC1_DIG_VOL,
		RT5650_DAC_CTRL,
		RT5650_AD_DA_MIXER,
		RT5650_STO_DAC_MIXER,
		RT5650_A_DAC_SOURCE,
		RT5650_HPOMIXL_CTRL,
		RT5650_HPOMIXR_CTRL,
		RT5650_HPO_MIXER,
		RT5650_SPK_L_MIXER,
		RT5650_SPK_R_MIXER,
		RT5650_SPO_MIXER,
		RT5650_SPO_CLSD_RATIO,
		RT5650_PWR_DIG1,
		RT5650_PWR_DIG2,
		RT5650_PWR_ANLG1,
		RT5650_PWR_ANLG2,
		RT5650_PWR_MIXER,
		RT5650_PWR_VOL,
		RT5650_I2S1_SDP,
		RT5650_ADDA_CLK1,
		RT5650_DMIC_CTRL1,
		RT5650_TDM_CTRL1,
		RT5650_TDM_CTRL2,
		RT5650_TDM_CTRL3,
		RT5650_TDM_CTRL4,
		RT5650_GLB_CLK,
		RT5650_PLL_CTRL1,
		RT5650_PLL_CTRL2,
		RT5650_ASRC1,
		RT5650_ASRC2,
		RT5650_ASRC4,
		RT5650_DEPOP_M1,
		RT5650_DEPOP_M2,
		RT5650_DEPOP_M3,
		RT5650_CHARGE_PUMP,
		RT5650_MICBIAS,
		RT5650_A_JD_CTRL1,
		RT5650_CLSD_OUT_CTRL,
		RT5650_CLSD_OUT_CTRL1,
		RT5650_IRQ_CTRL2,
		RT5650_GPIO_CTRL1,
		RT5650_EQ_CTRL2,
		RT5650_HP_CALIB_AMP_DET,
		RT5650_SV_ZCD1,
		RT5650_SV_ZCD2,
		RT5650_IL_CMD3,
		RT5650_GEN_CTRL1,
		RT5650_GEN_CTRL3
	};
	static const uint8 kPrivateRegisters[] = {
		0x3d,
		0x1c,
		0x20,
		0x21,
		0x23,
		0x3a,
		RT5650_PRIVATE_HP_DCC_INT1,
		RT5650_PRIVATE_HP_CALIBRATION,
		RT5650_PRIVATE_MAMP_INT_REG2
	};
	uint8 savedLastRegister;
	uint16 savedLastValue;
	status_t savedLastStatus;
	status_t status = B_OK;
	uint16 savedPrivateIndex = 0;

	if (codec == NULL || snapshot == NULL)
		return B_BAD_VALUE;
	if (codec->bus == NULL)
		return B_NO_INIT;

	memset(snapshot, 0, sizeof(*snapshot));
	uint16* values[] = {
		&snapshot->speakerVolume,
		&snapshot->headphoneVolume,
		&snapshot->dac1DigitalVolume,
		&snapshot->dacControl,
		&snapshot->adDaMixer,
		&snapshot->stereoDacMixer,
		&snapshot->analogDacSource,
		&snapshot->headphoneVolumeMixerLeft,
		&snapshot->headphoneVolumeMixerRight,
		&snapshot->headphoneOutputMixer,
		&snapshot->speakerMixerLeft,
		&snapshot->speakerMixerRight,
		&snapshot->speakerOutputMixer,
		&snapshot->speakerClassDRatio,
		&snapshot->digitalPower1,
		&snapshot->digitalPower2,
		&snapshot->analogPower1,
		&snapshot->analogPower2,
		&snapshot->mixerPower,
		&snapshot->volumePower,
		&snapshot->i2s1,
		&snapshot->addaClock1,
		&snapshot->dmicControl1,
		&snapshot->tdmControl1,
		&snapshot->tdmControl2,
		&snapshot->tdmControl3,
		&snapshot->tdmControl4,
		&snapshot->globalClock,
		&snapshot->pllControl1,
		&snapshot->pllControl2,
		&snapshot->asrc1,
		&snapshot->asrc2,
		&snapshot->asrc4,
		&snapshot->depopMode1,
		&snapshot->depopMode2,
		&snapshot->depopMode3,
		&snapshot->chargePump,
		&snapshot->micBias,
		&snapshot->analogJackDetect1,
		&snapshot->speakerClassDOutputControl,
		&snapshot->speakerClassDOutputControl1,
		&snapshot->irqControl2,
		&snapshot->gpioControl1,
		&snapshot->equalizerControl2,
		&snapshot->headphoneCalibration,
		&snapshot->softVolumeZeroCross1,
		&snapshot->softVolumeZeroCross2,
		&snapshot->inlineCommand3,
		&snapshot->generalControl1,
		&snapshot->generalControl3
	};
	uint16* privateValues[] = {
		&snapshot->privatePatch3d,
		&snapshot->privatePatch1c,
		&snapshot->privatePatch20,
		&snapshot->privatePatch21,
		&snapshot->privatePatch23,
		&snapshot->privatePatch3a,
		&snapshot->privateHeadphoneDcc,
		&snapshot->privateHeadphoneCalibration,
		&snapshot->privateHeadphoneAmplifier
	};
	if (sizeof(kRegisters) / sizeof(kRegisters[0])
			!= sizeof(values) / sizeof(values[0])) {
		return B_BAD_DATA;
	}
	if (sizeof(kPrivateRegisters) / sizeof(kPrivateRegisters[0])
			!= sizeof(privateValues) / sizeof(privateValues[0])) {
		return B_BAD_DATA;
	}

	savedLastRegister = codec->lastRegister;
	savedLastValue = codec->lastValue;
	savedLastStatus = codec->lastStatus;

	/*
	    terra_sound serializes this call with the device codec semaphore,
	    while rt5650_read() takes the shared I2C controller lock around each
	    transfer. Keep the operation bounded to one pass over public
	    registers and preserve the driver's operational failure evidence.
	*/
	for (size_t index = 0;
			index < sizeof(kRegisters) / sizeof(kRegisters[0]); index++) {
		status = rt5650_read(codec, kRegisters[index], values[index]);
		if (status != B_OK)
			break;
	}

	/*
	    R52 regmap and Depthcharge use the same index/data transactions for
	    private-register diagnostics. Preserve the selected index so a report
	    cannot alter the next private access made by the playback sequence.
	    The device codec semaphore excludes concurrent codec writes, including
	    the jack worker, which does not take the SST operation semaphore.
	*/
	if (status == B_OK)
		status = rt5650_read(codec, RT5650_PRIV_INDEX, &savedPrivateIndex);
	if (status == B_OK) {
		for (size_t index = 0;
				index < sizeof(kPrivateRegisters)
					/ sizeof(kPrivateRegisters[0]); index++) {
			status = rt5650_write(codec, RT5650_PRIV_INDEX,
				kPrivateRegisters[index]);
			if (status != B_OK)
				break;
			status = rt5650_read(codec, RT5650_PRIV_DATA,
				privateValues[index]);
			if (status != B_OK)
				break;
		}

		status_t restoreStatus = rt5650_write(codec, RT5650_PRIV_INDEX,
			static_cast<uint8>(savedPrivateIndex));
		if (status == B_OK)
			status = restoreStatus;
	}

	codec->lastRegister = savedLastRegister;
	codec->lastValue = savedLastValue;
	codec->lastStatus = savedLastStatus;
	return status;
}


status_t
terra_rt5650_check_speaker_path(const terra_rt5650_register_snapshot* snapshot,
	terra_rt5650_path_check* check)
{
	if (snapshot == NULL || check == NULL)
		return B_BAD_VALUE;

	memset(check, 0, sizeof(*check));
	/*
	    Check the normal Terra R52 path from AIF1 through the speaker pins.
	    Use masks for fields we own and include the two independent mute
	    layers. A register accepting a write cannot prove that the amplifier
	    produces a waveform; this result only localizes configuration loss.
	*/
	const terra_rt5650_path_check checks[] = {
		{ RT5650_I2S1_SDP, RT5650_I2S1_TERRA_MASK,
			RT5650_I2S1_TERRA_VALUE, snapshot->i2s1 },
		{ RT5650_TDM_CTRL1, RT5650_TDM_TERRA_MASK,
			RT5650_TDM_TERRA_VALUE, snapshot->tdmControl1 },
		/* RT5650 maps DAC0/1 to wire slots 0/1 in 0x7a, not RT5645's 0x79. */
		{ RT5650_TDM_CTRL4, 0x7700, 0x0100, snapshot->tdmControl4 },
		{ RT5650_ADDA_CLK1, RT5650_ADDA_PRE_DIV_MASK,
			RT5650_ADDA_PRE_DIV_TWO, snapshot->addaClock1 },
		{ RT5650_GLB_CLK, RT5650_SYSCLK_SOURCE_MASK | RT5650_PLL_SOURCE_MASK,
			RT5650_SYSCLK_PLL1, snapshot->globalClock },
		{ RT5650_PLL_CTRL1, 0xffff, 0x0f03, snapshot->pllControl1 },
		{ RT5650_PLL_CTRL2, 0xffff, 0x3000, snapshot->pllControl2 },
		{ RT5650_ASRC1, RT5650_PLAYBACK_ASRC_POWER,
			RT5650_PLAYBACK_ASRC_POWER, snapshot->asrc1 },
		{ RT5650_ASRC2, RT5650_ASRC_SOURCE_MASK,
			RT5650_ASRC_SOURCE_I2S1, snapshot->asrc2 },
		{ RT5650_AD_DA_MIXER, RT5650_DAC1_MIX_MASK, 0, snapshot->adDaMixer },
		/* IF1 is source zero for both DAC1 legs; exclude ADC loopback. */
		{ RT5650_AD_DA_MIXER, 0x8f80, 0x8080, snapshot->adDaMixer },
		/* Linux DAC1 TLV uses seven bits per channel, shifted by one: 87 = 0 dB. */
		{ RT5650_DAC1_DIG_VOL, 0xfefe, 0xaeae, snapshot->dac1DigitalVolume },
		/* DAC1 selects its direct input; analog DAC2 selects Stereo DAC Mixer. */
		{ RT5650_A_DAC_SOURCE, 0x000f, 0, snapshot->analogDacSource },
		{ RT5650_SPK_L_MIXER,
			RT5650_SPEAKER_DAC1_MASK | RT5650_SPEAKER_DAC2_MASK, 0,
			snapshot->speakerMixerLeft },
		{ RT5650_SPK_R_MIXER,
			RT5650_SPEAKER_DAC1_MASK | RT5650_SPEAKER_DAC2_MASK, 0,
			snapshot->speakerMixerRight },
		/* Keep line input, boost and unused fields at their muted defaults. */
		{ RT5650_SPK_L_MIXER, 0x0038, 0x0038, snapshot->speakerMixerLeft },
		{ RT5650_SPK_R_MIXER, 0x0038, 0x0038, snapshot->speakerMixerRight },
		{ RT5650_SPO_MIXER, RT5650_SPEAKER_DIRECT_ROUTE_MASK,
			RT5650_SPEAKER_NORMAL_VOLUME_ROUTE, snapshot->speakerOutputMixer },
		{ RT5650_SPK_VOL, RT5650_SPEAKER_SWITCH_MASK, 0,
			snapshot->speakerVolume },
		{ RT5650_SPK_VOL, RT5650_SPEAKER_VOLUME_MASK,
			RT5650_SPEAKER_TERRA_MAX_VOLUME, snapshot->speakerVolume },
		/* Class-D gain value four is the R52 reset/UCM 0 dB setting. */
		{ RT5650_SPO_CLSD_RATIO, 0x0007, 0x0004, snapshot->speakerClassDRatio },
		{ RT5650_PWR_DIG1, RT5650_PLAYBACK_DIG1_POWER | RT5650_CLASS_D_POWER,
			RT5650_PLAYBACK_DIG1_POWER | RT5650_CLASS_D_POWER,
			snapshot->digitalPower1 },
		{ RT5650_PWR_DIG1, RT5650_DAC_L2_POWER | RT5650_DAC_R2_POWER,
			RT5650_DAC_L2_POWER | RT5650_DAC_R2_POWER, snapshot->digitalPower1 },
		{ RT5650_PWR_DIG2, RT5650_STEREO_DAC_FILTER_POWER,
			RT5650_STEREO_DAC_FILTER_POWER, snapshot->digitalPower2 },
		{ RT5650_PWR_ANLG1, RT5650_BIAS_ALL_MASK, RT5650_BIAS_ALL_MASK,
			snapshot->analogPower1 },
		{ RT5650_PWR_ANLG2, RT5650_PLL_POWER, RT5650_PLL_POWER,
			snapshot->analogPower2 },
		{ RT5650_PWR_MIXER, RT5650_SPEAKER_MIXER_POWER,
			RT5650_SPEAKER_MIXER_POWER, snapshot->mixerPower },
		{ RT5650_PWR_VOL, RT5650_SPEAKER_VOLUME_POWER,
			RT5650_SPEAKER_VOLUME_POWER, snapshot->volumePower },
		{ RT5650_GEN_CTRL1, RT5650_DIGITAL_GATE, RT5650_DIGITAL_GATE,
			snapshot->generalControl1 },
		{ RT5650_GEN_CTRL3, RT5650_CLASS_D_DETECTOR_CLOCK_MASK,
			RT5650_CLASS_D_DETECTOR_CLOCK_MODE1, snapshot->generalControl3 }
	};
	for (size_t index = 0; index < sizeof(checks) / sizeof(checks[0]); index++) {
		if ((checks[index].actual & checks[index].mask) != checks[index].expected) {
			*check = checks[index];
			return B_BAD_DATA;
		}
	}
	return B_OK;
}


static status_t
rt5650_apply_probe_patch(terra_rt5650_codec* codec)
{
	static const struct {
		uint8 reg;
		uint16 value;
	} kPrivatePatch[] = {
		{ 0x3d, 0x3600 },
		{ 0x1c, 0xfd70 },
		{ 0x20, 0x611f },
		{ 0x21, 0x4040 },
		{ 0x23, 0x0004 }
	};
	status_t status;

	/*
	    Depthcharge allows 20 ms after the RT5650 software reset. Linux
	    immediately enters regmap setup, but the bounded delay is the safer
	    behavior for a direct I2C implementation without a regmap cache.
	*/
	/* Never reset an inherited live amplifier merely because our flags are zero. */
	status = terra_rt5650_stop_playback(codec);
	if (status != B_OK)
		return status;
	codec->speakerOffVerified = false;
	status = rt5650_write(codec, RT5650_RESET, 0);
	if (status != B_OK)
		return status;
	snooze(20000);

	status = terra_rt5650_confirm(codec);
	if (status != B_OK)
		return status;

	/* Reset restores class-D channel power bits. Clear and verify them again. */
	status = terra_rt5650_stop_playback(codec);
	if (status != B_OK)
		return status;

	for (size_t index = 0;
			index < sizeof(kPrivatePatch) / sizeof(kPrivatePatch[0]); index++) {
		status = rt5650_private_write_checked(codec, kPrivatePatch[index].reg,
			kPrivatePatch[index].value);
		if (status != B_OK)
			return status;
	}

	/*
	    Both ChromeOS Depthcharge and current Linux write this reset value
	    explicitly. Some RT5645/RT5650 parts do not reliably restore the
	    AD/DA mixer during software reset. Leaving stale ADC loopback bits in
	    this register can contaminate or replace the DAC1 playback source.
	*/
	status = rt5650_write_checked(codec, RT5650_AD_DA_MIXER, 0x8080);
	if (status != B_OK)
		return status;

	status = rt5650_write_checked(codec, RT5650_ASRC4, 0x0120);
	if (status != B_OK)
		return status;

	status = rt5650_write_checked(codec, RT5650_VENDOR_PATCH, 0x0100);
	if (status != B_OK)
		return status;

	/*
	    Later generic Linux added PWR_ANLG1=0x0002, IL_CMD3=0x6728, and
	    private register 0x3a=0x0000 as a separate RT5650 patch. R93 does not
	    add that bundle. Unlike the former R52 startup, however, the checked
	    shutdown above clears inherited headphone amplifier power before
	    preparation. We no longer claim to preserve every R52 reset value.
	*/

	/*
	    Realtek's Linux commit 105e56f1ec335ab62b920882e755da49e81e5b60
	    enables speaker protection with private 0x1c=0xfd70 and this 0x00c0
	    mask. It does NOT change CLSD_OUT_CTRL1. Retain this safety fix even
	    though it postdates R52; matching the older profile is not a reason
	    to remove it. It does not establish electrical safety or lift the
	    hard speaker quarantine.
	*/
	status = rt5650_update_checked(codec, RT5650_CLSD_OUT_CTRL, 0x00c0, 0x00c0);
	if (status != B_OK)
		return status;

	/*
	    Terra is a one-port board and Linux selects JD1 mode 2 for this
	    RT5650. Only the two mode bits are changed here. Codec IRQ generation
	    remains disabled because Haiku polls the stable status bit instead.
	*/
	status = rt5650_update_checked(codec, RT5650_A_JD_CTRL1,
		RT5650_JACK_MODE_MASK, RT5650_JACK_MODE_TERRA);
	if (status != B_OK)
		return status;

	codec->initialized = true;
	return B_OK;
}


/* ------------------------------------------------------------------------- */
/* Terra wired-headphone playback                                            */
/* ------------------------------------------------------------------------- */

static status_t
rt5650_configure_dai_and_clock(terra_rt5650_codec* codec)
{
	status_t status;

	status = rt5650_update_checked(codec, RT5650_ASRC2,
		RT5650_ASRC_SOURCE_MASK, RT5650_ASRC_SOURCE_I2S1);
	if (status != B_OK)
		return status;
	status = rt5650_update_checked(codec, RT5650_I2S1_SDP,
		RT5650_I2S1_TERRA_MASK, RT5650_I2S1_TERRA_VALUE);
	if (status != B_OK)
		return status;
	status = rt5650_update_checked(codec, RT5650_TDM_CTRL1,
		RT5650_TDM_TERRA_MASK, RT5650_TDM_TERRA_VALUE);
	if (status != B_OK)
		return status;
	status = rt5650_update_checked(codec, RT5650_ADDA_CLK1,
		RT5650_ADDA_PRE_DIV_MASK, RT5650_ADDA_PRE_DIV_TWO);
	if (status != B_OK)
		return status;

	/*
	    Later Linux's rl6231 preset produces M=3, N=30, K=3 for 19.2 MHz
	    MCLK and exactly 24.576 MHz SYSCLK. The pinned Terra R52 algorithm
	    has no preset table: it selects M=15, N=85, K=2 (24.564706 MHz).
	    Retain the later coefficients used by the audible R75 headphone test.
	    This is a deliberate difference from R52, not an exact R52 PLL copy.
	*/
	status = rt5650_update_checked(codec, RT5650_GLB_CLK,
		RT5650_PLL_SOURCE_MASK, RT5650_PLL_SOURCE_MCLK);
	if (status != B_OK)
		return status;
	status = rt5650_write_checked(codec, RT5650_PLL_CTRL1, 0x0f03);
	if (status != B_OK)
		return status;
	status = rt5650_write_checked(codec, RT5650_PLL_CTRL2, 0x3000);
	if (status != B_OK)
		return status;

	/* R52 selects SYSCLK in hw_params, before the DAPM supplies power up. */
	return rt5650_update_checked(codec, RT5650_GLB_CLK,
		RT5650_SYSCLK_SOURCE_MASK, RT5650_SYSCLK_PLL1);
}


static status_t
rt5650_set_speaker_volume(terra_rt5650_codec* codec, uint16 volume)
{
	uint8 failureRegister;
	uint16 failureValue;
	status_t clearStatus;
	status_t failureStatus;
	status_t status;

	/*
	    Linux rt5645_spk_put_volsw() powers the codec's 25 MHz RC clock
	    around every Speaker Playback Volume update. Realtek's fix requires
	    this clock for correct volume adjustment. Register readback alone
	    does not test the analog gain, so retain the callback's clock guard.

	    Linux releases the clock through delayed work after 200 ms. Haiku
	    performs the same bounded interval synchronously while playback is
	    being prepared, before the speaker can be unmuted.
	*/
	status = rt5650_update_checked(codec, RT5650_MICBIAS,
		RT5650_SPEAKER_VOLUME_CLOCK_POWER,
		RT5650_SPEAKER_VOLUME_CLOCK_POWER);
	if (status != B_OK)
		return status;

	status = rt5650_update_checked(codec, RT5650_SPK_VOL,
		RT5650_SPEAKER_VOLUME_MASK, volume);
	if (status == B_OK)
		snooze(RT5650_SPEAKER_VOLUME_CLOCK_SETTLE_US);

	failureRegister = codec->lastRegister;
	failureValue = codec->lastValue;
	failureStatus = codec->lastStatus;
	clearStatus = rt5650_update_checked(codec, RT5650_MICBIAS,
		RT5650_SPEAKER_VOLUME_CLOCK_POWER, 0);
	if (status != B_OK) {
		codec->lastRegister = failureRegister;
		codec->lastValue = failureValue;
		codec->lastStatus = failureStatus;
		return status;
	}

	return clearStatus;
}


static status_t
rt5650_configure_output_mixers(terra_rt5650_codec* codec)
{
	status_t status;

	/*
	    These controls are active-low. Terra's R52 HiFi UCM enables both
	    DAC1 stereo legs and then selects either the HPOVOL or SPKVOL path.
	    Program both static mixer graphs here. The DAC1 switches are Linux
	    AUTODISABLE controls, like the physical output mutes: keep them muted
	    until the selected amplifier has completed its power sequence.
	*/
	status = rt5650_update_checked(codec, RT5650_AD_DA_MIXER,
		RT5650_DAC1_MIX_MASK, RT5650_DAC1_MIX_MASK);
	if (status != B_OK)
		return status;
	status = rt5650_update_checked(codec, RT5650_STO_DAC_MIXER,
		RT5650_STEREO_DAC_MIX_MASK, 0);
	if (status != B_OK)
		return status;
	status = rt5650_update_checked(codec, RT5650_HPOMIXL_CTRL,
		RT5650_HPOVOL_DAC1_MASK, 0);
	if (status != B_OK)
		return status;
	status = rt5650_update_checked(codec, RT5650_HPOMIXR_CTRL,
		RT5650_HPOVOL_DAC1_MASK, 0);
	if (status != B_OK)
		return status;
	status = rt5650_update_checked(codec, RT5650_HPO_MIXER,
		RT5650_HPO_HPVOL_MASK, 0);
	if (status != B_OK)
		return status;
	/*
	    Terra's CRAS board policy caps headphones at -13.5 dB. The RT5650
	    control is inverted and advances in 1.5 dB steps from -46.5 dB, so
	    logical step 22 is stored as raw step 17 in each channel.
	*/
	status = rt5650_update_checked(codec, RT5650_HP_VOL,
		RT5650_HEADPHONE_VOLUME_MASK, RT5650_HEADPHONE_TERRA_MAX_VOLUME);
	if (status != B_OK)
		return status;
	status = rt5650_update_checked(codec, RT5650_HP_VOL,
		RT5650_HEADPHONE_SWITCH_MASK, RT5650_HEADPHONE_SWITCH_MASK);
	if (status != B_OK)
		return status;

	/* Do not program an unused speaker gain or route in the quarantined build. */
	if (kTerraRt5650SpeakerQuarantined)
		return B_OK;

	/*
	    The speaker controls below are the exact active-low switches enabled
	    by Terra's chtrt5650 HiFi UCM:

	        SPK MIXL <- DAC L1
	        SPK MIXR <- DAC R1
	        SPOL MIX <- SPKVOL L
	        SPOR MIX <- SPKVOL R

	    CRAS caps the board speaker curve at -6 dB. RT5650 encodes that as
	    raw volume step 12 in each channel.
	*/
	status = rt5650_update_checked(codec, RT5650_SPK_L_MIXER,
		RT5650_SPEAKER_DAC1_MASK, 0);
	if (status != B_OK)
		return status;
	status = rt5650_update_checked(codec, RT5650_SPK_R_MIXER,
		RT5650_SPEAKER_DAC1_MASK, 0);
	if (status != B_OK)
		return status;
	status = rt5650_update_checked(codec, RT5650_SPO_MIXER,
		RT5650_SPEAKER_OUTPUT_VOLUME_MASK, 0);
	if (status != B_OK)
		return status;
	status = rt5650_set_speaker_volume(codec,
		RT5650_SPEAKER_TERRA_MAX_VOLUME);
	if (status != B_OK)
		return status;

	return rt5650_update_checked(codec, RT5650_SPK_VOL,
		RT5650_SPEAKER_SWITCH_MASK, RT5650_SPEAKER_SWITCH_MASK);
}


static status_t
rt5650_prepare_combo_jack(terra_rt5650_codec* codec)
{
	uint8 failureRegister;
	uint16 failureValue;
	uint16 jackStatus;
	status_t failureStatus;
	status_t status;
	bool manualDetectEnabled = false;

	if (codec == NULL)
		return B_BAD_VALUE;

	codec->comboJackPrepared = false;
	codec->comboJackType = 0;

	/*
	    Linux rt5645_jack_detect() runs this insertion sequence before DAPM
	    starts the headphone amplifier. It is not optional analog policy:
	    CBJ_BST1_EN prepares the physical combo-jack path, and omitting it
	    leaves an otherwise correctly clocked DAC inaudible.

	    Haiku deliberately does not enable the codec interrupt or button
	    detector. The currently inserted jack is classified synchronously
	    while the playback semaphore serializes this power transition.
	*/
	status = rt5650_update_checked(codec, RT5650_PWR_MIXER,
		RT5650_JACK_LDO_POWER, RT5650_JACK_LDO_POWER);
	if (status != B_OK)
		goto failed;
	status = rt5650_update_checked(codec, RT5650_PWR_VOL,
		RT5650_MIC_DETECT_POWER, RT5650_MIC_DETECT_POWER);
	if (status != B_OK)
		goto failed;
	status = rt5650_write(codec, RT5650_CHARGE_PUMP,
		RT5650_CHARGE_PUMP_JACK_DETECT);
	if (status != B_OK)
		goto failed;
	status = rt5650_write(codec, RT5650_JD_CTRL3,
		RT5650_JD_CTRL3_TYPE_DETECT);
	if (status != B_OK)
		goto failed;
	status = rt5650_update_checked(codec, RT5650_IN1_CTRL2,
		RT5650_CBJ_MANUAL_JD, RT5650_CBJ_MANUAL_JD);
	if (status != B_OK)
		goto failed;
	manualDetectEnabled = true;
	status = rt5650_update_checked(codec, RT5650_IN1_CTRL1,
		RT5650_CBJ_BST1_ENABLE, RT5650_CBJ_BST1_ENABLE);
	if (status != B_OK)
		goto failed;

	snooze(RT5650_JACK_PREPARE_SETTLE_US);

	status = rt5650_update_checked(codec, RT5650_IN1_CTRL2,
		RT5650_CBJ_MANUAL_JD, 0);
	if (status != B_OK)
		goto failed;
	manualDetectEnabled = false;

	snooze(RT5650_JACK_CLASSIFY_SETTLE_US);

	status = rt5650_read(codec, RT5650_IN1_CTRL3, &jackStatus);
	if (status != B_OK)
		goto failed;

	codec->comboJackType = static_cast<uint8>(
		jackStatus & RT5650_JACK_TYPE_MASK);
	codec->comboJackPrepared = true;
	return B_OK;

failed:
	/*
	    Do not leave manual detection asserted after a partial I2C failure.
	    Preserve the original failing transaction so the driver's playback
	    failure report still identifies the operation which actually failed.
	*/
	failureRegister = codec->lastRegister;
	failureValue = codec->lastValue;
	failureStatus = status;
	if (manualDetectEnabled) {
		rt5650_update_checked(codec, RT5650_IN1_CTRL2,
			RT5650_CBJ_MANUAL_JD, 0);
	}
	codec->lastRegister = failureRegister;
	codec->lastValue = failureValue;
	codec->lastStatus = failureStatus;
	return failureStatus;
}


static status_t
rt5650_detect_jack(terra_rt5650_codec* codec, bool* present)
{
	uint16 value;
	status_t status;

	if (codec == NULL || present == NULL)
		return B_BAD_VALUE;

	status = rt5650_read(codec, RT5650_A_JD_CTRL1, &value);
	codec->lastJackDetectStatus = status;
	if (status != B_OK)
		return status;

	codec->lastJackDetectValue = value;
	*present = (value & RT5650_JACK_ABSENT_STATUS) == 0;
	return B_OK;
}


static status_t
rt5650_recover_after_reset(terra_rt5650_codec* codec)
{
	status_t status;

	if (codec == NULL)
		return B_BAD_VALUE;

	/*
	    A codec reset removes every public and private playback setting but
	    does not change the driver's in-memory flags. In particular, reset
	    value 0x0200 in A_JD_CTRL1 looks like an inserted jack if its mode
	    bits are ignored. Invalidate only the software description here.
	    terra_rt5650_prepare_playback() will then perform the same complete,
	    checked reset and setup sequence used for the first stream.

	    The SST pipeline continues to supply silence during this bounded
	    codec-only recovery. No firmware, DMA, or interrupt state is touched.
	*/
	codec->initialized = false;
	codec->playbackEnabled = false;
	codec->jackPresentKnown = false;
	codec->comboJackPrepared = false;
	codec->comboJackType = 0;
	codec->outputRoute = TERRA_RT5650_OUTPUT_NONE;
	codec->headphoneAmpSequenceStarted = false;
	codec->speakerAmpEnabled = false;
	codec->resetRecoveryCount++;

	status = terra_rt5650_prepare_playback(codec);
	codec->lastOutputSwitchStatus = status;
	return status;
}


static status_t
rt5650_release_combo_jack(terra_rt5650_codec* codec)
{
	rt5650_failure failure = {};
	status_t status;

	if (codec == NULL)
		return B_BAD_VALUE;

#define RT5650_JACK_RELEASE_STEP(expression) \
	do { \
		status = (expression); \
		rt5650_keep_first_failure(codec, status, &failure); \
	} while (0)

	/*
	    This is Linux rt5645_jack_detect(codec, 0) for a non-zero JD mode.
	    LDO2 and JD1 remain powered so the absent jack can still be polled,
	    while the microphone detector and combo-jack boost are released.
	*/
	RT5650_JACK_RELEASE_STEP(rt5650_update_checked(codec, RT5650_HP_VOL,
		RT5650_HEADPHONE_SWITCH_MASK, RT5650_HEADPHONE_SWITCH_MASK));
	RT5650_JACK_RELEASE_STEP(rt5650_update_checked(codec, RT5650_IN1_CTRL2,
		RT5650_CBJ_MANUAL_JD, RT5650_CBJ_MANUAL_JD));
	RT5650_JACK_RELEASE_STEP(rt5650_update_checked(codec, RT5650_IN1_CTRL1,
		RT5650_CBJ_BST1_ENABLE, 0));
	RT5650_JACK_RELEASE_STEP(rt5650_update_checked(codec, RT5650_PWR_VOL,
		RT5650_MIC_DETECT_POWER, 0));

#undef RT5650_JACK_RELEASE_STEP

	codec->comboJackPrepared = false;
	codec->comboJackType = 0;
	return rt5650_restore_failure(codec, failure);
}


static status_t
rt5650_start_headphone_amp(terra_rt5650_codec* codec)
{
	status_t status;
	uint16 dccValue;

	/*
	    This is the CODEC_TYPE_RT5650 branch of Linux R52 hp_amp_power().
	    The RT5645 branch manipulates analog power bits directly, but that is
	    not the sequence selected for Terra's 0x6419 codec. Track entry before
	    the first write so a partial I2C failure still receives the matching
	    best-effort shutdown sequence.
	*/
	codec->headphoneAmpSequenceStarted = true;

	status = rt5650_write(codec, RT5650_DEPOP_M2,
		RT5650_DEPOP_HP_PREPARE);
	if (status != B_OK)
		return status;
	status = rt5650_write(codec, RT5650_CHARGE_PUMP,
		RT5650_CHARGE_PUMP_HP);
	if (status != B_OK)
		return status;
	status = rt5650_write(codec, RT5650_DEPOP_M1,
		RT5650_DEPOP_HP_START);
	if (status != B_OK)
		return status;
	status = rt5650_private_write(codec, RT5650_PRIVATE_HP_DCC_INT1,
		RT5650_PRIVATE_HP_DCC_VALUE);
	if (status != B_OK)
		return status;

	/*
	    HP_DCC_INT1 bit 15 is a hardware busy flag. Polling it matches the
	    current Linux sequence and avoids both continuing calibration early
	    and sleeping longer than this codec instance needs. Every iteration
	    is bounded, and a codec which never clears the bit still receives the
	    same maximum 20 ms settling time used by the older R52 driver.
	*/
	for (uint32 attempt = 0; attempt < RT5650_HP_DCC_POLL_ATTEMPTS;
			attempt++) {
		snooze(RT5650_HP_DCC_POLL_DELAY_US);
		status = rt5650_private_read(codec, RT5650_PRIVATE_HP_DCC_INT1,
			&dccValue);
		if (status != B_OK)
			return status;
		if ((dccValue & RT5650_PRIVATE_HP_DCC_BUSY) == 0)
			break;
	}

	status = rt5650_update_checked(codec, RT5650_DEPOP_M1,
		RT5650_DEPOP_HP_CO_ENABLE, RT5650_DEPOP_HP_CO_ENABLE);
	if (status != B_OK)
		return status;
	status = rt5650_private_write(codec,
		RT5650_PRIVATE_HP_CALIBRATION,
		RT5650_PRIVATE_HP_CALIBRATION_VALUE);
	if (status != B_OK)
		return status;
	status = rt5650_write(codec, RT5650_DEPOP_M3,
		RT5650_DEPOP_HP_PARAMETERS);
	if (status != B_OK)
		return status;
	status = rt5650_private_write(codec,
		RT5650_PRIVATE_MAMP_INT_REG2, RT5650_PRIVATE_MAMP_INT_VALUE);
	if (status != B_OK)
		return status;
	status = rt5650_write(codec, RT5650_DEPOP_M2,
		RT5650_DEPOP_STANDBY);
	if (status != B_OK)
		return status;
	status = rt5650_update_checked(codec, RT5650_PWR_ANLG1,
		RT5650_HEADPHONE_AMP_POWER_MASK,
		RT5650_HEADPHONE_AMP_POWER_MASK);
	if (status != B_OK)
		return status;

	/*
	    Linux waits 90 ms in hp_amp_power(), then its RT5650 DAPM post
	    callback waits another 100 ms before completing the power transition.
	*/
	snooze(90000);
	snooze(100000);
	return B_OK;
}


static status_t
rt5650_stop_headphone_amp(terra_rt5650_codec* codec)
{
	rt5650_failure failure = {};
	status_t status;

	if (!codec->headphoneAmpSequenceStarted) {
		uint16 power;
		status = rt5650_read(codec, RT5650_PWR_ANLG1, &power);
		if (status != B_OK)
			return status;
		if ((power & RT5650_HEADPHONE_AMP_POWER_MASK) == 0)
			return B_OK;
		/* An earlier driver or boot loader can own the inherited power state. */
		codec->headphoneAmpSequenceStarted = true;
	}

#define RT5650_HP_STOP_STEP(expression) \
	do { \
		status = (expression); \
		rt5650_keep_first_failure(codec, status, &failure); \
	} while (0)

	/*
	    Linux uses this same RT5650-specific sequence for PRE_PMD. Continue
	    through every write after an I2C error so a half-started charge pump is
	    not left active merely because an earlier rollback operation failed.
	*/
	RT5650_HP_STOP_STEP(rt5650_private_write(codec,
		RT5650_PRIVATE_HP_CALIBRATION,
		RT5650_PRIVATE_HP_CALIBRATION_VALUE));
	RT5650_HP_STOP_STEP(rt5650_write(codec, RT5650_DEPOP_M3,
		RT5650_DEPOP_HP_PARAMETERS));
	RT5650_HP_STOP_STEP(rt5650_private_write(codec,
		RT5650_PRIVATE_MAMP_INT_REG2, RT5650_PRIVATE_MAMP_INT_VALUE));
	RT5650_HP_STOP_STEP(rt5650_write(codec, RT5650_DEPOP_M2,
		RT5650_DEPOP_STANDBY));
	snooze(100000);
	RT5650_HP_STOP_STEP(rt5650_write(codec, RT5650_DEPOP_M1,
		RT5650_DEPOP_HP_STOP));
	RT5650_HP_STOP_STEP(rt5650_update_checked(codec, RT5650_PWR_ANLG1,
		RT5650_HEADPHONE_AMP_POWER_MASK, 0));

#undef RT5650_HP_STOP_STEP

	/* A failed depop stop must be retried by the next explicit shutdown. */
	codec->headphoneAmpSequenceStarted = failure.status != B_OK;
	return rt5650_restore_failure(codec, failure);
}


static status_t
rt5650_enter_standby(terra_rt5650_codec* codec)
{
	status_t status;

	/*
	    R52 establishes STANDBY for its forced JD/LDO supplies during card
	    setup, before userspace programs Speaker Playback Volume. Complete
	    that bias/depop transition before mixer controls or hw_params here.
	    Delaying all bias until PCM power-up changes the state in which the
	    RC-clocked analog volume write occurs, even if final readback matches.
	*/
	status = rt5650_update_checked(codec, RT5650_PWR_ANLG1,
		RT5650_BIAS_REFERENCE_MASK, RT5650_BIAS_REFERENCE_MASK);
	if (status != B_OK)
		return status;
	snooze(10000);

	status = rt5650_update_checked(codec, RT5650_PWR_ANLG1,
		RT5650_BIAS_FAST_REFERENCE_MASK, RT5650_BIAS_FAST_REFERENCE_MASK);
	if (status != B_OK)
		return status;

	/*
	    Linux reaches the active DAPM state through OFF, STANDBY, and
	    PREPARE. The RT5650 STANDBY transition programs the depop circuit
	    and gives it 40 ms to settle. PREPARE then repeats the reference
	    settling interval before opening the digital clock gate.
	*/
	status = rt5650_write_checked(codec, RT5650_DEPOP_M2,
		RT5650_DEPOP_STANDBY);
	if (status != B_OK)
		return status;
	snooze(40000);

	/* The forced JD/LDO supplies complete R52's idle state before controls. */
	status = rt5650_update_checked(codec, RT5650_PWR_ANLG2,
		RT5650_HEADPHONE_JD_POWER, RT5650_HEADPHONE_JD_POWER);
	if (status != B_OK)
		return status;
	return rt5650_update_checked(codec, RT5650_PWR_MIXER,
		RT5650_JACK_LDO_POWER, RT5650_JACK_LDO_POWER);
}


static status_t
rt5650_power_playback_supplies(terra_rt5650_codec* codec)
{
	status_t status;

	/* PREPARE follows settled STANDBY and transport clock enable. */
	status = rt5650_update_checked(codec, RT5650_PWR_ANLG1,
		RT5650_BIAS_REFERENCE_MASK, RT5650_BIAS_REFERENCE_MASK);
	if (status != B_OK)
		return status;
	snooze(10000);

	status = rt5650_update_checked(codec, RT5650_PWR_ANLG1,
		RT5650_BIAS_FAST_REFERENCE_MASK, RT5650_BIAS_FAST_REFERENCE_MASK);
	if (status != B_OK)
		return status;
	status = rt5650_update_checked(codec, RT5650_GEN_CTRL1,
		RT5650_DIGITAL_GATE, RT5650_DIGITAL_GATE);
	if (status != B_OK)
		return status;
	status = rt5650_update_checked(codec, RT5650_PWR_ANLG2,
		RT5650_PLL_POWER, RT5650_PLL_POWER);
	if (status != B_OK)
		return status;
	status = rt5650_update_checked(codec, RT5650_PWR_DIG1,
		RT5650_I2S1_POWER, RT5650_I2S1_POWER);
	if (status != B_OK)
		return status;

	/*
	    RT5650 resets with the left and right class-D bits set, but its global
	    class-D enable is clear. Explicitly remove all three before selecting
	    an output. This establishes our muted startup state; R52's NOPM SPK
	    widget alone does not establish an identical initial hardware write.
	*/
	status = rt5650_update_checked(codec, RT5650_PWR_DIG1,
		RT5650_CLASS_D_POWER, 0);
	if (status != B_OK)
		return status;
	status = rt5650_update_checked(codec, RT5650_PWR_DIG2,
		RT5650_STEREO_DAC_FILTER_POWER, RT5650_STEREO_DAC_FILTER_POWER);
	if (status != B_OK)
		return status;
	status = rt5650_update_checked(codec, RT5650_ASRC1,
		RT5650_PLAYBACK_ASRC_POWER, RT5650_PLAYBACK_ASRC_POWER);
	if (status != B_OK)
		return status;
	status = rt5650_update_checked(codec, RT5650_PWR_VOL,
		RT5650_MIC_DETECT_POWER, RT5650_MIC_DETECT_POWER);
	if (status != B_OK)
		return status;

	return B_OK;
}


static status_t
rt5650_prepare_headphone_output(terra_rt5650_codec* codec)
{
	status_t status;

	/*
	    These are the output-specific DAPM dependencies of HPOL and HPOR.
	    LDO2, JD1, and the microphone detector are managed by the common
	    jack-detection path and remain available while the speaker is active.
	*/
	status = rt5650_update_checked(codec, RT5650_PWR_MIXER,
		RT5650_HEADPHONE_MIXER_BLOCK_POWER,
		RT5650_HEADPHONE_MIXER_BLOCK_POWER);
	if (status != B_OK)
		return status;
	status = rt5650_update_checked(codec, RT5650_PWR_VOL,
		RT5650_HEADPHONE_VOLUME_BLOCK_POWER,
		RT5650_HEADPHONE_VOLUME_BLOCK_POWER);
	if (status != B_OK)
		return status;
	status = rt5650_prepare_combo_jack(codec);
	if (status != B_OK)
		return status;

	return B_OK;
}


static status_t
rt5650_start_headphone_output(terra_rt5650_codec* codec)
{
	status_t status;

	/* HPOVOL uses AUTODISABLE too: retain its physical mutes during depop. */
	status = rt5650_update_checked(codec, RT5650_HP_VOL,
		RT5650_HEADPHONE_CHANNEL_SWITCH_MASK, 0);
	if (status != B_OK)
		return status;

	status = rt5650_start_headphone_amp(codec);
	if (status != B_OK)
		return status;
	return rt5650_update_checked(codec, RT5650_HP_VOL,
		RT5650_HEADPHONE_DAPM_SWITCH_MASK, 0);
}


static status_t
rt5650_disable_headphone_output(terra_rt5650_codec* codec)
{
	rt5650_failure failure = {};
	status_t status;

#define RT5650_HP_DISABLE_STEP(expression) \
	do { \
		status = (expression); \
		rt5650_keep_first_failure(codec, status, &failure); \
	} while (0)

	RT5650_HP_DISABLE_STEP(rt5650_update_checked(codec, RT5650_HP_VOL,
		RT5650_HEADPHONE_SWITCH_MASK, RT5650_HEADPHONE_SWITCH_MASK));
	RT5650_HP_DISABLE_STEP(rt5650_stop_headphone_amp(codec));
	RT5650_HP_DISABLE_STEP(rt5650_update_checked(codec, RT5650_PWR_VOL,
		RT5650_HEADPHONE_VOLUME_BLOCK_POWER, 0));
	RT5650_HP_DISABLE_STEP(rt5650_update_checked(codec, RT5650_PWR_MIXER,
		RT5650_HEADPHONE_MIXER_BLOCK_POWER, 0));

#undef RT5650_HP_DISABLE_STEP

	return rt5650_restore_failure(codec, failure);
}


static status_t
rt5650_enable_speaker_output(terra_rt5650_codec* codec)
{
	status_t status;

	if (kTerraRt5650SpeakerQuarantined)
		return B_NOT_ALLOWED;
	codec->speakerOffVerified = false;

	/*
	    ALSA's chtrt5650 profile enables DAC1 and DAC2 in each SPK mixer.
	    RT5650 A DAC2 selects Stereo DAC Mixer at zero, not the separate
	    IF2/mono digital input. Its normal PCM route therefore shares the
	    already powered stereo filter, I2S1 ASRC and PLL with DAC1. No mono
	    filter or second serial port is required for this source selection.

	    Configure while physically muted, then power these class-7 DACs before
	    the class-8 mixer/volume widgets and class-9 amplifier. Headphones
	    remain DAC1-only. EQ and volume registers are deliberately unchanged
	    for this routing experiment; use reduced PCM amplitude when testing
	    because the two analog contributions can add together.
	*/
	status = rt5650_update_checked(codec, RT5650_SPK_VOL,
		RT5650_SPEAKER_SWITCH_MASK, RT5650_SPEAKER_SWITCH_MASK);
	if (status != B_OK)
		return status;
	status = rt5650_update_checked(codec, RT5650_A_DAC_SOURCE,
		RT5650_A_DAC2_SOURCE_MASK, 0);
	if (status != B_OK)
		return status;
	status = rt5650_update_checked(codec, RT5650_SPK_L_MIXER,
		RT5650_SPEAKER_DAC1_MASK | RT5650_SPEAKER_DAC2_MASK, 0);
	if (status != B_OK)
		return status;
	status = rt5650_update_checked(codec, RT5650_SPK_R_MIXER,
		RT5650_SPEAKER_DAC1_MASK | RT5650_SPEAKER_DAC2_MASK, 0);
	if (status != B_OK)
		return status;
	status = rt5650_update_checked(codec, RT5650_PWR_DIG1,
		RT5650_DAC_L2_POWER | RT5650_DAC_R2_POWER,
		RT5650_DAC_L2_POWER | RT5650_DAC_R2_POWER);
	if (status != B_OK)
		return status;

	/*
	    rt5645_spk_event() enables no external GPIO on Terra. The codec's
	    SPOL and SPOR pins are driven by its internal class-D blocks, so the
	    event consists of the two DAPM supplies, class-D power, and detector
	    clock. EQ is left disabled because this board supplies no Linux HWEQ
	    parameter block.

	    Register 0x01 has two separate mute layers. Terra's UCM enables the
	    ordinary Speaker Channel Switch in bits 14 and 6 first. The SPKVOL
	    switches in bits 15 and 7 use SOC_DAPM_SINGLE_AUTODISABLE, however:
	    requesting a path does not immediately unmute the physical register.
	    R52 soc-dapm.c powers mixers/volume in sequence class 8 and runs the
	    SPK amp PGA event in class 9. Only class 12 applies the cached
	    AUTODISABLE control value. Keep those mutes until both class-D power
	    and the detector clock have been enabled. UCM command order alone is
	    not the hardware write order.

	    A later failure is still safe because both prepare_playback() and
	    update_output() call the bounded output shutdown, whose first speaker
	    step restores both layers of channel mutes.
	*/
	status = rt5650_update_checked(codec, RT5650_SPK_VOL,
		RT5650_SPEAKER_CHANNEL_SWITCH_MASK, 0);
	if (status != B_OK)
		return status;
	status = rt5650_write_checked(codec, RT5650_EQ_CTRL2, 0);
	if (status != B_OK)
		return status;
	status = rt5650_update_checked(codec, RT5650_PWR_MIXER,
		RT5650_SPEAKER_MIXER_POWER, RT5650_SPEAKER_MIXER_POWER);
	if (status != B_OK)
		return status;
	status = rt5650_update_checked(codec, RT5650_PWR_VOL,
		RT5650_SPEAKER_VOLUME_POWER, RT5650_SPEAKER_VOLUME_POWER);
	if (status != B_OK)
		return status;
	status = rt5650_update_checked(codec, RT5650_PWR_DIG1,
		RT5650_CLASS_D_POWER, RT5650_CLASS_D_POWER);
	if (status != B_OK)
		return status;
	status = rt5650_update_checked(codec, RT5650_GEN_CTRL3,
		RT5650_CLASS_D_DETECTOR_CLOCK_MASK,
		RT5650_CLASS_D_DETECTOR_CLOCK_MODE1);
	if (status != B_OK)
		return status;
	status = rt5650_update_checked(codec, RT5650_SPK_VOL,
		RT5650_SPEAKER_DAPM_SWITCH_MASK, 0);
	if (status != B_OK)
		return status;

	codec->speakerAmpEnabled = true;
	return B_OK;
}


static status_t
rt5650_disable_speaker_output(terra_rt5650_codec* codec)
{
	rt5650_failure failure = {};
	status_t status;
	codec->speakerOffVerified = false;

#define RT5650_SPEAKER_DISABLE_STEP(expression) \
	do { \
		status = (expression); \
		rt5650_keep_first_failure(codec, status, &failure); \
	} while (0)

	RT5650_SPEAKER_DISABLE_STEP(rt5650_update_checked(codec,
		RT5650_SPK_VOL, RT5650_SPEAKER_SWITCH_MASK,
		RT5650_SPEAKER_SWITCH_MASK));
	/*
	    Keep the existing clock-loss/DC detector running until class-D power
	    removal is acknowledged. Unlike Linux regmap's normal PM path, I2C
	    may fail here. Do not clear the detector, route, or clocks on that
	    failure path. Muting failure still permits a bounded power-off attempt.
	*/
	RT5650_SPEAKER_DISABLE_STEP(rt5650_update_checked(codec,
		RT5650_PWR_DIG1, RT5650_CLASS_D_POWER, 0));
	if (status == B_OK)
		codec->speakerAmpEnabled = false;
	if (failure.status != B_OK)
		return rt5650_restore_failure(codec, failure);
	codec->speakerOffVerified = true;
	RT5650_SPEAKER_DISABLE_STEP(rt5650_update_checked(codec,
		RT5650_GEN_CTRL3, RT5650_CLASS_D_DETECTOR_CLOCK_MASK, 0));
	RT5650_SPEAKER_DISABLE_STEP(
		rt5650_write_checked(codec, RT5650_EQ_CTRL2, 0));
	RT5650_SPEAKER_DISABLE_STEP(rt5650_update_checked(codec,
		RT5650_PWR_VOL, RT5650_SPEAKER_VOLUME_POWER, 0));
	RT5650_SPEAKER_DISABLE_STEP(rt5650_update_checked(codec,
		RT5650_PWR_MIXER, RT5650_SPEAKER_MIXER_POWER, 0));
	/* Disconnect the added path before removing its DAC power. DAC1 is shared. */
	RT5650_SPEAKER_DISABLE_STEP(rt5650_update_checked(codec,
		RT5650_SPK_L_MIXER, RT5650_SPEAKER_DAC2_MASK, RT5650_SPEAKER_DAC2_MASK));
	RT5650_SPEAKER_DISABLE_STEP(rt5650_update_checked(codec,
		RT5650_SPK_R_MIXER, RT5650_SPEAKER_DAC2_MASK, RT5650_SPEAKER_DAC2_MASK));
	RT5650_SPEAKER_DISABLE_STEP(rt5650_update_checked(codec,
		RT5650_PWR_DIG1, RT5650_DAC_L2_POWER | RT5650_DAC_R2_POWER, 0));

#undef RT5650_SPEAKER_DISABLE_STEP

	return rt5650_restore_failure(codec, failure);
}


static status_t
rt5650_disable_outputs(terra_rt5650_codec* codec)
{
	rt5650_failure failure = {};
	status_t status;

	status = rt5650_disable_speaker_output(codec);
	if (status != B_OK)
		return status;
	status = rt5650_disable_headphone_output(codec);
	rt5650_keep_first_failure(codec, status, &failure);
	codec->outputRoute = TERRA_RT5650_OUTPUT_NONE;
	return rt5650_restore_failure(codec, failure);
}


static status_t
rt5650_select_headphone_output(terra_rt5650_codec* codec)
{
	status_t status;

	/*
	    Quiesce speakers before the 700 ms combo-jack classification interval.
	    R93 must not retain an inherited speaker route while classifying a jack.
	    Classification still precedes the headphone amplifier's depop sequence.
	*/
	status = rt5650_disable_speaker_output(codec);
	if (status != B_OK)
		return status;
	status = rt5650_prepare_headphone_output(codec);
	if (status != B_OK)
		return status;
	status = rt5650_start_headphone_output(codec);
	if (status != B_OK)
		return status;

	codec->outputRoute = TERRA_RT5650_OUTPUT_HEADPHONE;
	return B_OK;
}


static status_t
rt5650_select_speaker_output(terra_rt5650_codec* codec)
{
	status_t status;

	/* An unplug edge becomes a silent route; it must never start the speaker. */
	if (kTerraRt5650SpeakerQuarantined)
		return rt5650_disable_outputs(codec);

	status = rt5650_release_combo_jack(codec);
	if (status != B_OK)
		return status;
	status = rt5650_disable_headphone_output(codec);
	if (status != B_OK)
		return status;
	status = rt5650_enable_speaker_output(codec);
	if (status != B_OK)
		return status;

	codec->outputRoute = TERRA_RT5650_OUTPUT_SPEAKER;
	return B_OK;
}


static status_t
rt5650_power_down(terra_rt5650_codec* codec)
{
	rt5650_failure failure = {};
	status_t status;

	codec->shutdownPending = true;
	/*
	    Class-D shutdown is a prerequisite to changing shared clocks or bias.
	    After that barrier, retain the first error from bounded cleanup. A
	    failed readback is uncertainty, not permission to reset the transport.
	*/
#define RT5650_SHUTDOWN_STEP(expression) \
	do { \
		status = (expression); \
		rt5650_keep_first_failure(codec, status, &failure); \
	} while (0)

	/*
	    First mute and stop class D without changing its shared signal/clock
	    dependencies. Then mute headphones and DAC1 before headphone depop.
	    This containment sequence intentionally differs from R52's combined
	    DAPM shutdown. No shared supply is removed on an amplifier-off failure.
	*/
	RT5650_SHUTDOWN_STEP(rt5650_disable_speaker_output(codec));
	if (failure.status != B_OK)
		goto finished;
	RT5650_SHUTDOWN_STEP(rt5650_update_checked(codec, RT5650_HP_VOL,
		RT5650_HEADPHONE_SWITCH_MASK, RT5650_HEADPHONE_SWITCH_MASK));
	RT5650_SHUTDOWN_STEP(rt5650_update_checked(codec, RT5650_AD_DA_MIXER,
		RT5650_DAC1_MIX_MASK, RT5650_DAC1_MIX_MASK));
	RT5650_SHUTDOWN_STEP(rt5650_disable_headphone_output(codec));
	if (failure.status != B_OK)
		goto finished;
	codec->outputRoute = TERRA_RT5650_OUTPUT_NONE;
	RT5650_SHUTDOWN_STEP(rt5650_release_combo_jack(codec));
	/* A write can reach MICBIAS even if its following readback fails. */
	RT5650_SHUTDOWN_STEP(rt5650_update_checked(codec, RT5650_MICBIAS,
		RT5650_SPEAKER_VOLUME_CLOCK_POWER, 0));
	RT5650_SHUTDOWN_STEP(rt5650_update_checked(codec, RT5650_ASRC1,
		RT5650_PLAYBACK_ASRC_POWER | RT5650_MONO_DAC_ASRC_POWER, 0));
	RT5650_SHUTDOWN_STEP(rt5650_update_checked(codec, RT5650_PWR_VOL,
		RT5650_HEADPHONE_VOLUME_POWER | RT5650_SPEAKER_VOLUME_POWER, 0));
	RT5650_SHUTDOWN_STEP(rt5650_update_checked(codec, RT5650_PWR_MIXER,
		RT5650_HEADPHONE_MIXER_POWER | RT5650_SPEAKER_MIXER_POWER, 0));
	RT5650_SHUTDOWN_STEP(rt5650_update_checked(codec, RT5650_PWR_DIG1,
		RT5650_PLAYBACK_DIG1_POWER | RT5650_CLASS_D_POWER
			| RT5650_DAC_L2_POWER | RT5650_DAC_R2_POWER, 0));
	/* Include diagnostic DAC2/filter power if its restoration failed. */
	RT5650_SHUTDOWN_STEP(rt5650_update_checked(codec, RT5650_PWR_DIG2,
		RT5650_STEREO_DAC_FILTER_POWER | RT5650_MONO_DAC_FILTER_POWER, 0));
	RT5650_SHUTDOWN_STEP(rt5650_update_checked(codec, RT5650_PWR_ANLG2,
		RT5650_PLL_POWER | RT5650_HEADPHONE_JD_POWER, 0));
	RT5650_SHUTDOWN_STEP(rt5650_update_checked(codec, RT5650_GLB_CLK,
		RT5650_SYSCLK_SOURCE_MASK, RT5650_SYSCLK_RCCLK));
	RT5650_SHUTDOWN_STEP(rt5650_write_checked(codec, RT5650_DEPOP_M2,
		RT5650_DEPOP_OFF));
	RT5650_SHUTDOWN_STEP(rt5650_update_checked(codec, RT5650_GEN_CTRL1,
		RT5650_DIGITAL_GATE, 0));
	RT5650_SHUTDOWN_STEP(rt5650_update_checked(codec, RT5650_PWR_ANLG1,
		RT5650_BIAS_ALL_MASK, 0));

#undef RT5650_SHUTDOWN_STEP

finished:
	codec->playbackEnabled = false;
	codec->jackPresentKnown = false;
	codec->shutdownPending = failure.status != B_OK;
	codec->lastShutdownStatus = failure.status;
	codec->lastShutdownRegister = failure.reg;
	codec->lastShutdownValue = failure.value;
	if (codec->shutdownPending)
		codec->initialized = false;
	return rt5650_restore_failure(codec, failure);
}


status_t
terra_rt5650_prepare_playback(terra_rt5650_codec* codec,
	const terra_rt5650_playback_hooks* hooks)
{
	bool jackPresent;
	status_t status;

	if (codec == NULL || codec->bus == NULL)
		return B_BAD_VALUE;
	if (hooks != NULL
			&& (hooks->enableClocks == NULL || hooks->configureRoute == NULL)) {
		return B_BAD_VALUE;
	}
	/* Do not power up over an incomplete analog shutdown. */
	if (codec->shutdownPending)
		return codec->lastShutdownStatus;
	if (codec->playbackEnabled)
		return codec->lastOutputSwitchStatus;

	codec->lastPlaybackFailureStage = TERRA_RT5650_STAGE_NONE;
	codec->lastPlaybackFailureRegister = 0;
	codec->lastPlaybackFailureValue = 0;
	codec->lastPlaybackFailureStatus = B_OK;

	terra_rt5650_playback_stage stage = TERRA_RT5650_STAGE_CONFIRM;
	status = terra_rt5650_confirm(codec);
	if (status != B_OK) {
		rt5650_record_playback_failure(codec, stage, status);
		return status;
	}

	if (!codec->initialized) {
		stage = TERRA_RT5650_STAGE_PROBE_PATCH;
		status = rt5650_apply_probe_patch(codec);
		if (status != B_OK) {
			rt5650_record_playback_failure(codec, stage, status);
			return status;
		}
	}

	/* Refuse absent-jack playback before enabling any transport or DAC power. */
	status = rt5650_detect_jack(codec, &jackPresent);
	if (status != B_OK)
		goto failed;
	if (kTerraRt5650SpeakerQuarantined && !jackPresent) {
		status = B_NOT_ALLOWED;
		goto failed;
	}

	stage = TERRA_RT5650_STAGE_STANDBY;
	status = rt5650_enter_standby(codec);
	if (status != B_OK)
		goto failed;
	stage = TERRA_RT5650_STAGE_OUTPUT_MIXERS;
	status = rt5650_configure_output_mixers(codec);
	if (status != B_OK)
		goto failed;
	stage = TERRA_RT5650_STAGE_DAI_CLOCK;
	status = rt5650_configure_dai_and_clock(codec);
	if (status != B_OK)
		goto failed;
	if (hooks != NULL) {
		stage = TERRA_RT5650_STAGE_TRANSPORT_CLOCK;
		status = hooks->enableClocks(hooks->cookie);
		if (status != B_OK)
			goto failed;
	}
	stage = TERRA_RT5650_STAGE_OUTPUT_POWER;
	status = rt5650_power_playback_supplies(codec);
	if (status != B_OK)
		goto failed;
	if (hooks != NULL) {
		stage = TERRA_RT5650_STAGE_TRANSPORT_ROUTE;
		status = hooks->configureRoute(hooks->cookie);
		if (status != B_OK)
			goto failed;
	}
	stage = TERRA_RT5650_STAGE_OUTPUT_POWER;
	/* R52 supply class 2 and AIF class 4 precede DAC class 7. */
	status = rt5650_update_checked(codec, RT5650_PWR_DIG1,
		RT5650_STEREO_DAC_POWER, RT5650_STEREO_DAC_POWER);
	if (status != B_OK)
		goto failed;
	status = rt5650_detect_jack(codec, &jackPresent);
	if (status != B_OK)
		goto failed;

	codec->jackPresent = jackPresent;
	codec->jackPresentKnown = true;
	status = jackPresent
		? rt5650_select_headphone_output(codec)
		: rt5650_select_speaker_output(codec);
	if (status != B_OK)
		goto failed;

	/*
	    DAPM class 12 applies the DAC1 input controls after amplifier class 9
	    and the lower-address physical mute controls. Explicitly muting them
	    during setup also makes cold start follow the established restart
	    sequence; Linux's reset value can otherwise leave DAC1 open at boot.
	*/
	status = rt5650_update_checked(codec, RT5650_AD_DA_MIXER,
		RT5650_DAC1_MIX_MASK, 0);
	if (status != B_OK)
		goto failed;

	codec->playbackEnabled = true;
	codec->lastOutputSwitchStatus = B_OK;
	codec->lastStatus = B_OK;
	return B_OK;

failed:
	rt5650_record_playback_failure(codec, stage, status);
	rt5650_power_down(codec);
	codec->lastStatus = status;
	return status;
}


status_t
terra_rt5650_update_output(terra_rt5650_codec* codec, bool* changed)
{
	bool jackPresent;
	status_t status;

	if (changed != NULL)
		*changed = false;
	if (codec == NULL || codec->bus == NULL)
		return B_BAD_VALUE;
	if (!codec->initialized || !codec->playbackEnabled)
		return B_NOT_ALLOWED;

	status = rt5650_detect_jack(codec, &jackPresent);
	if (status != B_OK)
		return status;

	/*
	    A_JD_CTRL1 alone cannot prove a codec reset. The R82 self-test was
	    followed by a mode mismatch despite the restored playback registers.
	    Require independent DAI, PLL, and power reset defaults before issuing
	    a destructive software reset. An isolated mode fault stays visible
	    and leaves the current route intact; its status bit is not a jack edge.
	*/
	if ((codec->lastJackDetectValue & RT5650_JACK_MODE_MASK)
			!= RT5650_JACK_MODE_TERRA) {
		codec->jackModeMismatchCount++;
		codec->resetCheckI2s1 = 0;
		codec->resetCheckPll1 = 0;
		codec->resetCheckDigitalPower1 = 0;
		status = rt5650_read(codec, RT5650_I2S1_SDP, &codec->resetCheckI2s1);
		codec->resetCheckStatus = status;
		if (status != B_OK)
			return status;
		status = rt5650_read(codec, RT5650_PLL_CTRL1, &codec->resetCheckPll1);
		codec->resetCheckStatus = status;
		if (status != B_OK)
			return status;
		status = rt5650_read(codec, RT5650_PWR_DIG1,
			&codec->resetCheckDigitalPower1);
		codec->resetCheckStatus = status;
		if (status != B_OK)
			return status;
		/* Reset defaults from Linux's rt5650_reg table. */
		if (codec->resetCheckI2s1 != 0x8000 || codec->resetCheckPll1 != 0
				|| codec->resetCheckDigitalPower1 != 0x0300) {
			codec->lastStatus = B_BAD_DATA;
			return B_BAD_DATA;
		}
		status = rt5650_recover_after_reset(codec);
		if (status != B_OK)
			return status;
		if (changed != NULL)
			*changed = true;
		return B_OK;
	}

	if (codec->jackPresentKnown && jackPresent == codec->jackPresent)
		return codec->lastOutputSwitchStatus;

	/*
	    Accept the observed edge before changing hardware. If an I2C failure
	    interrupts the transition, the 250 ms worker will not hammer the same
	    sequence repeatedly. A later physical jack edge permits a fresh try.
	*/
	codec->jackPresent = jackPresent;
	codec->jackPresentKnown = true;
	status = jackPresent
		? rt5650_select_headphone_output(codec)
		: rt5650_select_speaker_output(codec);
	codec->lastOutputSwitchStatus = status;
	if (status != B_OK) {
		rt5650_record_playback_failure(codec, TERRA_RT5650_STAGE_OUTPUT_POWER,
			status);
		if (rt5650_disable_outputs(codec) != B_OK)
			rt5650_power_down(codec);
		codec->lastStatus = status;
		return status;
	}

	codec->outputSwitchCount++;
	codec->lastStatus = B_OK;
	if (changed != NULL)
		*changed = true;
	return B_OK;
}


/* ------------------------------------------------------------------------- */
/* Serialized codec-local speaker self-test                                 */
/* ------------------------------------------------------------------------- */

struct rt5650_speaker_self_test_snapshot {
	uint16 speakerVolume;
	uint16 dacControl;
	uint16 stereoDacMixer;
	uint16 monoDacMixer;
	uint16 analogDacSource;
	uint16 speakerMixerLeft;
	uint16 speakerMixerRight;
	uint16 speakerOutputMixer;
	uint16 digitalPower1;
	uint16 digitalPower2;
	uint16 asrcPower;
	uint16 hapticControl1;
	uint16 hapticControl2;
	uint16 micBias;
	uint16 generalControl3;
};


static status_t
rt5650_run_speaker_self_test(terra_rt5650_codec* codec,
	bool bypassSpeakerMixer)
{
	rt5650_speaker_self_test_snapshot saved;
	uint8 operationFailureRegister = 0;
	uint16 activeHapticControl1 = 0;
	uint16 hapticControl1Readback = 0;
	uint16 hapticControl2Readback = 0;
	uint16 operationFailureValue = 0;
	status_t operationStatus = B_OK;
	status_t restoreStatus = B_OK;
	status_t status;

	if (codec == NULL || codec->bus == NULL)
		return B_BAD_VALUE;
	if (kTerraRt5650SpeakerQuarantined) {
		codec->lastSpeakerSelfTestStatus = B_NOT_ALLOWED;
		codec->lastStatus = B_NOT_ALLOWED;
		return B_NOT_ALLOWED;
	}
	if (codec->speakerSelfTestActive) {
		codec->lastSpeakerSelfTestStatus = B_BUSY;
		return B_BUSY;
	}
	codec->lastSpeakerSelfTestRestoreStatus = B_NO_INIT;
	codec->lastSpeakerSelfTestRestoreRegister = 0;
	codec->lastSpeakerSelfTestRestoreValue = 0;

	memset(&saved, 0, sizeof(saved));

#define RT5650_SELF_TEST_READ(reg, field) \
	do { \
		status = rt5650_read(codec, (reg), &saved.field); \
		if (status != B_OK) { \
			codec->lastSpeakerSelfTestStatus = status; \
			codec->lastSpeakerSelfTestFailureRegister \
				= codec->lastRegister; \
			codec->lastSpeakerSelfTestFailureValue = codec->lastValue; \
			return status; \
		} \
	} while (0)

	RT5650_SELF_TEST_READ(RT5650_SPK_VOL, speakerVolume);
	RT5650_SELF_TEST_READ(RT5650_DAC_CTRL, dacControl);
	RT5650_SELF_TEST_READ(RT5650_STO_DAC_MIXER, stereoDacMixer);
	RT5650_SELF_TEST_READ(RT5650_MONO_DAC_MIXER, monoDacMixer);
	RT5650_SELF_TEST_READ(RT5650_A_DAC_SOURCE, analogDacSource);
	RT5650_SELF_TEST_READ(RT5650_SPK_L_MIXER, speakerMixerLeft);
	RT5650_SELF_TEST_READ(RT5650_SPK_R_MIXER, speakerMixerRight);
	RT5650_SELF_TEST_READ(RT5650_SPO_MIXER, speakerOutputMixer);
	RT5650_SELF_TEST_READ(RT5650_PWR_DIG1, digitalPower1);
	RT5650_SELF_TEST_READ(RT5650_PWR_DIG2, digitalPower2);
	RT5650_SELF_TEST_READ(RT5650_ASRC1, asrcPower);
	RT5650_SELF_TEST_READ(RT5650_HAPTIC_CTRL1, hapticControl1);
	RT5650_SELF_TEST_READ(RT5650_HAPTIC_CTRL2, hapticControl2);
	RT5650_SELF_TEST_READ(RT5650_MICBIAS, micBias);
	RT5650_SELF_TEST_READ(RT5650_GEN_CTRL3, generalControl3);

#undef RT5650_SELF_TEST_READ

	/*
	    The caller holds terra_sound's codec semaphore. Refuse to alter a
	    headphone route, a partly powered speaker route, or a volume update
	    whose Linux-required RC-clock interval is already in progress. This
	    extends the configured R52 speaker route without reinitializing the
	    codec. These register checks do not establish audible playback.
	*/
	if (!codec->confirmed || !codec->initialized || !codec->playbackEnabled
			|| !codec->speakerAmpEnabled
			|| codec->outputRoute != TERRA_RT5650_OUTPUT_SPEAKER
			|| (saved.speakerVolume & RT5650_SPEAKER_SWITCH_MASK) != 0
			|| (saved.speakerMixerLeft & RT5650_SPEAKER_DAC1_MASK) != 0
			|| (saved.speakerMixerLeft & RT5650_SPEAKER_DAC2_MASK) != 0
			|| (saved.speakerMixerRight
				& (RT5650_SPEAKER_DAC1_MASK | RT5650_SPEAKER_DAC2_MASK)) != 0
			|| (saved.analogDacSource & RT5650_A_DAC2_SOURCE_MASK) != 0
			|| (saved.digitalPower1 & (RT5650_DAC_L2_POWER | RT5650_DAC_R2_POWER))
				!= (RT5650_DAC_L2_POWER | RT5650_DAC_R2_POWER)
			|| (saved.speakerOutputMixer
				& RT5650_SPEAKER_OUTPUT_VOLUME_MASK) != 0
			|| (saved.speakerOutputMixer
				& RT5650_SPEAKER_DIRECT_ROUTE_MASK)
				!= RT5650_SPEAKER_NORMAL_VOLUME_ROUTE
			|| (saved.digitalPower1 & RT5650_CLASS_D_POWER)
				!= RT5650_CLASS_D_POWER
			|| (saved.generalControl3
				& RT5650_CLASS_D_DETECTOR_CLOCK_MASK)
				!= RT5650_CLASS_D_DETECTOR_CLOCK_MODE1
			|| (saved.micBias & RT5650_SPEAKER_VOLUME_CLOCK_POWER) != 0
			|| (saved.hapticControl1 & RT5650_HAPTIC_TRIGGER) != 0
			|| (saved.hapticControl2 & RT5650_HAPTIC_BUSY) != 0
			|| (bypassSpeakerMixer
				&& ((saved.stereoDacMixer
						& RT5650_STEREO_DAC_R2_TO_RIGHT_MUTE) == 0
					|| (saved.analogDacSource
						& RT5650_A_DAC1_R_SOURCE_MASK) != 0))) {
		codec->lastSpeakerSelfTestStatus = B_NOT_ALLOWED;
		codec->lastSpeakerSelfTestFailureRegister = 0;
		codec->lastSpeakerSelfTestFailureValue = 0;
		return B_NOT_ALLOWED;
	}

	codec->speakerSelfTestActive = true;
	codec->speakerSelfTestCount++;
	codec->lastSpeakerSelfTestBypassedMixer = bypassSpeakerMixer;
	codec->lastSpeakerSelfTestStatus = B_BUSY;
	codec->lastSpeakerSelfTestFailureRegister = 0;
	codec->lastSpeakerSelfTestFailureValue = 0;
	codec->lastSpeakerSelfTestHaptic1 = 0;
	codec->lastSpeakerSelfTestHaptic2 = 0;

#define RT5650_SELF_TEST_STEP(expression) \
	do { \
		operationStatus = (expression); \
		if (operationStatus != B_OK) \
			goto restore; \
	} while (0)

	/*
	    Linux exposes the RT5650 haptic generator as DAC R2 source value four.
	    The regular self-test routes it through the left mono DAC2 path,
	    SPK MIXL, SPKVOL L, and SPOL.

	    The mixer-bypass diagnostic instead feeds DAC R2 into Stereo DAC MIXR,
	    selects that mixer for DAC R1, and uses Linux's direct DAC R1 to SPOL
	    switch. This bypasses both SPK MIX and SPKVOL while retaining the same
	    local source, DAC1, class-D stage, and physical output pin. No SST, SSP,
	    DMA, or firmware state changes.

	    ASRC2 selects I2S1 ASRC for both mono filters as well as the stereo
	    filter. R52's is_using_asrc() therefore connects the mono filters to
	    ASRC1 bits 9/8. Their PWR_DIG2 bits alone are not the complete supply
	    dependency. Keep the right ASRC powered in both modes, and the left
	    ASRC too when the route crosses Mono DAC MIXL. Restore these temporary
	    supplies after disconnecting the diagnostic route and DAC/filter power.
	*/
	/* Isolate both added PCM legs before the old haptic test changes sources.
	   The normal test reconnects only left DAC2; bypass uses direct DAC1. */
	RT5650_SELF_TEST_STEP(rt5650_update_checked(codec, RT5650_SPK_L_MIXER,
		RT5650_SPEAKER_DAC2_MASK, RT5650_SPEAKER_DAC2_MASK));
	RT5650_SELF_TEST_STEP(rt5650_update_checked(codec, RT5650_SPK_R_MIXER,
		RT5650_SPEAKER_DAC2_MASK, RT5650_SPEAKER_DAC2_MASK));
	RT5650_SELF_TEST_STEP(rt5650_update_checked(codec, RT5650_ASRC1,
		bypassSpeakerMixer ? RT5650_MONO_DAC_RIGHT_ASRC_POWER
			: RT5650_MONO_DAC_ASRC_POWER,
		bypassSpeakerMixer ? RT5650_MONO_DAC_RIGHT_ASRC_POWER
			: RT5650_MONO_DAC_ASRC_POWER));
	if (bypassSpeakerMixer) {
		RT5650_SELF_TEST_STEP(rt5650_update_checked(codec,
			RT5650_PWR_DIG2, RT5650_MONO_DAC_RIGHT_FILTER_POWER,
			RT5650_MONO_DAC_RIGHT_FILTER_POWER));
		RT5650_SELF_TEST_STEP(rt5650_update_checked(codec,
			RT5650_PWR_DIG1, RT5650_DAC_R2_POWER,
			RT5650_DAC_R2_POWER));
		RT5650_SELF_TEST_STEP(rt5650_update_checked(codec,
			RT5650_DAC_CTRL, RT5650_DAC_R2_SOURCE_MASK,
			RT5650_DAC_R2_SOURCE_HAPTIC));
		RT5650_SELF_TEST_STEP(rt5650_update_checked(codec,
			RT5650_STO_DAC_MIXER,
			RT5650_STEREO_DAC_R2_TO_RIGHT_MUTE, 0));
		RT5650_SELF_TEST_STEP(rt5650_update_checked(codec,
			RT5650_A_DAC_SOURCE, RT5650_A_DAC1_R_SOURCE_MASK,
			RT5650_A_DAC1_R_SOURCE_STEREO_MIXER));
		RT5650_SELF_TEST_STEP(rt5650_update_checked(codec,
			RT5650_SPO_MIXER, RT5650_SPEAKER_DIRECT_ROUTE_MASK,
			RT5650_SPEAKER_DIRECT_DAC_R1_LEFT_ROUTE));
	} else {
		RT5650_SELF_TEST_STEP(rt5650_set_speaker_volume(codec,
			RT5650_SPEAKER_SELF_TEST_VOLUME));
		RT5650_SELF_TEST_STEP(rt5650_update_checked(codec,
			RT5650_PWR_DIG2, RT5650_MONO_DAC_FILTER_POWER,
			RT5650_MONO_DAC_FILTER_POWER));
		RT5650_SELF_TEST_STEP(rt5650_update_checked(codec,
			RT5650_PWR_DIG1, RT5650_DAC_L2_POWER | RT5650_DAC_R2_POWER,
			RT5650_DAC_L2_POWER | RT5650_DAC_R2_POWER));
		RT5650_SELF_TEST_STEP(rt5650_update_checked(codec,
			RT5650_DAC_CTRL, RT5650_DAC_R2_SOURCE_MASK,
			RT5650_DAC_R2_SOURCE_HAPTIC));
		RT5650_SELF_TEST_STEP(rt5650_update_checked(codec,
			RT5650_MONO_DAC_MIXER, RT5650_MONO_DAC_R2_TO_LEFT_MUTE, 0));
		RT5650_SELF_TEST_STEP(rt5650_update_checked(codec,
			RT5650_A_DAC_SOURCE, RT5650_A_DAC2_SOURCE_MASK,
			RT5650_A_DAC2_SOURCE_MONO_LEFT));
		RT5650_SELF_TEST_STEP(rt5650_update_checked(codec,
			RT5650_SPK_L_MIXER,
			RT5650_SPEAKER_DAC1_MASK | RT5650_SPEAKER_DAC2_MASK,
			RT5650_SPEAKER_DAC1_MASK));
	}
	RT5650_SELF_TEST_STEP(rt5650_write_checked(codec,
		RT5650_HAPTIC_CTRL2, RT5650_HAPTIC_DURATION_2000_MS));

	activeHapticControl1 = static_cast<uint16>(
		(saved.hapticControl1
			& ~(RT5650_HAPTIC_ACTUATOR_TYPE_MASK | RT5650_HAPTIC_MODE_MASK
				| RT5650_HAPTIC_FREQUENCY_MASK))
		| RT5650_HAPTIC_MODE_ONE_SHOT | RT5650_HAPTIC_FREQUENCY_800_HZ);
	RT5650_SELF_TEST_STEP(rt5650_write_checked(codec,
		RT5650_HAPTIC_CTRL1, activeHapticControl1));

	/* HAPTIC_CTRL1[15] is a write-one trigger and is allowed to self-clear. */
	RT5650_SELF_TEST_STEP(rt5650_write(codec, RT5650_HAPTIC_CTRL1,
		static_cast<uint16>(activeHapticControl1 | RT5650_HAPTIC_TRIGGER)));
	RT5650_SELF_TEST_STEP(snooze(RT5650_HAPTIC_TRIGGER_SETTLE_US));
	RT5650_SELF_TEST_STEP(rt5650_read(codec, RT5650_HAPTIC_CTRL1,
		&hapticControl1Readback));
	if ((hapticControl1Readback & ~RT5650_HAPTIC_TRIGGER)
			!= activeHapticControl1) {
		operationStatus = B_BAD_DATA;
		goto restore;
	}
	RT5650_SELF_TEST_STEP(rt5650_read(codec, RT5650_HAPTIC_CTRL2,
		&hapticControl2Readback));
	if ((hapticControl2Readback
			& (RT5650_HAPTIC_BUSY | RT5650_HAPTIC_DURATION_MASK))
			!= (RT5650_HAPTIC_BUSY | RT5650_HAPTIC_DURATION_2000_MS)) {
		operationStatus = B_BAD_DATA;
		goto restore;
	}

	codec->lastSpeakerSelfTestHaptic1 = hapticControl1Readback;
	codec->lastSpeakerSelfTestHaptic2 = hapticControl2Readback;
	RT5650_SELF_TEST_STEP(snooze(RT5650_HAPTIC_DIAGNOSTIC_HOLD_US));

restore:
	if (operationStatus != B_OK) {
		operationFailureRegister = codec->lastRegister;
		operationFailureValue = codec->lastValue;
	}

#undef RT5650_SELF_TEST_STEP

#define RT5650_SELF_TEST_RESTORE(expression) \
	do { \
		status = (expression); \
		if (status != B_OK && restoreStatus == B_OK) { \
			restoreStatus = status; \
			codec->lastSpeakerSelfTestRestoreRegister = codec->lastRegister; \
			codec->lastSpeakerSelfTestRestoreValue = codec->lastValue; \
		} \
	} while (0)

	/* Stop the local generator before disconnecting its route and power. */
	RT5650_SELF_TEST_RESTORE(rt5650_write_checked(codec,
		RT5650_HAPTIC_CTRL1, saved.hapticControl1));
	RT5650_SELF_TEST_RESTORE(rt5650_write_checked(codec,
		RT5650_HAPTIC_CTRL2, saved.hapticControl2));
	RT5650_SELF_TEST_RESTORE(rt5650_write_checked(codec,
		RT5650_SPO_MIXER, saved.speakerOutputMixer));
	RT5650_SELF_TEST_RESTORE(rt5650_write_checked(codec,
		RT5650_A_DAC_SOURCE, saved.analogDacSource));
	RT5650_SELF_TEST_RESTORE(rt5650_write_checked(codec,
		RT5650_STO_DAC_MIXER, saved.stereoDacMixer));
	RT5650_SELF_TEST_RESTORE(rt5650_write_checked(codec,
		RT5650_MONO_DAC_MIXER, saved.monoDacMixer));
	RT5650_SELF_TEST_RESTORE(rt5650_write_checked(codec,
		RT5650_DAC_CTRL, saved.dacControl));
	RT5650_SELF_TEST_RESTORE(rt5650_write_checked(codec,
		RT5650_PWR_DIG1, saved.digitalPower1));
	RT5650_SELF_TEST_RESTORE(rt5650_write_checked(codec,
		RT5650_PWR_DIG2, saved.digitalPower2));
	/* Reconnect normal PCM only after its source and DAC power are restored. */
	RT5650_SELF_TEST_RESTORE(rt5650_write_checked(codec,
		RT5650_SPK_L_MIXER, saved.speakerMixerLeft));
	RT5650_SELF_TEST_RESTORE(rt5650_write_checked(codec,
		RT5650_SPK_R_MIXER, saved.speakerMixerRight));
	RT5650_SELF_TEST_RESTORE(rt5650_write_checked(codec,
		RT5650_ASRC1, saved.asrcPower));
	if (!bypassSpeakerMixer) {
		RT5650_SELF_TEST_RESTORE(rt5650_set_speaker_volume(codec,
			static_cast<uint16>(saved.speakerVolume
				& RT5650_SPEAKER_VOLUME_MASK)));
	}

#undef RT5650_SELF_TEST_RESTORE

	codec->speakerSelfTestActive = false;
	codec->lastSpeakerSelfTestRestoreStatus = restoreStatus;
	if (restoreStatus != B_OK) {
		/*
		    A failed route/source restore must not leave a live class-D path
		    fed by diagnostic data while software still reports normal playback.
		    Attempt every shutdown step, then require complete initialization
		    on the next explicit start. Keep both errors if setup also failed.
		*/
		rt5650_power_down(codec);
		codec->initialized = false;
		codec->lastOutputSwitchStatus = restoreStatus;
	}
	if (operationStatus != B_OK) {
		codec->lastStatus = operationStatus;
		codec->lastSpeakerSelfTestStatus = operationStatus;
		codec->lastSpeakerSelfTestFailureRegister
			= operationFailureRegister;
		codec->lastSpeakerSelfTestFailureValue = operationFailureValue;
		return operationStatus;
	}
	if (restoreStatus != B_OK) {
		codec->lastStatus = restoreStatus;
		codec->lastSpeakerSelfTestStatus = restoreStatus;
		codec->lastSpeakerSelfTestFailureRegister
			= codec->lastSpeakerSelfTestRestoreRegister;
		codec->lastSpeakerSelfTestFailureValue
			= codec->lastSpeakerSelfTestRestoreValue;
		return restoreStatus;
	}

	codec->lastSpeakerSelfTestStatus = B_OK;
	codec->lastStatus = B_OK;
	return B_OK;
}


status_t
terra_rt5650_run_speaker_self_test(terra_rt5650_codec* codec)
{
	return rt5650_run_speaker_self_test(codec, false);
}


status_t
terra_rt5650_run_speaker_mixer_bypass_test(terra_rt5650_codec* codec)
{
	return rt5650_run_speaker_self_test(codec, true);
}


status_t
terra_rt5650_stop_playback(terra_rt5650_codec* codec)
{
	if (codec == NULL || codec->bus == NULL)
		return B_BAD_VALUE;
	status_t status = terra_rt5650_confirm(codec);
	if (status != B_OK) {
		codec->speakerOffVerified = false;
		codec->shutdownPending = true;
		codec->lastShutdownStatus = status;
		codec->lastShutdownRegister = codec->lastRegister;
		codec->lastShutdownValue = codec->lastValue;
		return status;
	}

	return rt5650_power_down(codec);
}

/* end of TerraRt5650Codec.cpp */
