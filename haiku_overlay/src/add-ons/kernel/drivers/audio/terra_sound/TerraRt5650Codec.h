/*
    Project: Haiku Terra Sound
    --------------------------

    File: TerraRt5650Codec.h

    Purpose:

        Describe the RT5650 state and operations required by Terra's
        headphone playback path and quarantined internal-speaker shutdown.

    Responsibilities:

        * retain the Haiku I2C device binding
        * expose checked codec identification
        * expose the R52 playback power-up and power-down operations
        * select headphones or silence without enabling internal speakers
        * recover playback when the codec loses its programmed state
        * retain diagnostic APIs which reject speaker activation
        * expose a bounded read-only register snapshot

    This file intentionally does NOT contain:

        * Intel SST firmware or IPC definitions
        * multi_audio buffer management
        * codec IRQ handling, microphone, or capture policy
*/

#ifndef TERRA_RT5650_CODEC_H
#define TERRA_RT5650_CODEC_H


#include <KernelExport.h>
#include <i2c.h>


/*
    R93 containment policy after reported physical speaker damage. There is no
    setting or diagnostic override. Headphones remain supported, but speakers
    require hardware inspection and a separately reviewed implementation of
    the board's protection/processing before this source policy can change.
*/
static const bool kTerraRt5650SpeakerQuarantined = true;


enum terra_rt5650_playback_stage {
	TERRA_RT5650_STAGE_NONE = 0,
	TERRA_RT5650_STAGE_CONFIRM,
	TERRA_RT5650_STAGE_PROBE_PATCH,
	TERRA_RT5650_STAGE_DAI_CLOCK,
	TERRA_RT5650_STAGE_OUTPUT_MIXERS,
	TERRA_RT5650_STAGE_OUTPUT_POWER,
	TERRA_RT5650_STAGE_TRANSPORT_CLOCK,
	TERRA_RT5650_STAGE_TRANSPORT_ROUTE,
	/* Append stages so existing diagnostic values remain stable. */
	TERRA_RT5650_STAGE_STANDBY
};


enum terra_rt5650_output_route {
	TERRA_RT5650_OUTPUT_NONE = 0,
	TERRA_RT5650_OUTPUT_HEADPHONE,
	TERRA_RT5650_OUTPUT_SPEAKER
};


struct terra_rt5650_codec {
	i2c_device_interface* bus;
	i2c_device cookie;
	uint16 address;
	uint16 vendor;
	uint16 vendor1;
	uint16 deviceId;
	uint8 lastRegister;
	uint16 lastValue;
	status_t lastStatus;
	uint8 lastPlaybackFailureStage;
	uint8 lastPlaybackFailureRegister;
	uint16 lastPlaybackFailureValue;
	status_t lastPlaybackFailureStatus;
	bool confirmed;
	bool initialized;
	bool jackPresentKnown;
	bool jackPresent;
	uint16 lastJackDetectValue;
	status_t lastJackDetectStatus;
	bool comboJackPrepared;
	uint8 comboJackType;
	uint8 outputRoute;
	uint32 outputSwitchCount;
	uint32 resetRecoveryCount;
	uint32 jackModeMismatchCount;
	/* Last reset-evidence read pass; values are complete only when status is OK. */
	status_t resetCheckStatus;
	uint16 resetCheckI2s1;
	uint16 resetCheckPll1;
	uint16 resetCheckDigitalPower1;
	status_t lastOutputSwitchStatus;
	/* Failed shutdown stays pending until an explicit caller finishes it. */
	bool shutdownPending;
	status_t lastShutdownStatus;
	uint8 lastShutdownRegister;
	uint16 lastShutdownValue;
	uint32 speakerSelfTestCount;
	status_t lastSpeakerSelfTestStatus;
	uint8 lastSpeakerSelfTestFailureRegister;
	uint16 lastSpeakerSelfTestFailureValue;
	uint16 lastSpeakerSelfTestHaptic1;
	uint16 lastSpeakerSelfTestHaptic2;
	status_t lastSpeakerSelfTestRestoreStatus;
	uint8 lastSpeakerSelfTestRestoreRegister;
	uint16 lastSpeakerSelfTestRestoreValue;
	bool speakerSelfTestActive;
	bool lastSpeakerSelfTestBypassedMixer;
	bool headphoneAmpSequenceStarted;
	bool speakerAmpEnabled;
	/* Last checked shutdown, not an assumption derived from playbackEnabled. */
	bool speakerOffVerified;
	bool playbackEnabled;
};


