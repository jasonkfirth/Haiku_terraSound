/*
    Project: Haiku Terra Sound
    --------------------------

    File: terra_rt5650_codec_test.cpp

    Purpose:

        Verify the focused RT5650 Terra playback sequence against an in-memory
        model of the codec's public and private register windows.

    Responsibilities:

        * model 8-bit register and 16-bit big-endian I2C transfers
        * verify the Terra headphone and class-D speaker power states
        * verify R52 AUTODISABLE speaker unmute ordering at each power edge
        * verify transport boundaries and filter-before-DAC dependencies
        * verify synchronous combo-jack preparation and failure cleanup
        * verify automatic output transitions from the polled jack status
        * verify recovery from a codec reset during active speaker playback
        * verify bounded haptic self-test routing and exact restoration
        * require the selected mono-filter ASRC supplies during a self-test
        * verify the exact bounded power-down register state
        * distinguish a jack-mode disturbance from a complete codec reset
        * inject every preparation and self-test transfer failure
        * retain setup and restoration errors and verify best-effort rollback

    This file intentionally does NOT contain:

        * Intel SST firmware, IPC, DMA, or interrupt tests
        * target hardware access
        * capture, microphone, or codec IRQ coverage
*/


#include "TerraRt5650Codec.h"


extern "C" int printf(const char* format, ...);


/* ------------------------------------------------------------------------- */
/* Mock RT5650 register file                                                  */
/* ------------------------------------------------------------------------- */

struct mock_rt5650 {
	/* Optional trace sink; called after successful public register writes. */
	void (*observeWrite)(mock_rt5650*, uint8, uint16);
	uint16 publicRegisters[256];
	uint16 privateRegisters[256];
	uint16 hapticAsrcPower;
	uint8 selectedPrivateRegister;
	uint8 failWriteRegister;
	uint8 dccBusyReadsRemaining;
	uint32 resetCount;
	uint32 acquireCount;
	uint32 releaseCount;
	uint32 acquireDepth;
	uint32 adDaMixerWriteCount;
	uint32 jackDetectChargePumpCount;
	uint32 headphonePowerClearCount;
	uint32 headphonePowerSetCount;
	uint32 speakerVolumeClockPowerCount;
	uint32 speakerVolumeClockReleaseCount;
	uint32 speakerPowerUpCount;
	uint32 speakerUnmuteCount;
	uint32 hapticTriggerCount;
	uint32 transferCount;
	uint32 failTransferAt;
	uint8 failedTransferRegister;
	uint8 failReadRegister;
	bool failReadOnce;
	bool failReadAfterTrigger;
	bool failWriteAfterTrigger;
	bool speakerVolumeWrittenWithoutClock;
	bool failWriteOnce;
	bool failWritePersistent;
	bool discardWrite;
	bool busProtocolError;
	bool comboJackBoostSeen;
	bool classDPoweredWithoutLinuxSpeakerRoute;
	bool speakerUnmutedBeforeClassDReady;
	bool headphoneUnmutedBeforeDepop;
	bool dacPoweredBeforeSupplies;
	bool supplyPoweredBeforeTransportClock;
	bool transportRequired;
	bool transportClockReady;
	bool transportRouteReady;
	bool jackAbsent;
	bool headphoneChargePumpBeforeComboJack;
	bool headphonePowerSetBeforeDepop;
	bool headphoneDepopRunSeen;
	bool hapticSpeakerRouteSeen;
	bool hapticDirectSpeakerRouteSeen;
};


static void
mock_load_reset_defaults(mock_rt5650* mock)
{
	for (size_t index = 0; index < 256; index++) {
		mock->publicRegisters[index] = 0;
		mock->privateRegisters[index] = 0;
	}

	mock->selectedPrivateRegister = 0;

	/*
	    These are the reset values whose preserved bits participate in the
	    focused Linux sequence. Identity registers remain readable after a
	    software reset on the real codec.
	*/
	mock->publicRegisters[0x01] = 0xc8c8;
	mock->publicRegisters[0x02] = 0xc8c8;
	mock->publicRegisters[0x0c] = 0x2824;
	mock->publicRegisters[0x19] = 0xafaf;
	mock->publicRegisters[0x1b] = 0x0001;
	mock->publicRegisters[0x29] = 0x8080;
	mock->publicRegisters[0x2a] = 0x5656;
	mock->publicRegisters[0x2b] = 0x5454;
	mock->publicRegisters[0x2d] = 0x0000;
	mock->publicRegisters[0x40] = 0x001f;
	mock->publicRegisters[0x42] = 0x001f;
	mock->publicRegisters[0x45] = 0x6000;
	mock->publicRegisters[0x46] = 0x003e;
	mock->publicRegisters[0x47] = 0x003e;
	mock->publicRegisters[0x48] = 0xf807;
	mock->publicRegisters[0x4a] = 0x0004;
	mock->publicRegisters[0x56] = 0x0111;
	mock->publicRegisters[0x57] = 0x0064;
	mock->publicRegisters[0x61] = 0x0300;
	mock->publicRegisters[0x63] = 0x00c2;
	mock->publicRegisters[0x70] = 0x8000;
	mock->publicRegisters[0x73] = 0x7770;
	mock->publicRegisters[0x75] = 0x2409;
	mock->publicRegisters[0x77] = 0x0c00;
	mock->publicRegisters[0x78] = 0x0000;
	mock->publicRegisters[0x79] = 0x0123;
	mock->publicRegisters[0x7a] = 0x0123;
	mock->publicRegisters[0x8a] = 0x0120;
	mock->publicRegisters[0x8e] = 0x0004;
	mock->publicRegisters[0x8f] = 0x1100;
	mock->publicRegisters[0x90] = 0x0646;
	mock->publicRegisters[0x91] = 0x0c06;
	mock->publicRegisters[0x93] = 0x0000;
	mock->publicRegisters[0x94] = mock->jackAbsent ? 0x0220 : 0x0200;
	mock->publicRegisters[0xa0] = 0xa0a8;
	mock->publicRegisters[0xa1] = 0x0059;
	mock->publicRegisters[0xbd] = 0x0000;
	mock->publicRegisters[0xc0] = 0x0000;
	mock->publicRegisters[0xd6] = 0x0400;
	mock->publicRegisters[0xd9] = 0x0809;
	mock->publicRegisters[0xda] = 0x0000;
	mock->publicRegisters[0xdd] = 0x001b;
	mock->publicRegisters[0xf8] = 0xf000;
	mock->publicRegisters[0xfa] = 0x2060;
	mock->publicRegisters[0xfc] = 0x0000;
	mock->publicRegisters[0xfd] = 0x0002;
	mock->publicRegisters[0xfe] = 0x10ec;
	mock->publicRegisters[0xff] = 0x6419;
}


static status_t
mock_exec_command(i2c_device cookie, i2c_op operation, const void* command,
	size_t commandLength, void* data, size_t dataLength)
{
	mock_rt5650* mock = static_cast<mock_rt5650*>(cookie);
	const uint8* commandBytes = static_cast<const uint8*>(command);
	uint8* dataBytes = static_cast<uint8*>(data);
	uint8 reg;
	uint16 value;

	if (mock == NULL || commandBytes == NULL || dataBytes == NULL)
		return B_BAD_VALUE;
	if (mock->acquireDepth != 1)
		return B_NOT_ALLOWED;
	if (commandLength != 1 || dataLength != 2)
		return B_BAD_VALUE;

	mock->transferCount++;
	if (mock->failTransferAt != 0
			&& mock->transferCount == mock->failTransferAt) {
		mock->failedTransferRegister = commandBytes[0];
		return B_ERROR;
	}
	reg = commandBytes[0];
	if (operation == I2C_OP_READ_STOP) {
		if (mock->failReadOnce && reg == mock->failReadRegister
				&& (!mock->failReadAfterTrigger || mock->hapticTriggerCount > 0)) {
			mock->failReadOnce = false;
			return B_ERROR;
		}
		if (reg == 0x6c) {
			value = mock->privateRegisters[mock->selectedPrivateRegister];
			if (mock->selectedPrivateRegister == 0x77
					&& mock->dccBusyReadsRemaining > 0) {
				mock->dccBusyReadsRemaining--;
				if (mock->dccBusyReadsRemaining == 0) {
					mock->privateRegisters[0x77]
						= static_cast<uint16>(
							mock->privateRegisters[0x77] & ~0x8000);
				}
			}
		} else {
			value = mock->publicRegisters[reg];
		}

		dataBytes[0] = static_cast<uint8>(value >> 8);
		dataBytes[1] = static_cast<uint8>(value & 0xff);
		return B_OK;
	}

	if (operation != I2C_OP_WRITE_STOP)
		return B_BAD_VALUE;

	if (mock->failWriteOnce && reg == mock->failWriteRegister
			&& (!mock->failWriteAfterTrigger || mock->hapticTriggerCount > 0)) {
		mock->failWriteOnce = false;
		return B_ERROR;
	}

	if (reg == mock->failWriteRegister) {
		if (mock->failWritePersistent)
			return B_ERROR;
		if (mock->discardWrite)
			return B_OK;
	}
	value = static_cast<uint16>((static_cast<uint16>(dataBytes[0]) << 8)
		| static_cast<uint16>(dataBytes[1]));
	if (reg == 0x00 && value == 0) {
		mock_load_reset_defaults(mock);
		mock->resetCount++;
	} else if (reg == 0x6a) {
		mock->selectedPrivateRegister = static_cast<uint8>(value);
		mock->publicRegisters[reg] = value;
	} else if (reg == 0x6c) {
		mock->privateRegisters[mock->selectedPrivateRegister] = value;
		if (mock->selectedPrivateRegister == 0x77
				&& (value & 0x8000) != 0) {
			/*
			    Model one busy observation before the DCC hardware clears
			    its completion bit. This exercises the bounded retry path.
			*/
			mock->dccBusyReadsRemaining = 1;
		}
		mock->publicRegisters[reg] = value;
	} else {
		if (reg == 0x56 && (value & 0x8000) != 0) {
			/*
			    R52 is_using_asrc() connects the mono filters to ASRC1
			    bits 9/8 with our ASRC2=0x1111 clock selection. The
			    independent R52 C fixture checks these supply masks.
			*/
			mock->hapticTriggerCount++;
			mock->hapticAsrcPower = mock->publicRegisters[0x83];
			mock->hapticSpeakerRouteSeen
				= (mock->publicRegisters[0x01] & 0x3f3f) == 0x0808
					&& (mock->publicRegisters[0x1b] & 0x0007) == 0x0004
					&& (mock->publicRegisters[0x2b] & 0x0400) == 0
					&& (mock->publicRegisters[0x2d] & 0x0003) == 0x0002
					&& (mock->publicRegisters[0x46] & 0x0006) == 0x0002
					&& (mock->publicRegisters[0x61] & 0x03c1) == 0x03c1
					&& (mock->publicRegisters[0x62] & 0x0600) == 0x0600
					&& (mock->publicRegisters[0x83] & 0x0300) == 0x0300;
			mock->hapticDirectSpeakerRouteSeen
				= (mock->publicRegisters[0x1b] & 0x0007) == 0x0004
					&& (mock->publicRegisters[0x2a] & 0x0010) == 0
					&& (mock->publicRegisters[0x2d] & 0x0004) == 0x0004
					&& (mock->publicRegisters[0x48] & 0xf005) == 0xb005
					&& (mock->publicRegisters[0x61] & 0x0341) == 0x0341
					&& (mock->publicRegisters[0x62] & 0x0200) == 0x0200
					&& (mock->publicRegisters[0x83] & 0x0100) == 0x0100;
			mock->publicRegisters[0x57]
				= static_cast<uint16>(mock->publicRegisters[0x57] | 0x4000);
			value = static_cast<uint16>(value & ~0x8000);
		}
		if (reg == 0x29)
			mock->adDaMixerWriteCount++;
		if (reg == 0x0a && (value & 0x0004) != 0)
			mock->comboJackBoostSeen = true;
		if (reg == 0x91 && value == 0x0006)
			mock->jackDetectChargePumpCount++;
		if (reg == 0x91 && value == 0x0e06
				&& !mock->comboJackBoostSeen) {
			mock->headphoneChargePumpBeforeComboJack = true;
		}
		if (reg == 0x8f && value == 0x1140)
			mock->headphoneDepopRunSeen = true;
		if (reg == 0x93) {
			if ((mock->publicRegisters[reg] & 0x0010) == 0
					&& (value & 0x0010) != 0) {
				mock->speakerVolumeClockPowerCount++;
			}
			if ((mock->publicRegisters[reg] & 0x0010) != 0
					&& (value & 0x0010) == 0) {
				mock->speakerVolumeClockReleaseCount++;
			}
		}
		if (reg == 0x01
				&& (value & 0x3f3f)
					!= (mock->publicRegisters[reg] & 0x3f3f)
				&& (mock->publicRegisters[0x93] & 0x0010) == 0) {
			mock->speakerVolumeWrittenWithoutClock = true;
		}
		/*
		    R52 soc-dapm.c orders the SPK amp PGA (sequence class 9)
		    before the AUTODISABLE kcontrols (class 12). The UCM channel
		    switch is already on, but both physical SPKVOL mute bits must
		    remain set at the class-D power edge. Testing only the final
		    register values missed the inverted order in R78 through R84.
		*/
		if (reg == 0x61
				&& (mock->publicRegisters[reg] & 0x0301) != 0x0301
				&& (value & 0x0301) == 0x0301) {
			mock->speakerPowerUpCount++;
			if ((mock->publicRegisters[0x01] & 0xc0c0) != 0x8080
					|| (mock->publicRegisters[0x65] & 0x3000) != 0x3000
					|| (mock->publicRegisters[0x66] & 0xc000) != 0xc000
					|| (value & 0x00c0) != 0x00c0
					|| (mock->publicRegisters[0x46] & 0x0006) != 0
					|| (mock->publicRegisters[0x47] & 0x0006) != 0
					|| (mock->publicRegisters[0x2d] & 0x0003) != 0) {
				mock->classDPoweredWithoutLinuxSpeakerRoute = true;
			}
		}
		if (reg == 0x01
				&& (mock->publicRegisters[reg] & 0x8080) == 0x8080
				&& (value & 0x8080) != 0x8080) {
			mock->speakerUnmuteCount++;
			if ((mock->publicRegisters[0x61] & 0x0301) != 0x0301
					|| (mock->publicRegisters[0xfc] & 0x0600) != 0x0200) {
				mock->speakerUnmutedBeforeClassDReady = true;
			}
		}
		if (reg == 0x02
				&& (mock->publicRegisters[reg] & 0x8080) == 0x8080
				&& (value & 0x8080) != 0x8080
				&& (!mock->headphoneDepopRunSeen
					|| (mock->publicRegisters[0x63] & 0x00c0) != 0x00c0
					|| (mock->publicRegisters[0x8e] & 0x0010) == 0)) {
			mock->headphoneUnmutedBeforeDepop = true;
		}
		/* R52 powers supply-class filters and AIF before the class-7 DACs. */
		if (reg == 0x61
				&& ((value & ~mock->publicRegisters[reg]) & 0x18c0) != 0
				&& ((value & 0x8000) == 0
					|| (mock->publicRegisters[0x62] & 0x0800) == 0
					|| (mock->publicRegisters[0x83] & 0x0c00) != 0x0c00
					|| (mock->publicRegisters[0x64] & 0x0200) == 0
					|| (mock->publicRegisters[0x80] & 0xc000) != 0x4000
					|| (mock->transportRequired && !mock->transportRouteReady))) {
			mock->dacPoweredBeforeSupplies = true;
		}
		if (reg == 0x61 && mock->transportRequired
				&& (mock->publicRegisters[reg] & 0x8000) == 0
				&& (value & 0x8000) != 0 && !mock->transportClockReady) {
			mock->supplyPoweredBeforeTransportClock = true;
		}
		if (reg == 0x63) {
			uint16 previousPower
				= static_cast<uint16>(mock->publicRegisters[reg] & 0x00c0);
			uint16 nextPower = static_cast<uint16>(value & 0x00c0);

			if (previousPower != 0 && nextPower == 0)
				mock->headphonePowerClearCount++;
			if (previousPower == 0 && nextPower != 0) {
				mock->headphonePowerSetCount++;
				if (!mock->headphoneDepopRunSeen)
					mock->headphonePowerSetBeforeDepop = true;
			}
		}
		mock->publicRegisters[reg] = value;
	}
	if (mock->observeWrite != NULL)
		mock->observeWrite(mock, reg, value);

	return B_OK;
}


static status_t
mock_acquire_bus(i2c_device cookie)
{
	mock_rt5650* mock = static_cast<mock_rt5650*>(cookie);

	if (mock == NULL)
		return B_BAD_VALUE;
	if (mock->acquireDepth != 0)
		return B_BUSY;

	mock->acquireDepth = 1;
	mock->acquireCount++;
	return B_OK;
}


static void
mock_release_bus(i2c_device cookie)
{
	mock_rt5650* mock = static_cast<mock_rt5650*>(cookie);

	if (mock == NULL || mock->acquireDepth != 1) {
		if (mock != NULL)
			mock->busProtocolError = true;
		return;
	}

	mock->acquireDepth = 0;
	mock->releaseCount++;
}


static i2c_device_interface sMockBus = {
	{},
	mock_exec_command,
	mock_acquire_bus,
	mock_release_bus
};

static bigtime_t sSnoozeTotal = 0;


/*
    The production codec code delays after reset and bias enable. Sleeping is
    unnecessary for an in-memory register model, so the kernel call records the
    requested interval without waiting.
*/
extern "C" status_t
snooze(bigtime_t microseconds)
{
	sSnoozeTotal += microseconds;
	return B_OK;
}


/* ------------------------------------------------------------------------- */
/* Test reporting                                                            */
/* ------------------------------------------------------------------------- */

static int sFailureCount = 0;


static void
check_true(const char* name, bool condition)
{
	if (condition)
		return;

	printf("FAIL: %s\n", name);
	sFailureCount++;
}


static void
check_status(const char* name, status_t actual, status_t expected)
{
	if (actual == expected)
		return;

	printf("FAIL: %s: got %ld, expected %ld\n", name,
		static_cast<long>(actual), static_cast<long>(expected));
	sFailureCount++;
}


static void
check_register(const char* name, const mock_rt5650* mock, uint8 reg,
	uint16 expected)
{
	uint16 actual = mock->publicRegisters[reg];

	if (actual == expected)
		return;

	printf("FAIL: %s register 0x%02x: got 0x%04x, expected 0x%04x\n",
		name, static_cast<unsigned>(reg), static_cast<unsigned>(actual),
		static_cast<unsigned>(expected));
	sFailureCount++;
}


static void
check_private_register(const char* name, const mock_rt5650* mock, uint8 reg,
	uint16 expected)
{
	uint16 actual = mock->privateRegisters[reg];

	if (actual == expected)
		return;

	printf("FAIL: %s private register 0x%02x: got 0x%04x, expected 0x%04x\n",
		name, static_cast<unsigned>(reg), static_cast<unsigned>(actual),
		static_cast<unsigned>(expected));
	sFailureCount++;
}


static void
check_register_files_equal(const char* name, const mock_rt5650* mock,
	const uint16* publicRegisters, const uint16* privateRegisters)
{
	for (size_t index = 0; index < 256; index++) {
		if (mock->publicRegisters[index] != publicRegisters[index]) {
			printf("FAIL: %s public register 0x%02x changed: "
				"got 0x%04x, expected 0x%04x\n", name,
				static_cast<unsigned>(index),
				static_cast<unsigned>(mock->publicRegisters[index]),
				static_cast<unsigned>(publicRegisters[index]));
			sFailureCount++;
			return;
		}
		if (mock->privateRegisters[index] != privateRegisters[index]) {
			printf("FAIL: %s private register 0x%02x changed: "
				"got 0x%04x, expected 0x%04x\n", name,
				static_cast<unsigned>(index),
				static_cast<unsigned>(mock->privateRegisters[index]),
				static_cast<unsigned>(privateRegisters[index]));
			sFailureCount++;
			return;
		}
	}
}


/* ------------------------------------------------------------------------- */
/* Exact R52 playback and shutdown state                                      */
/* ------------------------------------------------------------------------- */