/*
    Codec-register evidence

    These registers expose the selected clock, mixer, power, and output controls
    between SSP2 input and HPOL/HPOR or SPOL/SPOR. They cannot establish PLL lock,
    analog gain latching, power-rail state, or a valid serial waveform. The indexed
    values include the Linux patches and headphone depop state. Snapshot code
    must restore the private selector because it is shared codec state.
*/
struct terra_rt5650_register_snapshot {
	uint16 speakerVolume;
	uint16 headphoneVolume;
	uint16 dac1DigitalVolume;
	uint16 dacControl;
	uint16 adDaMixer;
	uint16 stereoDacMixer;
	uint16 analogDacSource;
	uint16 headphoneVolumeMixerLeft;
	uint16 headphoneVolumeMixerRight;
	uint16 headphoneOutputMixer;
	uint16 speakerMixerLeft;
	uint16 speakerMixerRight;
	uint16 speakerOutputMixer;
	uint16 speakerClassDRatio;
	uint16 digitalPower1;
	uint16 digitalPower2;
	uint16 analogPower1;
	uint16 analogPower2;
	uint16 mixerPower;
	uint16 volumePower;
	uint16 i2s1;
	uint16 addaClock1;
	uint16 dmicControl1;
	uint16 tdmControl1;
	uint16 tdmControl2;
	uint16 tdmControl3;
	uint16 tdmControl4;
	uint16 globalClock;
	uint16 pllControl1;
	uint16 pllControl2;
	uint16 asrc1;
	uint16 asrc2;
	uint16 asrc4;
	uint16 depopMode1;
	uint16 depopMode2;
	uint16 depopMode3;
	uint16 chargePump;
	uint16 micBias;
	uint16 analogJackDetect1;
	uint16 speakerClassDOutputControl;
	uint16 speakerClassDOutputControl1;
	uint16 irqControl2;
	uint16 gpioControl1;
	uint16 equalizerControl2;
	uint16 headphoneCalibration;
	uint16 softVolumeZeroCross1;
	uint16 softVolumeZeroCross2;
	uint16 inlineCommand3;
	uint16 generalControl1;
	uint16 generalControl3;
	uint16 privatePatch3d;
	uint16 privatePatch1c;
	uint16 privatePatch20;
	uint16 privatePatch21;
	uint16 privatePatch23;
	uint16 privatePatch3a;
	uint16 privateHeadphoneDcc;
	uint16 privateHeadphoneCalibration;
	uint16 privateHeadphoneAmplifier;
};


/* A register check identifies configuration faults, not acoustic output. */
struct terra_rt5650_path_check {
	uint8 reg;
	uint16 mask;
	uint16 expected;
	uint16 actual;
};


/*
    The board driver owns transport programming. These synchronous boundaries
    let it establish wire clocks before codec power-up and the digital route
    after supplies, before DAC/output power. No callback or cookie is retained.
    Both callbacks are required when hooks are supplied. They must be bounded,
    must not reenter the codec, and run under the caller's codec lock. The SST
    owner takes its operation lock before that lock, never from a callback.

    Without hooks, the caller guarantees transport is already configured.
    This is used for codec-only reset recovery while SST remains running and
    for offline tests, not for the initial multi_audio pipeline startup.
*/
struct terra_rt5650_playback_hooks {
	void* cookie;
	status_t (*enableClocks)(void* cookie);
	status_t (*configureRoute)(void* cookie);
};


/*
    Callers serialize all codec operations with one device-local semaphore.
    The per-transfer I2C bus lock does not serialize multi-register sequences
    or private index/data accesses. The snapshot checker alone needs no lock:
    it examines an already captured value and never accesses the device.
*/
void terra_rt5650_bind(terra_rt5650_codec* codec,
	i2c_device_interface* bus, i2c_device cookie, uint16 address);

status_t terra_rt5650_confirm(terra_rt5650_codec* codec);
status_t terra_rt5650_snapshot(terra_rt5650_codec* codec,
	terra_rt5650_register_snapshot* snapshot);
status_t terra_rt5650_check_speaker_path(
	const terra_rt5650_register_snapshot* snapshot,
	terra_rt5650_path_check* check);
status_t terra_rt5650_prepare_playback(terra_rt5650_codec* codec,
	const terra_rt5650_playback_hooks* hooks = NULL);
status_t terra_rt5650_update_output(terra_rt5650_codec* codec,
	bool* changed);
status_t terra_rt5650_run_speaker_self_test(terra_rt5650_codec* codec);
status_t terra_rt5650_run_speaker_mixer_bypass_test(
	terra_rt5650_codec* codec);
status_t terra_rt5650_stop_playback(terra_rt5650_codec* codec);
/* stop_playback also quiesces inherited hardware state before reset or attach. */


#endif

/* end of TerraRt5650Codec.h */