static void
test_prepare_and_stop()
{
	mock_rt5650 mock = {};
	terra_rt5650_codec codec;
	terra_rt5650_register_snapshot snapshot;
	uint8 savedLastRegister;
	uint8 savedPrivateRegister;
	uint16 savedLastValue;
	status_t savedLastStatus;
	status_t status;

	mock_load_reset_defaults(&mock);
	sSnoozeTotal = 0;
	terra_rt5650_bind(&codec, &sMockBus, &mock, 0x1a);

	status = terra_rt5650_prepare_playback(&codec);
	check_status("prepare playback", status, B_OK);
	check_true("codec confirmed", codec.confirmed);
	check_true("codec initialized", codec.initialized);
	check_true("playback enabled", codec.playbackEnabled);
	check_true("inserted jack selected headphone output",
		codec.jackPresentKnown && codec.jackPresent
			&& codec.outputRoute == TERRA_RT5650_OUTPUT_HEADPHONE
			&& !codec.speakerAmpEnabled);
	check_true("combo jack prepared", codec.comboJackPrepared);
	check_true("combo jack classified as headphone",
		codec.comboJackType == 4);
	check_true("successful prepare has no failure snapshot",
		codec.lastPlaybackFailureStage == TERRA_RT5650_STAGE_NONE
			&& codec.lastPlaybackFailureStatus == B_OK);
	check_true("one software reset", mock.resetCount == 1);
	check_true("AD/DA mixer reset, mute and deferred unmute were written",
		mock.adDaMixerWriteCount == 3);
	check_true("bounded speaker clock, jack, DCC, bias, and headphone settling",
		sSnoozeTotal == 1172000);
	check_true("speaker volume used the Linux RC-clock guard",
		mock.speakerVolumeClockPowerCount == 1
			&& mock.speakerVolumeClockReleaseCount == 1
			&& !mock.speakerVolumeWrittenWithoutClock);
	check_true("headphone physical unmute followed depop",
		!mock.headphoneUnmutedBeforeDepop);
	check_true("headphone DAC followed filter supplies",
		!mock.dacPoweredBeforeSupplies);
	check_true("one synchronous jack-detect charge-pump transition",
		mock.jackDetectChargePumpCount == 1);
	check_true("combo-jack boost was enabled before the headphone pump",
		mock.comboJackBoostSeen
			&& !mock.headphoneChargePumpBeforeComboJack);
	check_true("R52 retained reset headphone power through startup",
		mock.headphonePowerClearCount == 0
			&& mock.headphonePowerSetCount == 0);
	check_true("headphone power was raised after depop entered run state",
		!mock.headphonePowerSetBeforeDepop);
	check_true("I2C bus protocol remained valid", !mock.busProtocolError);
	check_true("I2C bus released after prepare",
		mock.acquireDepth == 0 && mock.acquireCount == mock.releaseCount);

	check_private_register("probe patch", &mock, 0x3d, 0x3600);
	check_private_register("Terra R52 class-D patch", &mock, 0x1c, 0xfd20);
	check_private_register("probe patch", &mock, 0x20, 0x611f);
	check_private_register("probe patch", &mock, 0x21, 0x4040);
	check_private_register("probe patch", &mock, 0x23, 0x0004);
	check_private_register("Terra R52 private reset state", &mock, 0x3a,
		0x0000);

	check_register("vendor patch", &mock, 0xf6, 0x0100);
	check_register("Terra R52 inline command reset state", &mock, 0xdd,
		0x001b);
	check_register("Terra R52 class-D output control", &mock, 0xa0, 0xa0a8);
	check_register("Terra R52 class-D output control 1", &mock, 0xa1, 0x0059);
	check_register("inactive Terra R52 detector clock", &mock, 0xfc, 0x0000);
	check_register("ASRC4", &mock, 0x8a, 0x0120);
	check_register("ASRC2", &mock, 0x84, 0x1111);
	check_register("I2S1", &mock, 0x70, 0x8123);
	check_register("TDM", &mock, 0x77, 0x85a0);
	check_register("ADDA clock", &mock, 0x73, 0x1770);
	check_register("global clock", &mock, 0x80, 0x4000);
	check_register("PLL control 1", &mock, 0x81, 0x0f03);
	check_register("PLL control 2", &mock, 0x82, 0x3000);
	check_register("ASRC power", &mock, 0x83, 0x0c00);

	check_register("AD/DA mixer", &mock, 0x29, 0x8080);
	check_register("stereo DAC mixer", &mock, 0x2a, 0x1616);
	check_register("left headphone volume mixer", &mock, 0x40, 0x001e);
	check_register("right headphone volume mixer", &mock, 0x42, 0x001e);
	check_register("headphone output mixer", &mock, 0x45, 0x4000);
	check_register("headphone volume", &mock, 0x02, 0x1111);
	check_register("combo-jack boost", &mock, 0x0a, 0x0004);
	check_register("manual jack detect released", &mock, 0x0b, 0x0000);
	check_register("jack-detect mode", &mock, 0xf8, 0x00f0);
	check_register("analog jack status and mode", &mock, 0x94, 0x0202);

	check_register("digital power 1", &mock, 0x61, 0x9800);
	check_register("digital power 2", &mock, 0x62, 0x0800);
	check_register("analog power 1", &mock, 0x63, 0xe8da);
	check_register("analog power 2", &mock, 0x64, 0x0204);
	check_register("mixer power", &mock, 0x65, 0x00c2);
	check_register("volume power", &mock, 0x66, 0x0c20);
	check_register("general control 1", &mock, 0xfa, 0x2061);
	check_register("headphone depop mode 1", &mock, 0x8e, 0x001d);
	check_register("active depop state", &mock, 0x8f, 0x1140);
	check_register("headphone depop mode 3", &mock, 0x90, 0x0737);
	check_register("headphone charge pump", &mock, 0x91, 0x0e06);
	check_private_register("headphone DCC", &mock, 0x77, 0x1f01);
	check_private_register("headphone calibration", &mock, 0x3e, 0x7400);
	check_private_register("headphone amplifier", &mock, 0x37, 0xfc00);

	savedLastRegister = codec.lastRegister;
	savedPrivateRegister = mock.selectedPrivateRegister;
	savedLastValue = codec.lastValue;
	savedLastStatus = codec.lastStatus;
	status = terra_rt5650_snapshot(&codec, &snapshot);
	check_status("active public-register snapshot", status, B_OK);
	check_true("snapshot preserves operational codec evidence",
		codec.lastRegister == savedLastRegister
			&& codec.lastValue == savedLastValue
			&& codec.lastStatus == savedLastStatus);
	check_true("snapshot restores private-register selector",
		mock.selectedPrivateRegister == savedPrivateRegister);
	check_true("snapshot captures route state",
		snapshot.speakerVolume == 0xcccc
			&& snapshot.headphoneVolume == 0x1111
			&& snapshot.dac1DigitalVolume == 0xafaf
			&& snapshot.dacControl == 0x0001
			&& snapshot.adDaMixer == 0x8080
			&& snapshot.stereoDacMixer == 0x1616
			&& snapshot.analogDacSource == 0x0000
			&& snapshot.headphoneVolumeMixerLeft == 0x001e
			&& snapshot.headphoneVolumeMixerRight == 0x001e
			&& snapshot.headphoneOutputMixer == 0x4000
			&& snapshot.speakerMixerLeft == 0x003c
			&& snapshot.speakerMixerRight == 0x003c
			&& snapshot.speakerOutputMixer == 0xd806
			&& snapshot.speakerClassDRatio == 0x0004
			&& snapshot.speakerClassDOutputControl == 0xa0a8
			&& snapshot.speakerClassDOutputControl1 == 0x0059);
	check_true("snapshot captures power state",
		snapshot.digitalPower1 == 0x9800
			&& snapshot.digitalPower2 == 0x0800
			&& snapshot.analogPower1 == 0xe8da
			&& snapshot.analogPower2 == 0x0204
			&& snapshot.mixerPower == 0x00c2
			&& snapshot.volumePower == 0x0c20);
	check_true("snapshot captures serial state",
		snapshot.i2s1 == 0x8123
			&& snapshot.addaClock1 == 0x1770
			&& snapshot.dmicControl1 == 0x2409
			&& snapshot.tdmControl1 == 0x85a0
			&& snapshot.tdmControl2 == 0x0000
			&& snapshot.tdmControl3 == 0x0123
			&& snapshot.tdmControl4 == 0x0123
			&& snapshot.globalClock == 0x4000
			&& snapshot.pllControl1 == 0x0f03
			&& snapshot.pllControl2 == 0x3000
			&& snapshot.asrc1 == 0x0c00
			&& snapshot.asrc2 == 0x1111
			&& snapshot.asrc4 == 0x0120);
	check_true("snapshot captures analog state",
		snapshot.depopMode1 == 0x001d
			&& snapshot.depopMode2 == 0x1140
			&& snapshot.depopMode3 == 0x0737
			&& snapshot.chargePump == 0x0e06
			&& snapshot.headphoneCalibration == 0x0400
			&& snapshot.softVolumeZeroCross1 == 0x0809
			&& snapshot.softVolumeZeroCross2 == 0x0000
			&& snapshot.inlineCommand3 == 0x001b
			&& snapshot.generalControl1 == 0x2061);
	check_true("snapshot captures private state",
		snapshot.privatePatch3d == 0x3600
			&& snapshot.privatePatch1c == 0xfd20
			&& snapshot.privatePatch20 == 0x611f
			&& snapshot.privatePatch21 == 0x4040
			&& snapshot.privatePatch23 == 0x0004
			&& snapshot.privatePatch3a == 0x0000
			&& snapshot.privateHeadphoneDcc == 0x1f01
			&& snapshot.privateHeadphoneCalibration == 0x7400
			&& snapshot.privateHeadphoneAmplifier == 0xfc00);
	check_true("snapshot released I2C bus",
		mock.acquireDepth == 0 && mock.acquireCount == mock.releaseCount);

	status = terra_rt5650_stop_playback(&codec);
	check_status("stop playback", status, B_OK);
	check_true("playback disabled", !codec.playbackEnabled);
	check_true("headphone amp sequence stopped",
		!codec.headphoneAmpSequenceStarted);
	check_true("headphone shutdown settling interval",
		sSnoozeTotal == 1272000);
	check_true("headphone shutdown removed the retained amplifier power",
		mock.headphonePowerClearCount == 1
			&& mock.headphonePowerSetCount == 0);
	check_register("muted headphone volume", &mock, 0x02, 0xd1d1);
	check_register("muted speaker volume", &mock, 0x01, 0xcccc);
	check_register("stopped digital power 1", &mock, 0x61, 0x0000);
	check_register("stopped digital power 2", &mock, 0x62, 0x0000);
	check_register("stopped analog power 1", &mock, 0x63, 0x0002);
	check_register("stopped analog power 2", &mock, 0x64, 0x0000);
	check_register("stopped mixer power", &mock, 0x65, 0x0000);
	check_register("stopped volume power", &mock, 0x66, 0x0000);
	check_register("stopped ASRC power", &mock, 0x83, 0x0000);
	check_register("stopped system clock", &mock, 0x80, 0x8000);
	check_register("stopped depop", &mock, 0x8f, 0x1100);
	check_register("stopped headphone depop", &mock, 0x8e, 0x0001);
	check_register("stopped general control 1", &mock, 0xfa, 0x2060);
	check_true("I2C bus released after stop",
		mock.acquireDepth == 0 && mock.acquireCount == mock.releaseCount);
}


/* ------------------------------------------------------------------------- */
/* Speaker selection and automatic jack transitions                          */
/* ------------------------------------------------------------------------- */

static void
test_speaker_and_live_output_switching()
{
	mock_rt5650 mock = {};
	terra_rt5650_codec codec;
	bool changed;
	status_t status;

	mock.jackAbsent = true;
	mock_load_reset_defaults(&mock);
	sSnoozeTotal = 0;
	terra_rt5650_bind(&codec, &sMockBus, &mock, 0x1a);

	status = terra_rt5650_prepare_playback(&codec);
	check_status("prepare playback without a jack", status, B_OK);
	check_true("absent jack selected speaker output",
		codec.jackPresentKnown && !codec.jackPresent
			&& codec.outputRoute == TERRA_RT5650_OUTPUT_SPEAKER
			&& codec.speakerAmpEnabled
			&& !codec.headphoneAmpSequenceStarted);
	check_true("speaker prepare used the bounded volume-clock interval",
		sSnoozeTotal == 280000);
	check_true("speaker volume used the Linux RC-clock guard",
		mock.speakerVolumeClockPowerCount == 1
			&& mock.speakerVolumeClockReleaseCount == 1
			&& !mock.speakerVolumeWrittenWithoutClock);
	check_true("cold speaker start follows R52 AUTODISABLE ordering",
		mock.speakerPowerUpCount == 1 && mock.speakerUnmuteCount == 1
			&& !mock.classDPoweredWithoutLinuxSpeakerRoute
			&& !mock.speakerUnmutedBeforeClassDReady);
	check_true("speaker DAC followed filter supplies",
		!mock.dacPoweredBeforeSupplies);
	check_register("active speaker volume", &mock, 0x01, 0x0c0c);
	check_register("inactive headphone volume", &mock, 0x02, 0xd1d1);
	check_register("speaker left dual-DAC mixer", &mock, 0x46, 0x0038);
	check_register("speaker right dual-DAC mixer", &mock, 0x47, 0x0038);
	check_register("speaker output mixer", &mock, 0x48, 0xd806);
	check_register("speaker class-D ratio", &mock, 0x4a, 0x0004);
	check_register("speaker class-D output control", &mock, 0xa0, 0xa0a8);
	check_register("speaker class-D output control 1", &mock, 0xa1, 0x0059);
	check_register("speaker digital power", &mock, 0x61, 0x9bc1);
	check_register("speaker DAC2 uses stereo mixer", &mock, 0x2d, 0x0000);
	check_register("speaker needs no mono filter", &mock, 0x62, 0x0800);
	check_register("speaker needs no mono ASRC", &mock, 0x83, 0x0c00);
	check_register("Terra R52 speaker analog power", &mock, 0x63, 0xe8da);
	check_register("speaker mixer power", &mock, 0x65, 0x3002);
	check_register("speaker volume power", &mock, 0x66, 0xc000);
	check_register("speaker detector clock", &mock, 0xfc, 0x0200);
	check_register("speaker equalizer disabled", &mock, 0xb1, 0x0000);
	check_register("absent jack status and Terra mode", &mock, 0x94,
		0x0222);

	mock.jackAbsent = false;
	mock.publicRegisters[0x94]
		= static_cast<uint16>(mock.publicRegisters[0x94] & ~0x0020);
	changed = false;
	status = terra_rt5650_update_output(&codec, &changed);
	check_status("switch speaker to headphone", status, B_OK);
	check_true("headphone insertion changed the route",
		changed && codec.outputSwitchCount == 1
			&& codec.outputRoute == TERRA_RT5650_OUTPUT_HEADPHONE
			&& codec.headphoneAmpSequenceStarted
			&& !codec.speakerAmpEnabled);
	check_true("headphone transition retained bounded Linux delays",
		sSnoozeTotal == 1172000);
	check_register("inserted headphone volume", &mock, 0x02, 0x1111);
	check_true("inserted headphone unmuted after depop",
		!mock.headphoneUnmutedBeforeDepop);
	check_register("muted switched-off speaker", &mock, 0x01, 0xcccc);
	check_register("headphone digital power", &mock, 0x61, 0x9800);
	check_register("headphone disconnects left speaker DAC2", &mock, 0x46, 0x003c);
	check_register("headphone disconnects right speaker DAC2", &mock, 0x47, 0x003c);
	check_register("headphone mixer power after switch", &mock, 0x65,
		0x00c2);
	check_register("headphone volume power after switch", &mock, 0x66,
		0x0c20);
	check_register("speaker detector clock stopped", &mock, 0xfc, 0x0000);

	changed = true;
	status = terra_rt5650_update_output(&codec, &changed);
	check_status("stable jack poll", status, B_OK);
	check_true("stable jack poll did not rerun a transition",
		!changed && codec.outputSwitchCount == 1
			&& sSnoozeTotal == 1172000);

	mock.jackAbsent = true;
	mock.publicRegisters[0x94]
		= static_cast<uint16>(mock.publicRegisters[0x94] | 0x0020);
	changed = false;
	status = terra_rt5650_update_output(&codec, &changed);
	check_status("switch headphone to speaker", status, B_OK);
	check_true("headphone removal changed the route",
		changed && codec.outputSwitchCount == 2
			&& codec.outputRoute == TERRA_RT5650_OUTPUT_SPEAKER
			&& !codec.headphoneAmpSequenceStarted
			&& codec.speakerAmpEnabled
			&& !codec.comboJackPrepared);
	check_true("headphone removal included bounded depop shutdown",
		sSnoozeTotal == 1272000);
	check_register("restored speaker volume", &mock, 0x01, 0x0c0c);
	check_register("removed headphone volume", &mock, 0x02, 0xd1d1);
	check_register("restored speaker digital power", &mock, 0x61, 0x9bc1);
	check_register("restored speaker left dual-DAC mixer", &mock, 0x46, 0x0038);
	check_register("restored speaker right dual-DAC mixer", &mock, 0x47, 0x0038);
	check_register("restored speaker mixer power", &mock, 0x65, 0x3002);
	check_register("restored speaker volume power", &mock, 0x66, 0xc000);
	check_register("restored speaker detector clock", &mock, 0xfc, 0x0200);
	check_true("headphone removal follows R52 AUTODISABLE ordering",
		mock.speakerPowerUpCount == 2 && mock.speakerUnmuteCount == 2
			&& !mock.classDPoweredWithoutLinuxSpeakerRoute
			&& !mock.speakerUnmutedBeforeClassDReady);
	check_register("combo-jack boost released", &mock, 0x0a, 0x0000);
	check_register("manual jack detect asserted for removal", &mock, 0x0b,
		0x1000);
	check_true("automatic transitions released the I2C bus",
		!mock.busProtocolError && mock.acquireDepth == 0
			&& mock.acquireCount == mock.releaseCount);

	/*
	    Model the live failure seen after the codec register file returned to
	    reset defaults while SST playback and the driver remained active.
	    A_JD_CTRL1 alone is inconclusive. Independent I2S, PLL, and power
	    defaults distinguish this full reset from an isolated mode fault.
	*/
	mock_load_reset_defaults(&mock);
	changed = false;
	status = terra_rt5650_update_output(&codec, &changed);
	check_status("recover speaker playback after codec reset", status, B_OK);
	check_true("codec reset recovery restored the speaker route",
		changed && codec.resetRecoveryCount == 1
			&& codec.playbackEnabled && codec.initialized
			&& codec.outputRoute == TERRA_RT5650_OUTPUT_SPEAKER
			&& codec.speakerAmpEnabled
			&& !codec.jackPresent);
	check_true("codec reset recovery reran one software reset",
		mock.resetCount == 2);
	check_true("codec reset recovery retained bounded setup delays",
		sSnoozeTotal == 1552000);
	check_register("recovered Terra jack mode", &mock, 0x94, 0x0222);
	check_register("recovered I2S1", &mock, 0x70, 0x8123);
	check_register("recovered global clock", &mock, 0x80, 0x4000);
	check_register("recovered speaker digital power", &mock, 0x61, 0x9bc1);
	check_true("reset recovery follows R52 AUTODISABLE ordering",
		mock.speakerPowerUpCount == 3 && mock.speakerUnmuteCount == 3
			&& !mock.classDPoweredWithoutLinuxSpeakerRoute
			&& !mock.speakerUnmutedBeforeClassDReady);
	check_private_register("recovered private patch", &mock, 0x3d, 0x3600);
	check_true("codec reset recovery released the I2C bus",
		!mock.busProtocolError && mock.acquireDepth == 0
			&& mock.acquireCount == mock.releaseCount);

	status = terra_rt5650_stop_playback(&codec);
	check_status("stop speaker playback", status, B_OK);
	check_true("speaker shutdown removed every output",
		!codec.playbackEnabled
			&& codec.outputRoute == TERRA_RT5650_OUTPUT_NONE
			&& !codec.speakerAmpEnabled);
	check_register("stopped speaker digital power", &mock, 0x61, 0x0000);
	check_register("stopped speaker mixer power", &mock, 0x65, 0x0000);
	check_register("stopped speaker volume power", &mock, 0x66, 0x0000);
	check_register("stopped Terra R52 speaker analog power", &mock, 0x63,
		0x00c2);
	check_register("stopped speaker detector clock", &mock, 0xfc, 0x0000);
}


static void
test_failed_output_switch_is_not_retried()
{
	mock_rt5650 mock = {};
	terra_rt5650_codec codec;
	bool changed;
	status_t status;

	mock_load_reset_defaults(&mock);
	sSnoozeTotal = 0;
	terra_rt5650_bind(&codec, &sMockBus, &mock, 0x1a);
	status = terra_rt5650_prepare_playback(&codec);
	check_status("prepare headphone before switch fault", status, B_OK);

	mock.jackAbsent = true;
	mock.publicRegisters[0x94]
		= static_cast<uint16>(mock.publicRegisters[0x94] | 0x0020);
	/*
	    Terra R52 raises the detector clock after class-D power. Failing that
	    final event write verifies that cleanup reverses the partially powered
	    speaker path and does not retry the accepted physical jack edge.
	*/
	mock.failWriteRegister = 0xfc;
	mock.failWriteOnce = true;
	changed = true;
	status = terra_rt5650_update_output(&codec, &changed);
	check_status("injected speaker transition failure", status, B_ERROR);
	check_true("failed transition consumed one-shot fault",
		!mock.failWriteOnce);
	check_true("failed transition accepted the physical edge once",
		codec.jackPresentKnown && !codec.jackPresent
			&& codec.outputSwitchCount == 0
			&& codec.lastOutputSwitchStatus == B_ERROR);
	check_true("failed transition selected no live output",
		!changed && codec.outputRoute == TERRA_RT5650_OUTPUT_NONE
			&& !codec.headphoneAmpSequenceStarted
			&& !codec.speakerAmpEnabled);
	check_register("failed transition muted headphone", &mock, 0x02,
		0xd1d1);
	check_register("failed transition muted speaker", &mock, 0x01,
		0xcccc);
	check_register("failed transition stopped class-D", &mock, 0x61,
		0x9800);
	check_register("failed transition stopped detector clock", &mock, 0xfc,
		0x0000);

	changed = true;
	status = terra_rt5650_update_output(&codec, &changed);
	check_status("stable edge after transition fault", status, B_ERROR);
	check_true("stable edge did not retry failed transition",
		!changed && codec.outputSwitchCount == 0
			&& codec.outputRoute == TERRA_RT5650_OUTPUT_NONE
			&& !codec.speakerAmpEnabled
			&& codec.lastOutputSwitchStatus == B_ERROR);
	check_true("failed transition test released the I2C bus",
		!mock.busProtocolError && mock.acquireDepth == 0
			&& mock.acquireCount == mock.releaseCount);
	check_true("failed transition retained the failing event register",
		codec.lastPlaybackFailureStatus == B_ERROR
			&& codec.lastPlaybackFailureRegister == 0xfc);
	check_status("prepare cannot hide a latched route failure",
		terra_rt5650_prepare_playback(&codec), B_ERROR);

	status = terra_rt5650_stop_playback(&codec);
	check_status("stop after transition fault", status, B_OK);
}


/* ------------------------------------------------------------------------- */
/* Identity rejection and bounded rollback                                   */
/* ------------------------------------------------------------------------- */

static void
test_wrong_codec_is_rejected()
{
	mock_rt5650 mock = {};
	terra_rt5650_codec codec;
	status_t status;

	mock_load_reset_defaults(&mock);
	mock.publicRegisters[0xff] = 0x1234;
	terra_rt5650_bind(&codec, &sMockBus, &mock, 0x1a);

	status = terra_rt5650_confirm(&codec);
	check_status("wrong codec identity", status, B_DEVICE_NOT_FOUND);
	check_true("wrong codec is not confirmed", !codec.confirmed);
	check_true("wrong codec is not initialized", !codec.initialized);
	check_true("wrong codec playback remains disabled",
		!codec.playbackEnabled);
	check_true("identity check released I2C bus",
		mock.acquireDepth == 0 && mock.acquireCount == mock.releaseCount);
}


static void
test_speaker_volume_failure_releases_clock()
{
	mock_rt5650 mock = {};
	terra_rt5650_codec codec;
	status_t status;

	mock_load_reset_defaults(&mock);
	mock.failWriteRegister = 0x01;
	mock.failWriteOnce = true;
	terra_rt5650_bind(&codec, &sMockBus, &mock, 0x1a);

	status = terra_rt5650_prepare_playback(&codec);
	check_status("injected speaker volume failure", status, B_ERROR);
	check_true("failed speaker volume consumed one-shot fault",
		!mock.failWriteOnce);
	check_true("failed speaker volume retained exact stage",
		codec.lastPlaybackFailureStage
			== TERRA_RT5650_STAGE_OUTPUT_MIXERS);
	check_true("failed speaker volume retained exact transaction",
		codec.lastPlaybackFailureRegister == 0x01
			&& codec.lastPlaybackFailureValue == 0xcccc
			&& codec.lastPlaybackFailureStatus == B_ERROR);
	check_true("failed speaker volume released the RC clock",
		mock.speakerVolumeClockPowerCount == 1
			&& mock.speakerVolumeClockReleaseCount == 1
			&& (mock.publicRegisters[0x93] & 0x0010) == 0);
	check_true("failed speaker volume released the I2C bus",
		!mock.busProtocolError && mock.acquireDepth == 0
			&& mock.acquireCount == mock.releaseCount);
}


static void
test_standby_failure_precedes_volume()
{
	mock_rt5650 mock = {};
	terra_rt5650_codec codec;

	mock_load_reset_defaults(&mock);
	mock.jackAbsent = true;
	mock.failWriteRegister = 0x63;
	mock.failWriteOnce = true;
	terra_rt5650_bind(&codec, &sMockBus, &mock, 0x1a);
	check_status("standby reference write failure",
		terra_rt5650_prepare_playback(&codec), B_ERROR);
	check_true("standby failure retains its stage and register",
		codec.lastPlaybackFailureStage == TERRA_RT5650_STAGE_STANDBY
			&& codec.lastPlaybackFailureRegister == 0x63);
	check_true("failed standby does not reach volume or amplifier setup",
		mock.speakerVolumeClockPowerCount == 0 && mock.speakerPowerUpCount == 0
			&& !codec.playbackEnabled && !codec.shutdownPending);
	check_true("failed standby cleanup mutes the common DAC inputs",
		(mock.publicRegisters[0x29] & 0x4040) == 0x4040);
	check_true("standby failure releases ownership",
		mock.acquireDepth == 0 && mock.acquireCount == mock.releaseCount
			&& !mock.busProtocolError);
}


static void
test_prepare_failure_rolls_power_back()
{
	mock_rt5650 mock = {};
	terra_rt5650_codec codec;
	status_t status;

	mock_load_reset_defaults(&mock);
	mock.failWriteRegister = 0x90;
	mock.failWriteOnce = true;
	terra_rt5650_bind(&codec, &sMockBus, &mock, 0x1a);

	status = terra_rt5650_prepare_playback(&codec);
	check_status("injected prepare failure", status, B_ERROR);
	check_true("failed prepare consumed one-shot fault", !mock.failWriteOnce);
	check_true("failed prepare keeps codec initialized", codec.initialized);
	check_true("failed prepare does not claim playback",
		!codec.playbackEnabled);
	check_true("failed prepare retained its exact stage",
		codec.lastPlaybackFailureStage
			== TERRA_RT5650_STAGE_OUTPUT_POWER);
	check_status("failed prepare retained its exact status",
		codec.lastPlaybackFailureStatus, B_ERROR);
	check_true("failed prepare retained its exact register and value",
		codec.lastPlaybackFailureRegister == 0x90
			&& codec.lastPlaybackFailureValue == 0x0737);
	check_true("failed sequence no longer marked active",
		!codec.headphoneAmpSequenceStarted);
	check_true("failed sequence retained the initialized amp-off state",
		mock.headphonePowerClearCount == 1
			&& mock.headphonePowerSetCount == 0);
	check_register("rollback headphone mute", &mock, 0x02, 0xd1d1);
	check_register("rollback digital power 1", &mock, 0x61, 0x0000);
	check_register("rollback digital power 2", &mock, 0x62, 0x0000);
	check_register("rollback analog power 1", &mock, 0x63, 0x0002);
	check_register("rollback analog power 2", &mock, 0x64, 0x0000);
	check_register("rollback mixer power", &mock, 0x65, 0x0000);
	check_register("rollback volume power", &mock, 0x66, 0x0000);
	check_register("rollback ASRC power", &mock, 0x83, 0x0000);
	check_register("rollback system clock", &mock, 0x80, 0x8000);
	check_register("rollback headphone depop", &mock, 0x8e, 0x0001);
	check_register("rollback depop standby", &mock, 0x8f, 0x1100);
	check_register("rollback general control 1", &mock, 0xfa, 0x2060);
	check_true("rollback released I2C bus",
		mock.acquireDepth == 0 && mock.acquireCount == mock.releaseCount);
}


static void
test_combo_jack_failure_releases_manual_detect()
{
	mock_rt5650 mock = {};
	terra_rt5650_codec codec;
	status_t status;

	mock_load_reset_defaults(&mock);
	mock.failWriteRegister = 0x0a;
	mock.failWriteOnce = true;
	terra_rt5650_bind(&codec, &sMockBus, &mock, 0x1a);

	status = terra_rt5650_prepare_playback(&codec);
	check_status("injected combo-jack failure", status, B_ERROR);
	check_true("failed combo-jack prepare is not reported complete",
		!codec.comboJackPrepared);
	check_true("failed combo-jack prepare retained headphone-power stage",
		codec.lastPlaybackFailureStage
			== TERRA_RT5650_STAGE_OUTPUT_POWER);
	check_true("failed combo-jack prepare retained failing transaction",
		codec.lastPlaybackFailureRegister == 0x0a
			&& codec.lastPlaybackFailureValue == 0x0004
			&& codec.lastPlaybackFailureStatus == B_ERROR);
	/* Complete shutdown uses the same disabled detector state as unplug. */
	check_register("failed combo-jack detector shut down",
		&mock, 0x0b, 0x1000);
	check_true("failed combo-jack prepare released I2C bus",
		mock.acquireDepth == 0 && mock.acquireCount == mock.releaseCount);
}


/* ------------------------------------------------------------------------- */
/* Bounded codec-local speaker self-test                                     */
/* ------------------------------------------------------------------------- */

static void
test_speaker_self_test_and_restore()
{
	mock_rt5650 mock = {};
	terra_rt5650_codec codec;
	uint16 savedPrivateRegisters[256];
	uint16 savedPublicRegisters[256];
	status_t status;

	mock.jackAbsent = true;
	mock_load_reset_defaults(&mock);
	terra_rt5650_bind(&codec, &sMockBus, &mock, 0x1a);
	status = terra_rt5650_prepare_playback(&codec);
	check_status("speaker self-test prepare", status, B_OK);
	for (size_t index = 0; index < 256; index++) {
		savedPublicRegisters[index] = mock.publicRegisters[index];
		savedPrivateRegisters[index] = mock.privateRegisters[index];
	}

	sSnoozeTotal = 0;
	status = terra_rt5650_run_speaker_self_test(&codec);
	check_status("speaker self-test", status, B_OK);
	check_true("speaker self-test accepted one request",
		codec.speakerSelfTestCount == 1
			&& codec.lastSpeakerSelfTestStatus == B_OK
			&& !codec.lastSpeakerSelfTestBypassedMixer
			&& !codec.speakerSelfTestActive);
	check_true("speaker self-test triggered the documented 800 Hz source",
		mock.hapticTriggerCount == 1 && mock.hapticSpeakerRouteSeen
			&& codec.lastSpeakerSelfTestHaptic1 == 0x1888
			&& codec.lastSpeakerSelfTestHaptic2 == 0x4c80);
	check_true("speaker self-test remained strictly bounded",
		sSnoozeTotal == 2660000);
	check_true("speaker self-test released every I2C transaction",
		!mock.busProtocolError && mock.acquireDepth == 0
			&& mock.acquireCount == mock.releaseCount);
	check_register_files_equal("speaker self-test restore", &mock,
		savedPublicRegisters, savedPrivateRegisters);
}


static void
test_speaker_mixer_bypass_test_and_restore()
{
	mock_rt5650 mock = {};
	terra_rt5650_codec codec;
	uint16 savedPrivateRegisters[256];
	uint16 savedPublicRegisters[256];
	status_t status;

	mock.jackAbsent = true;
	mock_load_reset_defaults(&mock);
	terra_rt5650_bind(&codec, &sMockBus, &mock, 0x1a);
	status = terra_rt5650_prepare_playback(&codec);
	check_status("speaker mixer-bypass prepare", status, B_OK);
	for (size_t index = 0; index < 256; index++) {
		savedPublicRegisters[index] = mock.publicRegisters[index];
		savedPrivateRegisters[index] = mock.privateRegisters[index];
	}

	sSnoozeTotal = 0;
	status = terra_rt5650_run_speaker_mixer_bypass_test(&codec);
	check_status("speaker mixer-bypass test", status, B_OK);
	check_true("speaker mixer-bypass accepted one request",
		codec.speakerSelfTestCount == 1
			&& codec.lastSpeakerSelfTestStatus == B_OK
			&& codec.lastSpeakerSelfTestBypassedMixer
			&& !codec.speakerSelfTestActive);
	check_true("speaker mixer-bypass used the direct Linux DAPM route",
		mock.hapticTriggerCount == 1 && mock.hapticDirectSpeakerRouteSeen
			&& codec.lastSpeakerSelfTestHaptic1 == 0x1888
			&& codec.lastSpeakerSelfTestHaptic2 == 0x4c80);
	check_true("speaker mixer-bypass remained strictly bounded",
		sSnoozeTotal == 2260000);
	check_true("speaker mixer-bypass released every I2C transaction",
		!mock.busProtocolError && mock.acquireDepth == 0
			&& mock.acquireCount == mock.releaseCount);
	check_register_files_equal("speaker mixer-bypass restore", &mock,
		savedPublicRegisters, savedPrivateRegisters);
}


static void
test_speaker_self_test_preserves_asrc_supplies()
{
	/*
	    Exercise pre-existing mono supplies and unrelated I2S2/DMIC STO1
	    supplies. Diagnostic setup must preserve them while the source runs,
	    then restore the exact prior state, including already powered mono
	    blocks. This checks more than restoration to the usual 0x0c00.
	*/
	const uint16 savedStates[] = {0x0c00, 0x0d00, 0x0e00, 0x1f80};
	for (unsigned mode = 0; mode < 2; mode++) {
		for (uint16 savedAsrc : savedStates) {
			mock_rt5650 mock = {};
			terra_rt5650_codec codec;
			mock.jackAbsent = true;
			mock_load_reset_defaults(&mock);
			terra_rt5650_bind(&codec, &sMockBus, &mock, 0x1a);
			check_status("ASRC preservation prepare",
				terra_rt5650_prepare_playback(&codec), B_OK);
			mock.publicRegisters[0x83] = savedAsrc;
			check_status("ASRC preservation self-test", mode == 0
				? terra_rt5650_run_speaker_self_test(&codec)
				: terra_rt5650_run_speaker_mixer_bypass_test(&codec), B_OK);
			const uint16 requiredAsrc = mode == 0 ? 0x0300 : 0x0100;
			check_true("diagnostic preserves ASRC supplies while active",
				mock.hapticAsrcPower == (savedAsrc | requiredAsrc));
			check_register("diagnostic restores prior ASRC supplies", &mock,
				0x83, savedAsrc);
		}
	}
}


static void
test_speaker_self_test_failure_restores_route()
{
	mock_rt5650 mock = {};
	terra_rt5650_codec codec;
	uint16 savedPrivateRegisters[256];
	uint16 savedPublicRegisters[256];
	status_t status;

	mock.jackAbsent = true;
	mock_load_reset_defaults(&mock);
	terra_rt5650_bind(&codec, &sMockBus, &mock, 0x1a);
	status = terra_rt5650_prepare_playback(&codec);
	check_status("failed speaker self-test prepare", status, B_OK);
	for (size_t index = 0; index < 256; index++) {
		savedPublicRegisters[index] = mock.publicRegisters[index];
		savedPrivateRegisters[index] = mock.privateRegisters[index];
	}

	mock.failWriteRegister = 0x56;
	mock.failWriteOnce = true;
	status = terra_rt5650_run_speaker_self_test(&codec);
	check_status("injected speaker self-test failure", status, B_ERROR);
	check_true("failed speaker self-test retained its first failure",
		codec.speakerSelfTestCount == 1
			&& codec.lastSpeakerSelfTestStatus == B_ERROR
			&& codec.lastSpeakerSelfTestFailureRegister == 0x56
			&& !codec.speakerSelfTestActive);
	check_true("failed speaker self-test released every I2C transaction",
		!mock.busProtocolError && mock.acquireDepth == 0
			&& mock.acquireCount == mock.releaseCount);
	check_register_files_equal("failed speaker self-test restore", &mock,
		savedPublicRegisters, savedPrivateRegisters);
}


static void
test_speaker_self_test_rejects_headphone_route()
{
	mock_rt5650 mock = {};
	terra_rt5650_codec codec;
	uint16 savedPrivateRegisters[256];
	uint16 savedPublicRegisters[256];
	status_t status;

	mock_load_reset_defaults(&mock);
	terra_rt5650_bind(&codec, &sMockBus, &mock, 0x1a);
	status = terra_rt5650_prepare_playback(&codec);
	check_status("headphone self-test gate prepare", status, B_OK);
	for (size_t index = 0; index < 256; index++) {
		savedPublicRegisters[index] = mock.publicRegisters[index];
		savedPrivateRegisters[index] = mock.privateRegisters[index];
	}

	sSnoozeTotal = 0;
	status = terra_rt5650_run_speaker_self_test(&codec);
	check_status("headphone route rejects speaker self-test", status,
		B_NOT_ALLOWED);
	check_true("rejected speaker self-test made no attempt",
		codec.speakerSelfTestCount == 0 && !codec.speakerSelfTestActive
			&& sSnoozeTotal == 0);
	check_register_files_equal("rejected speaker self-test", &mock,
		savedPublicRegisters, savedPrivateRegisters);
}


/* ------------------------------------------------------------------------- */
/* Fault isolation and transfer-failure coverage                              */
/* ------------------------------------------------------------------------- */

static void
test_jack_mode_fault_does_not_reset_playback()
{
	mock_rt5650 mock = {};
	terra_rt5650_codec codec;
	bool changed = true;
	mock.jackAbsent = true;
	mock_load_reset_defaults(&mock);
	terra_rt5650_bind(&codec, &sMockBus, &mock, 0x1a);
	check_status("mode fault prepare", terra_rt5650_prepare_playback(&codec), B_OK);
	mock.publicRegisters[0x94] = 0x0200;
	uint32 before = mock.resetCount;
	check_status("isolated JD mode fault", terra_rt5650_update_output(&codec,
		&changed), B_BAD_DATA);
	check_true("mode fault preserves active speaker and records evidence",
		!changed && mock.resetCount == before && codec.resetRecoveryCount == 0
			&& codec.jackModeMismatchCount == 1 && codec.speakerAmpEnabled
			&& codec.outputRoute == TERRA_RT5650_OUTPUT_SPEAKER
			&& !codec.jackPresent && codec.resetCheckI2s1 == 0x8123
			&& codec.resetCheckPll1 == 0x0f03
			&& codec.resetCheckStatus == B_OK
			&& codec.resetCheckDigitalPower1 == 0x9bc1);
	/* A failed corroborating read cannot authorize a reset either. */
	mock.failReadOnce = true;
	mock.failReadRegister = 0x81;
	check_status("reset evidence read failure", terra_rt5650_update_output(&codec,
		&changed), B_ERROR);
	check_true("failed read preserves speaker", mock.resetCount == before
		&& codec.speakerAmpEnabled && !mock.failReadOnce
		&& codec.resetCheckStatus == B_ERROR
		&& codec.resetCheckDigitalPower1 == 0);
	mock.publicRegisters[0x94] = 0x0222;
	check_status("recovered JD mode without reset", terra_rt5650_update_output(
		&codec, &changed), B_OK);
	check_true("recovered JD mode retained speaker", !changed
		&& mock.resetCount == before && codec.speakerAmpEnabled);
}


static void
test_failed_reconfirmation_clears_identity()
{
	mock_rt5650 mock = {};
	terra_rt5650_codec codec;
	mock_load_reset_defaults(&mock);
	terra_rt5650_bind(&codec, &sMockBus, &mock, 0x1a);
	check_status("initial identity", terra_rt5650_confirm(&codec), B_OK);
	mock.failReadRegister = 0xfe;
	mock.failReadOnce = true;
	check_status("identity read failure", terra_rt5650_confirm(&codec), B_ERROR);
	check_true("failed identity is no longer confirmed", !codec.confirmed);
}


static void
test_speaker_path_check()
{
	mock_rt5650 mock = {};
	terra_rt5650_codec codec;
	terra_rt5650_register_snapshot snapshot;
	terra_rt5650_path_check check;
	mock.jackAbsent = true;
	mock_load_reset_defaults(&mock);
	terra_rt5650_bind(&codec, &sMockBus, &mock, 0x1a);
	check_status("path check prepare", terra_rt5650_prepare_playback(&codec), B_OK);
	check_status("path check snapshot", terra_rt5650_snapshot(&codec, &snapshot),
		B_OK);
	uint32 before = mock.transferCount;
	check_status("configured speaker path", terra_rt5650_check_speaker_path(
		&snapshot, &check), B_OK);
	snapshot.speakerVolume |= 0x4000;
	check_status("speaker channel mute", terra_rt5650_check_speaker_path(
		&snapshot, &check), B_BAD_DATA);
	check_true("speaker mute localized", check.reg == 0x01
		&& check.mask == 0xc0c0 && check.expected == 0);
	snapshot.speakerVolume = 0x0c0c;
	snapshot.volumePower = 0;
	check_status("missing speaker volume power", terra_rt5650_check_speaker_path(
		&snapshot, &check), B_BAD_DATA);
	check_true("speaker supply localized", check.reg == 0x66);
	snapshot.volumePower = 0xc000;
	snapshot.i2s1 = 0x8000;
	check_status("missing serial format", terra_rt5650_check_speaker_path(
		&snapshot, &check), B_BAD_DATA);
	check_true("serial format localized without I2C", check.reg == 0x70
		&& mock.transferCount == before);
	snapshot.i2s1 = 0x8123;
	snapshot.digitalPower2 = 0;
	check_status("missing DAC filter power", terra_rt5650_check_speaker_path(
		&snapshot, &check), B_BAD_DATA);
	check_true("DAC filter power localized without I2C", check.reg == 0x62
		&& mock.transferCount == before);
	snapshot.digitalPower2 = 0x0800;

	const terra_rt5650_register_snapshot good = snapshot;
	struct path_fault {
		uint16 terra_rt5650_register_snapshot::*field;
		uint16 bit;
		uint8 reg;
	};
	const path_fault faults[] = {
		{ &terra_rt5650_register_snapshot::dac1DigitalVolume, 0x0200, 0x19 },
		{ &terra_rt5650_register_snapshot::addaClock1, 0x1000, 0x73 },
		{ &terra_rt5650_register_snapshot::tdmControl4, 0x0100, 0x7a },
		{ &terra_rt5650_register_snapshot::adDaMixer, 0x0400, 0x29 },
		{ &terra_rt5650_register_snapshot::adDaMixer, 0x8000, 0x29 },
		{ &terra_rt5650_register_snapshot::speakerVolume, 0x0100, 0x01 },
		{ &terra_rt5650_register_snapshot::speakerClassDRatio, 0x0001, 0x4a },
		{ &terra_rt5650_register_snapshot::speakerMixerLeft, 0x0004, 0x46 },
		{ &terra_rt5650_register_snapshot::speakerMixerRight, 0x0004, 0x47 },
		{ &terra_rt5650_register_snapshot::analogDacSource, 0x0002, 0x2d },
		{ &terra_rt5650_register_snapshot::analogDacSource, 0x0001, 0x2d },
		{ &terra_rt5650_register_snapshot::digitalPower1, 0x0080, 0x61 },
		{ &terra_rt5650_register_snapshot::digitalPower1, 0x0040, 0x61 }
	};
	for (size_t index = 0; index < sizeof(faults) / sizeof(faults[0]); index++) {
		snapshot = good;
		snapshot.*(faults[index].field) ^= faults[index].bit;
		check_status("speaker gain/clock/source fault",
			terra_rt5650_check_speaker_path(&snapshot, &check), B_BAD_DATA);
		check_true("speaker gain/clock/source fault localized",
			check.reg == faults[index].reg && mock.transferCount == before);
	}
}


static void
test_self_test_busy_and_restore_failure()
{
	mock_rt5650 mock = {};
	terra_rt5650_codec codec;
	mock.jackAbsent = true;
	mock_load_reset_defaults(&mock);
	terra_rt5650_bind(&codec, &sMockBus, &mock, 0x1a);
	check_status("restore fault prepare", terra_rt5650_prepare_playback(&codec),
		B_OK);
	mock.publicRegisters[0x57] |= 0x4000;
	check_status("busy haptic rejected", terra_rt5650_run_speaker_self_test(
		&codec), B_NOT_ALLOWED);
	check_true("busy haptic did not trigger", mock.hapticTriggerCount == 0);
	mock.publicRegisters[0x57] = 0x0064;
	mock.failWriteRegister = 0x48;
	mock.failWriteOnce = true;
	mock.failWriteAfterTrigger = true;
	check_status("bypass restore failure", terra_rt5650_run_speaker_mixer_bypass_test(
		&codec), B_ERROR);
	check_true("restore fault retained original register",
		codec.lastSpeakerSelfTestRestoreStatus == B_ERROR
			&& codec.lastSpeakerSelfTestRestoreRegister == 0x48
			&& codec.lastSpeakerSelfTestFailureRegister == 0x48
			&& codec.lastSpeakerSelfTestRestoreValue == 0xd806);
	check_true("restore failure disabled playback",
		!codec.playbackEnabled && !codec.initialized && !codec.speakerAmpEnabled
			&& codec.outputRoute == TERRA_RT5650_OUTPUT_NONE);
	check_register("restore failure muted speaker", &mock, 0x01, 0xcccc);
	check_register("restore failure removed class D", &mock, 0x61, 0x0000);
	check_true("restore failure released bus", mock.acquireDepth == 0
		&& mock.acquireCount == mock.releaseCount);
	check_status("explicit restart after restore failure",
		terra_rt5650_prepare_playback(&codec), B_OK);
	check_register("restart rebuilt speaker source", &mock, 0x48, 0xd806);
}


static void
test_self_test_keeps_both_failures()
{
	mock_rt5650 mock = {};
	terra_rt5650_codec codec;
	mock.jackAbsent = true;
	mock_load_reset_defaults(&mock);
	terra_rt5650_bind(&codec, &sMockBus, &mock, 0x1a);
	check_status("dual-fault prepare", terra_rt5650_prepare_playback(&codec), B_OK);

	/* Fail the running-status read, then a different register during rollback. */
	mock.failReadRegister = 0x57;
	mock.failReadOnce = true;
	mock.failReadAfterTrigger = true;
	mock.failWriteRegister = 0x48;
	mock.failWriteOnce = true;
	mock.failWriteAfterTrigger = true;
	check_status("dual-fault self-test",
		terra_rt5650_run_speaker_mixer_bypass_test(&codec), B_ERROR);
	check_true("both injected faults reached", !mock.failReadOnce
		&& !mock.failWriteOnce);
	check_true("setup failure retained independently",
		codec.lastSpeakerSelfTestStatus == B_ERROR
			&& codec.lastSpeakerSelfTestFailureRegister == 0x57);
	check_true("restoration failure retained independently",
		codec.lastSpeakerSelfTestRestoreStatus == B_ERROR
			&& codec.lastSpeakerSelfTestRestoreRegister == 0x48);
	check_true("dual failure invalidated route",
		!codec.playbackEnabled && !codec.initialized && !codec.speakerAmpEnabled);
	check_register("dual failure removed DAC and amplifier power", &mock, 0x61, 0);
}


/* ------------------------------------------------------------------------- */
/* Board transport boundaries                                                */
/* ------------------------------------------------------------------------- */

struct mock_playback_transport {
	mock_rt5650* codec;
	unsigned calls;
	unsigned failStage;
};


static status_t
mock_enable_transport_clock(void* cookie)
{
	mock_playback_transport* transport
		= static_cast<mock_playback_transport*>(cookie);
	mock_rt5650* mock = transport->codec;
	check_true("transport clock configured exactly once", transport->calls == 0);
	transport->calls++;
	check_true("transport callback has no I2C bus ownership", mock->acquireDepth == 0);
	check_true("codec format precedes transport clock",
		(mock->publicRegisters[0x70] & 0x8133) == 0x8123
			&& (mock->publicRegisters[0x77] & 0x8ff0) == 0x85a0
			&& (mock->publicRegisters[0x80] & 0xc000) == 0x4000);
	check_true("clock starts before playback supplies and while outputs muted",
		(mock->publicRegisters[0x61] & 0x9801) == 0
			&& (mock->publicRegisters[0x01] & 0xc0c0) == 0xc0c0
			&& (mock->publicRegisters[0x02] & 0xc0c0) == 0xc0c0);
	if (transport->failStage == 1)
		return B_TIMED_OUT;
	mock->transportClockReady = true;
	return B_OK;
}


static status_t
mock_configure_transport_route(void* cookie)
{
	mock_playback_transport* transport
		= static_cast<mock_playback_transport*>(cookie);
	mock_rt5650* mock = transport->codec;
	check_true("digital route follows transport clock", transport->calls == 1
		&& mock->transportClockReady);
	transport->calls++;
	check_true("route callback has no I2C bus ownership", mock->acquireDepth == 0);
	check_true("route follows supplies but precedes DAC and amplifier power",
		(mock->publicRegisters[0x61] & 0x9bc1) == 0x8000
			&& (mock->publicRegisters[0x62] & 0x0800) == 0x0800
			&& (mock->publicRegisters[0x83] & 0x0c00) == 0x0c00
			&& (mock->publicRegisters[0x63] & 0xe818) == 0xe818
			&& (mock->publicRegisters[0x01] & 0xc0c0) == 0xc0c0
			&& (mock->publicRegisters[0x02] & 0xc0c0) == 0xc0c0);
	if (transport->failStage == 2)
		return B_TIMED_OUT;
	mock->transportRouteReady = true;
	return B_OK;
}


static void
test_transport_boundaries_and_failures()
{
	for (unsigned route = 0; route < 2; route++) {
		for (unsigned failure = 0; failure <= 2; failure++) {
			mock_rt5650 mock = {};
			terra_rt5650_codec codec;
			mock.jackAbsent = route != 0;
			mock.transportRequired = true;
			mock_load_reset_defaults(&mock);
			terra_rt5650_bind(&codec, &sMockBus, &mock, 0x1a);
			mock_playback_transport transport = { &mock, 0, failure };
			const terra_rt5650_playback_hooks hooks = {
				&transport, mock_enable_transport_clock, mock_configure_transport_route
			};
			check_status("transport preparation", terra_rt5650_prepare_playback(
				&codec, &hooks), failure == 0 ? B_OK : B_TIMED_OUT);
			check_true("transport failure stops later boundaries",
				transport.calls == (failure == 1 ? 1U : 2U));
			check_true("transport and codec power prerequisites retained",
				!mock.supplyPoweredBeforeTransportClock && !mock.dacPoweredBeforeSupplies
					&& !mock.speakerUnmutedBeforeClassDReady
					&& !mock.headphoneUnmutedBeforeDepop);
			if (failure != 0) {
				check_true("failed transport cannot enable playback",
					!codec.playbackEnabled && !codec.speakerAmpEnabled
						&& !codec.headphoneAmpSequenceStarted);
				check_register("failed transport removes digital power", &mock, 0x61, 0);
				check_true("transport error is not attributed to a codec register",
					codec.lastPlaybackFailureRegister == 0
						&& codec.lastPlaybackFailureValue == 0
						&& codec.lastPlaybackFailureStatus == B_TIMED_OUT
						&& codec.lastPlaybackFailureStage == (failure == 1
							? TERRA_RT5650_STAGE_TRANSPORT_CLOCK
							: TERRA_RT5650_STAGE_TRANSPORT_ROUTE));
			} else {
				check_status("already prepared transport is not replayed",
					terra_rt5650_prepare_playback(&codec, &hooks), B_OK);
				check_true("already prepared skipped both hooks", transport.calls == 2);
				check_status("transport-backed stop", terra_rt5650_stop_playback(&codec), B_OK);
			}
		}
	}

	mock_rt5650 mock = {};
	terra_rt5650_codec codec;
	terra_rt5650_bind(&codec, &sMockBus, &mock, 0x1a);
	const terra_rt5650_playback_hooks invalid = { &mock, NULL, NULL };
	check_status("incomplete hooks rejected", terra_rt5650_prepare_playback(
		&codec, &invalid), B_BAD_VALUE);
	check_true("invalid hooks made no bus access", mock.transferCount == 0);
}


static void
test_every_prepare_transfer_failure()
{
	for (unsigned route = 0; route < 2; route++) {
		mock_rt5650 baseline = {};
		terra_rt5650_codec codec;
		baseline.jackAbsent = route != 0;
		baseline.transportRequired = true;
		mock_load_reset_defaults(&baseline);
		terra_rt5650_bind(&codec, &sMockBus, &baseline, 0x1a);
		mock_playback_transport transport = { &baseline, 0, 0 };
		const terra_rt5650_playback_hooks hooks = {
			&transport, mock_enable_transport_clock, mock_configure_transport_route
		};
		check_status("fault matrix baseline", terra_rt5650_prepare_playback(&codec, &hooks),
			B_OK);
		for (uint32 failure = 1; failure <= baseline.transferCount; failure++) {
			mock_rt5650 mock = {};
			mock.jackAbsent = route != 0;
			mock.transportRequired = true;
			mock_load_reset_defaults(&mock);
			mock.failTransferAt = failure;
			terra_rt5650_bind(&codec, &sMockBus, &mock, 0x1a);
			transport.codec = &mock;
			transport.calls = 0;
			check_status("prepare transfer failure", terra_rt5650_prepare_playback(
				&codec, &hooks), B_ERROR);
			check_true("failed prepare cannot report active playback",
				!codec.playbackEnabled && !codec.speakerAmpEnabled
					&& !codec.headphoneAmpSequenceStarted);
			check_true("failed prepare balances bus ownership",
				mock.acquireDepth == 0 && mock.acquireCount == mock.releaseCount
					&& !mock.busProtocolError);
			check_true("I2C failure retains clock and DAC prerequisites",
				!mock.supplyPoweredBeforeTransportClock && !mock.dacPoweredBeforeSupplies);
			check_true("failed prepare releases temporary speaker clock",
				(mock.publicRegisters[0x93] & 0x0010) == 0);
			check_true("failed prepare releases combo-jack boost",
				(mock.publicRegisters[0x0a] & 0x0004) == 0);
		}
		printf("checked %lu preparation transfer faults for %s\n",
			static_cast<unsigned long>(baseline.transferCount),
			route == 0 ? "headphones" : "speakers");
	}
}


static void
test_every_output_switch_transfer_failure()
{
	/* A route edge can fail before or after accepting the new jack state.
	   Preserve either result's ownership, then require explicit stop to remove
	   all shared and speaker-only DAC power without another playback attempt. */
	for (unsigned route = 0; route < 2; route++) {
		mock_rt5650 baseline = {};
		terra_rt5650_codec codec;
		baseline.jackAbsent = route == 0;
		mock_load_reset_defaults(&baseline);
		terra_rt5650_bind(&codec, &sMockBus, &baseline, 0x1a);
		check_status("switch matrix prepare", terra_rt5650_prepare_playback(&codec), B_OK);
		baseline.jackAbsent = !baseline.jackAbsent;
		baseline.publicRegisters[0x94] = static_cast<uint16>(
			(baseline.publicRegisters[0x94] & ~0x0020)
				| (baseline.jackAbsent ? 0x0020 : 0));
		const uint32 before = baseline.transferCount;
		check_status("switch matrix baseline", terra_rt5650_update_output(&codec, NULL), B_OK);
		const uint32 count = baseline.transferCount - before;
		check_true("switch matrix exercised a complete route edge",
			count > 1 && codec.outputSwitchCount == 1
				&& codec.outputRoute == (route == 0
					? TERRA_RT5650_OUTPUT_HEADPHONE : TERRA_RT5650_OUTPUT_SPEAKER));
		for (uint32 failure = 1; failure <= count; failure++) {
			mock_rt5650 mock = {};
			mock.jackAbsent = route == 0;
			mock_load_reset_defaults(&mock);
			terra_rt5650_bind(&codec, &sMockBus, &mock, 0x1a);
			check_status("switch fault prepare", terra_rt5650_prepare_playback(&codec), B_OK);
			mock.jackAbsent = !mock.jackAbsent;
			mock.publicRegisters[0x94] = static_cast<uint16>(
				(mock.publicRegisters[0x94] & ~0x0020)
					| (mock.jackAbsent ? 0x0020 : 0));
			mock.failTransferAt = mock.transferCount + failure;
			check_status("switch transfer failure", terra_rt5650_update_output(&codec, NULL),
				B_ERROR);
			check_status("stop after switch failure", terra_rt5650_stop_playback(&codec), B_OK);
			check_true("switch failure cleanup removes both DAC pairs and outputs",
				(mock.publicRegisters[0x61] & 0x9bc1) == 0
					&& (mock.publicRegisters[0x01] & 0xc0c0) == 0xc0c0
					&& (mock.publicRegisters[0x02] & 0xc0c0) == 0xc0c0
					&& !codec.playbackEnabled && !codec.speakerAmpEnabled);
			check_true("switch failure releases every bus transaction",
				mock.acquireDepth == 0 && mock.acquireCount == mock.releaseCount
					&& !mock.busProtocolError);
		}
		printf("checked %lu output-switch transfer faults toward %s\n",
			static_cast<unsigned long>(count), route == 0 ? "headphones" : "speakers");
	}
}


static void
test_every_self_test_transfer_failure()
{
	for (unsigned mode = 0; mode < 2; mode++) {
		mock_rt5650 baseline = {};
		terra_rt5650_codec codec;
		baseline.jackAbsent = true;
		mock_load_reset_defaults(&baseline);
		terra_rt5650_bind(&codec, &sMockBus, &baseline, 0x1a);
		check_status("self-test fault matrix prepare",
			terra_rt5650_prepare_playback(&codec), B_OK);
		const uint32 before = baseline.transferCount;
		check_status("self-test fault matrix baseline", mode == 0
			? terra_rt5650_run_speaker_self_test(&codec)
			: terra_rt5650_run_speaker_mixer_bypass_test(&codec), B_OK);
		const uint32 count = baseline.transferCount - before;
		for (uint32 failure = 1; failure <= count; failure++) {
			mock_rt5650 mock = {};
			uint16 savedPublic[256];
			uint16 savedPrivate[256];
			mock.jackAbsent = true;
			mock_load_reset_defaults(&mock);
			terra_rt5650_bind(&codec, &sMockBus, &mock, 0x1a);
			check_status("self-test fault case prepare",
				terra_rt5650_prepare_playback(&codec), B_OK);
			for (size_t index = 0; index < 256; index++) {
				savedPublic[index] = mock.publicRegisters[index];
				savedPrivate[index] = mock.privateRegisters[index];
			}
			mock.failTransferAt = mock.transferCount + failure;
			const int previousFailures = sFailureCount;
			check_status("self-test transfer fault", mode == 0
				? terra_rt5650_run_speaker_self_test(&codec)
				: terra_rt5650_run_speaker_mixer_bypass_test(&codec), B_ERROR);
			check_true("self-test fault releases ownership",
				!codec.speakerSelfTestActive && mock.acquireDepth == 0
					&& mock.acquireCount == mock.releaseCount && !mock.busProtocolError);
			if (codec.lastSpeakerSelfTestRestoreStatus == B_ERROR) {
				check_true("every restore fault disables playback",
					!codec.playbackEnabled && !codec.initialized
						&& !codec.speakerAmpEnabled);
				check_register("restore fault removes amplifier", &mock, 0x61, 0);
				check_true("restore fault removes diagnostic ASRC supplies",
					(mock.publicRegisters[0x83] & 0x0f00) == 0);
			} else {
				check_register_files_equal("operation fault restores all registers",
					&mock, savedPublic, savedPrivate);
			}
			if (sFailureCount != previousFailures) {
				printf("self-test mode %u fault at transfer %lu\n", mode,
					static_cast<unsigned long>(failure));
			}
		}
		printf("checked %lu self-test transfer faults for %s\n",
			static_cast<unsigned long>(count), mode == 0 ? "normal" : "bypass");
	}
}


static void
test_every_stop_transfer_failure()
{
	for (unsigned route = 0; route < 2; route++) {
		mock_rt5650 baseline = {};
		terra_rt5650_codec codec;
		baseline.jackAbsent = route != 0;
		mock_load_reset_defaults(&baseline);
		terra_rt5650_bind(&codec, &sMockBus, &baseline, 0x1a);
		check_status("shutdown matrix prepare",
			terra_rt5650_prepare_playback(&codec), B_OK);
		const uint32 before = baseline.transferCount;
		check_status("shutdown matrix baseline", terra_rt5650_stop_playback(&codec),
			B_OK);
		const uint32 count = baseline.transferCount - before;
		for (uint32 failure = 1; failure <= count; failure++) {
			mock_rt5650 mock = {};
			mock.jackAbsent = route != 0;
			mock_load_reset_defaults(&mock);
			terra_rt5650_bind(&codec, &sMockBus, &mock, 0x1a);
			check_status("shutdown fault prepare",
				terra_rt5650_prepare_playback(&codec), B_OK);
			mock.failTransferAt = mock.transferCount + failure;
			check_status("shutdown transfer failure",
				terra_rt5650_stop_playback(&codec), B_ERROR);
			check_true("failed shutdown invalidates cached initialization",
				!codec.initialized && !codec.playbackEnabled);
			check_true("shutdown preserves the failing transfer",
				codec.shutdownPending && codec.lastShutdownStatus == B_ERROR
					&& codec.lastShutdownRegister == mock.failedTransferRegister);
			const uint32 stoppedAt = mock.transferCount;
			check_status("restart refuses incomplete shutdown",
				terra_rt5650_prepare_playback(&codec), B_ERROR);
			check_true("blocked restart made no bus access",
				mock.transferCount == stoppedAt);
			/* A second explicit stop must finish cleanup after the bus recovers. */
			check_status("shutdown retry", terra_rt5650_stop_playback(&codec), B_OK);
			check_true("shutdown retry clears pending failure",
				!codec.shutdownPending && codec.lastShutdownStatus == B_OK);
			check_true("shutdown retry clears every owned digital supply",
				(mock.publicRegisters[0x61] & 0x9bc1) == 0
					&& (mock.publicRegisters[0x62] & 0x0e00) == 0);
			check_true("shutdown retry clears combo-jack state",
				!codec.comboJackPrepared && codec.comboJackType == 0
					&& (mock.publicRegisters[0x0a] & 0x0004) == 0);
			check_true("shutdown retry keeps both outputs muted",
				(mock.publicRegisters[0x01] & 0xc0c0) == 0xc0c0
					&& (mock.publicRegisters[0x02] & 0xc0c0) == 0xc0c0);
		}
		printf("checked %lu shutdown transfer faults for %s\n",
			static_cast<unsigned long>(count), route == 0 ? "headphones" : "speakers");
	}
}


/* ------------------------------------------------------------------------- */
/* Program entry                                                             */
/* ------------------------------------------------------------------------- */

/* ------------------------------------------------------------------------- */
/* R93 speaker quarantine and inherited-state fault tests                     */
/* ------------------------------------------------------------------------- */

static void
check_speaker_quiet(const mock_rt5650* mock, const terra_rt5650_codec* codec)
{
	check_true("no class-D power or physical speaker unmute writes",
		mock->speakerPowerUpCount == 0 && mock->speakerUnmuteCount == 0
			&& mock->hapticTriggerCount == 0);
	check_true("physical speaker power is off", (mock->publicRegisters[0x61] & 0x0301) == 0);
	check_true("all physical speaker mutes set", (mock->publicRegisters[0x01] & 0xc0c0) == 0xc0c0);
	check_true("speaker route is never selected", codec->outputRoute != TERRA_RT5650_OUTPUT_SPEAKER);
	check_true("verified speaker shutdown recorded", codec->speakerOffVerified && !codec->speakerAmpEnabled);
	check_true("bus ownership balanced", mock->acquireDepth == 0
		&& mock->acquireCount == mock->releaseCount && !mock->busProtocolError);
}


static void
load_inherited_speaker(mock_rt5650* mock)
{
	mock_load_reset_defaults(mock);
	/* R92 report values with an energized, unmuted speaker and active clocks. */
	mock->publicRegisters[0x01] = 0x0c0c;
	mock->publicRegisters[0x61] = 0x9bc1;
	mock->publicRegisters[0x63] = 0xe81a;
	mock->publicRegisters[0x64] = 0x0204;
	mock->publicRegisters[0x65] = 0x3002;
	mock->publicRegisters[0x66] = 0xc020;
	mock->publicRegisters[0x80] = 0x4000;
	mock->publicRegisters[0x83] = 0x0c00;
	mock->publicRegisters[0xfc] = 0x0200;
}


static void
observe_shutdown_order(mock_rt5650* mock, uint8 reg, uint16 value)
{
	if (reg == 0xfc && (value & 0x0600) == 0) {
		check_true("detector removal follows verified class-D power off",
			(mock->publicRegisters[0x61] & 0x0301) == 0);
	}
	if (reg == 0x00) {
		/* Reset loads channel bits, but never the global class-D enable. */
		check_true("reset cannot energize class D", (mock->publicRegisters[0x61] & 1) == 0);
	}
}


static void
test_speaker_quarantine()
{
	mock_rt5650 mock = {};
	terra_rt5650_codec codec;
	mock.jackAbsent = true;
	mock_load_reset_defaults(&mock);
	terra_rt5650_bind(&codec, &sMockBus, &mock, 0x1a);
	mock_playback_transport transport = { &mock, 0, 0 };
	const terra_rt5650_playback_hooks hooks = {
		&transport, mock_enable_transport_clock, mock_configure_transport_route
	};
	check_status("absent jack rejects PCM", terra_rt5650_prepare_playback(&codec, &hooks), B_NOT_ALLOWED);
	check_true("speaker request never enables transport", transport.calls == 0);
	check_speaker_quiet(&mock, &codec);
	check_private_register("Realtek protection retained", &mock, 0x1c, 0xfd70);
	check_register("Realtek class-D protection retained", &mock, 0xa0, 0xa0e8);
	uint32 transfers = mock.transferCount;
	check_status("haptic speaker test prohibited", terra_rt5650_run_speaker_self_test(&codec), B_NOT_ALLOWED);
	check_status("speaker mixer bypass prohibited", terra_rt5650_run_speaker_mixer_bypass_test(&codec), B_NOT_ALLOWED);
	check_true("prohibited diagnostics perform no bus transfers", mock.transferCount == transfers);
	check_true("rejected playback remains stopped", !codec.playbackEnabled);
	check_status("absent jack restart remains rejected", terra_rt5650_prepare_playback(&codec, &hooks), B_NOT_ALLOWED);
	check_speaker_quiet(&mock, &codec);
}


static void
test_quarantined_headphones()
{
	mock_rt5650 mock = {};
	terra_rt5650_codec codec;
	mock_load_reset_defaults(&mock);
	terra_rt5650_bind(&codec, &sMockBus, &mock, 0x1a);
	check_status("headphones still prepare", terra_rt5650_prepare_playback(&codec), B_OK);
	check_true("headphone route active", codec.playbackEnabled
		&& codec.outputRoute == TERRA_RT5650_OUTPUT_HEADPHONE);
	check_register("headphone gain cap", &mock, 0x02, 0x1111);
	check_true("headphone depop ordering retained", !mock.headphoneUnmutedBeforeDepop
		&& !mock.headphonePowerSetBeforeDepop && !mock.dacPoweredBeforeSupplies);
	check_true("no speaker gain writes", mock.speakerVolumeClockPowerCount == 0);
	check_speaker_quiet(&mock, &codec);
	for (unsigned edge = 0; edge < 4; edge++) {
		mock.jackAbsent = (edge % 2) == 0;
		mock.publicRegisters[0x94] = mock.jackAbsent ? 0x0222 : 0x0202;
		bool changed = false;
		check_status("jack switch", terra_rt5650_update_output(&codec, &changed), B_OK);
		check_true("jack edge reported", changed);
		check_true("unplug selects silence, replug selects headphones",
			codec.outputRoute == (mock.jackAbsent ? TERRA_RT5650_OUTPUT_NONE : TERRA_RT5650_OUTPUT_HEADPHONE));
		if (mock.jackAbsent)
			check_true("unplug mutes headphone output", (mock.publicRegisters[0x02] & 0xc0c0) == 0xc0c0);
		check_speaker_quiet(&mock, &codec);
	}
	check_status("headphone stop", terra_rt5650_stop_playback(&codec), B_OK);
	check_true("headphone amp physically off", (mock.publicRegisters[0x63] & 0x00c0) == 0);
	check_speaker_quiet(&mock, &codec);
	check_status("headphone restart", terra_rt5650_prepare_playback(&codec), B_OK);
	check_status("headphone final stop", terra_rt5650_stop_playback(&codec), B_OK);
}


static void
test_inherited_shutdown_and_faults()
{
	mock_rt5650 baseline = {};
	terra_rt5650_codec codec;
	load_inherited_speaker(&baseline);
	baseline.observeWrite = observe_shutdown_order;
	terra_rt5650_bind(&codec, &sMockBus, &baseline, 0x1a);
	check_true("bind does not claim hardware off", !codec.speakerOffVerified);
	check_status("shutdown ignores zero software playback flags", terra_rt5650_stop_playback(&codec), B_OK);
	check_speaker_quiet(&baseline, &codec);
	for (uint32 failure = 1; failure <= baseline.transferCount; failure++) {
		mock_rt5650 mock = {};
		load_inherited_speaker(&mock);
		mock.observeWrite = observe_shutdown_order;
		mock.failTransferAt = failure;
		terra_rt5650_bind(&codec, &sMockBus, &mock, 0x1a);
		check_status("inherited shutdown failure propagated", terra_rt5650_stop_playback(&codec), B_ERROR);
		check_true("failed shutdown remains pending", codec.shutdownPending);
		uint32 transfers = mock.transferCount;
		check_status("failed shutdown blocks prepare", terra_rt5650_prepare_playback(&codec), B_ERROR);
		check_true("blocked prepare does not touch codec", transfers == mock.transferCount);
		check_true("failed shutdown never resets codec", mock.resetCount == 0);
		check_status("explicit shutdown retry", terra_rt5650_stop_playback(&codec), B_OK);
		check_speaker_quiet(&mock, &codec);
	}
	printf("checked %lu inherited-shutdown transfer faults\n", static_cast<unsigned long>(baseline.transferCount));
	for (unsigned fault = 0; fault < 2; fault++) {
		mock_rt5650 mock = {};
		load_inherited_speaker(&mock);
		mock.failWriteRegister = 0x61;
		mock.failWritePersistent = fault == 0;
		mock.discardWrite = fault == 1;
		terra_rt5650_bind(&codec, &sMockBus, &mock, 0x1a);
		check_status("amp-off failure or readback mismatch", terra_rt5650_stop_playback(&codec),
			fault == 0 ? B_ERROR : B_BAD_DATA);
		check_true("cannot claim failed class-D shutdown", !codec.speakerOffVerified && codec.shutdownPending);
		check_register("clock-loss detector retained", &mock, 0xfc, 0x0200);
		check_register("PLL power retained", &mock, 0x64, 0x0204);
		check_register("PLL source retained", &mock, 0x80, 0x4000);
		check_register("ASRC retained", &mock, 0x83, 0x0c00);
		check_register("analog bias retained", &mock, 0x63, 0xe81a);
		check_true("failed amp-off still mutes speakers", (mock.publicRegisters[0x01] & 0xc0c0) == 0xc0c0);
	}
}


static void
observe_unexpected_power(mock_rt5650* mock, uint8 reg, uint16 value)
{
	if (reg != 0x80 || (value & 0xc000) != 0x4000)
		return;
	/* Simulate state changed outside the driver after the initial quiesce. */
	mock->publicRegisters[0x61] = 0x0301;
	mock->observeWrite = NULL;
}


static void
test_quarantine_write_barrier()
{
	mock_rt5650 mock = {};
	terra_rt5650_codec codec;
	mock_load_reset_defaults(&mock);
	mock.observeWrite = observe_unexpected_power;
	terra_rt5650_bind(&codec, &sMockBus, &mock, 0x1a);
	check_status("unsafe power preservation denied below route layer",
		terra_rt5650_prepare_playback(&codec), B_NOT_ALLOWED);
	check_true("write barrier reports the power register",
		codec.lastPlaybackFailureRegister == 0x61);
	check_true("write barrier cannot report active playback", !codec.playbackEnabled);
	check_speaker_quiet(&mock, &codec);
}


static void
test_quarantine_prepare_faults()
{
	for (unsigned route = 0; route < 2; route++) {
		mock_rt5650 baseline = {};
		baseline.jackAbsent = route != 0;
		mock_load_reset_defaults(&baseline);
		terra_rt5650_codec codec;
		terra_rt5650_bind(&codec, &sMockBus, &baseline, 0x1a);
		check_status("quarantine fault baseline", terra_rt5650_prepare_playback(&codec),
			route == 0 ? B_OK : B_NOT_ALLOWED);
		for (uint32 failure = 1; failure <= baseline.transferCount; failure++) {
			mock_rt5650 mock = {};
			mock.jackAbsent = route != 0;
			mock_load_reset_defaults(&mock);
			mock.failTransferAt = failure;
			terra_rt5650_bind(&codec, &sMockBus, &mock, 0x1a);
			check_true("injected prepare failure cannot succeed", terra_rt5650_prepare_playback(&codec) != B_OK);
			check_true("failed prepare cannot report playback", !codec.playbackEnabled);
			check_true("prepare failure cannot energize speakers", mock.speakerPowerUpCount == 0
				&& mock.speakerUnmuteCount == 0 && mock.hapticTriggerCount == 0);
			check_status("fault cleanup explicit retry", terra_rt5650_stop_playback(&codec), B_OK);
			check_speaker_quiet(&mock, &codec);
		}
		printf("checked %lu quarantined %s preparation faults\n",
			static_cast<unsigned long>(baseline.transferCount), route == 0 ? "headphone" : "speaker");
	}
}


static void
test_quarantine_live_faults()
{
	/* Exercise stop, unplug and replug separately with the production policy. */
	for (unsigned operation = 0; operation < 3; operation++) {
		mock_rt5650 baseline = {};
		terra_rt5650_codec codec;
		mock_load_reset_defaults(&baseline);
		terra_rt5650_bind(&codec, &sMockBus, &baseline, 0x1a);
		check_status("live baseline prepare", terra_rt5650_prepare_playback(&codec), B_OK);
		if (operation == 2) {
			baseline.publicRegisters[0x94] = 0x0222;
			check_status("baseline silent route", terra_rt5650_update_output(&codec, NULL), B_OK);
		}
		baseline.publicRegisters[0x94] = operation == 1 ? 0x0222 : 0x0202;
		uint32 before = baseline.transferCount;
		check_status("live operation baseline", operation == 0
			? terra_rt5650_stop_playback(&codec) : terra_rt5650_update_output(&codec, NULL), B_OK);
		uint32 count = baseline.transferCount - before;
		for (uint32 failure = 1; failure <= count; failure++) {
			mock_rt5650 mock = {};
			mock_load_reset_defaults(&mock);
			terra_rt5650_bind(&codec, &sMockBus, &mock, 0x1a);
			check_status("live fault prepare", terra_rt5650_prepare_playback(&codec), B_OK);
			if (operation == 2) {
				mock.publicRegisters[0x94] = 0x0222;
				check_status("live silent route", terra_rt5650_update_output(&codec, NULL), B_OK);
			}
			mock.publicRegisters[0x94] = operation == 1 ? 0x0222 : 0x0202;
			mock.failTransferAt = mock.transferCount + failure;
			check_status("live transfer fault reported", operation == 0
				? terra_rt5650_stop_playback(&codec) : terra_rt5650_update_output(&codec, NULL), B_ERROR);
			check_status("live failure cleanup", terra_rt5650_stop_playback(&codec), B_OK);
			check_speaker_quiet(&mock, &codec);
			check_true("live failure cleanup powers HP down", (mock.publicRegisters[0x63] & 0x00c0) == 0);
		}
		printf("checked %lu %s transfer faults\n", static_cast<unsigned long>(count),
			operation == 0 ? "headphone-stop" : (operation == 1 ? "unplug" : "replug"));
	}
}


int
main()
{
	if (kTerraRt5650SpeakerQuarantined) {
		test_speaker_quarantine();
		test_quarantined_headphones();
		test_inherited_shutdown_and_faults();
		test_quarantine_prepare_faults();
		test_quarantine_write_barrier();
		test_quarantine_live_faults();
		test_wrong_codec_is_rejected();
		test_failed_reconfirmation_clears_identity();
		printf("R93 quarantine checks: %d failures; R92 speaker-enable scenarios are retired\n", sFailureCount);
		return sFailureCount == 0 ? 0 : 1;
	}
	/* Historical R92 scenarios remain as source evidence, not R93 coverage. */
	test_prepare_and_stop();
	test_speaker_and_live_output_switching();
	test_failed_output_switch_is_not_retried();
	test_wrong_codec_is_rejected();
	test_speaker_volume_failure_releases_clock();
	test_standby_failure_precedes_volume();
	test_prepare_failure_rolls_power_back();
	test_combo_jack_failure_releases_manual_detect();
	test_speaker_self_test_and_restore();
	test_speaker_mixer_bypass_test_and_restore();
	test_speaker_self_test_preserves_asrc_supplies();
	test_speaker_self_test_failure_restores_route();
	test_speaker_self_test_rejects_headphone_route();
	test_jack_mode_fault_does_not_reset_playback();
	test_failed_reconfirmation_clears_identity();
	test_speaker_path_check();
	test_self_test_busy_and_restore_failure();
	test_self_test_keeps_both_failures();
	test_transport_boundaries_and_failures();
	test_every_prepare_transfer_failure();
	test_every_output_switch_transfer_failure();
	test_every_self_test_transfer_failure();
	test_every_stop_transfer_failure();

	if (sFailureCount != 0) {
		printf("%d RT5650 codec checks failed\n", sFailureCount);
		return 1;
	}

	printf("all RT5650 codec checks passed\n");
	return 0;
}

/* end of terra_rt5650_codec_test.cpp */
