/*
    Project: Haiku Terra Sound
    File: terra_rt5650_sequence_test.cpp
    Purpose: Compare production speaker transitions with original Linux callbacks.
    Responsibilities: Record actual writes and check bias at volume programming,
        deferred DAC1 unmute, shutdown muting and restart ordering.
    This file intentionally does NOT prove analog gain latching or audible output.
*/

/* Reuse the transport model and kernel delay adapter without duplicating them. */
int terra_codec_regression_main();
#define main terra_codec_regression_main
#include "terra_rt5650_codec_test.cpp"
#undef main

struct sequence_event {
	int phase;
	unsigned reg;
	unsigned value;
	long long time;
};

static sequence_event sEvents[2][2048];
static size_t sEventCount[2];
static int sPhase;

extern "C" int r52_speaker_sequence(int dualDac);
extern "C" void terra_sequence_record(int side, int phase, unsigned reg,
	unsigned value, long long time_us);

extern "C" void
terra_sequence_record(int side, int phase, unsigned reg, unsigned value,
	long long time_us)
{
	if (side < 0 || side > 1 || phase < 0 || phase > 3 || reg > 255
			|| value > 65535 || sEventCount[side] >= 2048) {
		check_true("bounded sequence trace", false);
		return;
	}
	sEvents[side][sEventCount[side]++] = {phase, reg, value, time_us};
}

static void
observe_write(mock_rt5650*, uint8 reg, uint16 value)
{
	terra_sequence_record(1, sPhase, reg, value, sSnoozeTotal);
}

struct sequence_result {
	unsigned gainWrites;
	unsigned gainBias;
	unsigned gainDepop;
	unsigned gainIdleSupplies;
	long long gainSettle;
	long long rcHold;
	unsigned coldDacMute;
	unsigned warmDacMute;
	unsigned stopDacMute;
	unsigned coldAmpEdges;
	unsigned warmAmpEdges;
	unsigned stopAmpEdges;
	unsigned orderedDacUnmutes;
	bool gainClocked;
	bool physicalMutesAtAmpEdges;
	unsigned coldDacPower;
	unsigned warmDacPower;
	unsigned coldMixerInputs;
	bool extraDacOrdered;
};

static sequence_result
analyze_sequence(int side)
{
	unsigned registers[256] = {};
	sequence_result result = {};
	long long depopTime = -1;
	long long gainTime = -1;
	result.gainClocked = true;
	result.physicalMutesAtAmpEdges = true;
	result.extraDacOrdered = true;
	for (size_t index = 0; index < sEventCount[side]; index++) {
		const sequence_event& event = sEvents[side][index];
		unsigned previous = registers[event.reg];
		registers[event.reg] = event.value;
		if (event.reg == 0x8f && event.value == 0x1140)
			depopTime = event.time;
		if (event.phase == 0)
			continue;
		if (event.reg == 0x61 && ((previous ^ event.value) & 0x00c0) != 0) {
			/* Both directions change DAC2 only while the speaker amp is off.
			   Supplies must already exist before the added DACs power up. */
			result.extraDacOrdered = result.extraDacOrdered && (event.value & 1) == 0;
			if ((event.value & 0x00c0) != 0) {
				result.extraDacOrdered = result.extraDacOrdered
					&& (registers[0x62] & 0x0800) != 0
					&& (registers[0x83] & 0x0c00) == 0x0c00
					&& (registers[0x2d] & 3) == 0;
			}
		}
		if (event.reg == 0x01 && ((previous ^ event.value) & 0x3f3f) != 0) {
			result.gainWrites++;
			result.gainBias = registers[0x63] & 0xe818;
			result.gainDepop = registers[0x8f];
			result.gainIdleSupplies = (registers[0x64] & 0x0004) | (registers[0x65] & 0x0002);
			result.gainSettle = depopTime >= 0 ? event.time - depopTime : -1;
			result.gainClocked = result.gainClocked && (registers[0x93] & 0x10) != 0;
			gainTime = event.time;
		}
		if (event.reg == 0x93 && (previous & 0x10) != 0
				&& (event.value & 0x10) == 0 && gainTime >= 0) {
			result.rcHold = event.time - gainTime;
			gainTime = -1;
		}
		if (event.reg == 0x61 && ((previous ^ event.value) & 1) != 0) {
			result.physicalMutesAtAmpEdges = result.physicalMutesAtAmpEdges
				&& (registers[0x01] & 0x8080) == 0x8080;
			if ((event.value & 1) != 0 && event.phase == 1) {
				result.coldAmpEdges++;
				result.coldDacMute = registers[0x29] & 0x4040;
				result.coldDacPower = event.value & 0x18c0;
				result.coldMixerInputs = (registers[0x46] | registers[0x47]) & 6;
			} else if ((event.value & 1) != 0 && event.phase == 3) {
				result.warmAmpEdges++;
				result.warmDacMute = registers[0x29] & 0x4040;
				result.warmDacPower = event.value & 0x18c0;
			} else if ((event.value & 1) == 0 && event.phase == 2) {
				result.stopAmpEdges++;
				result.stopDacMute = registers[0x29] & 0x4040;
			}
		}
		if (event.reg == 0x29 && (previous & 0x4040) == 0x4040
				&& (event.value & 0x4040) == 0) {
			if ((registers[0x61] & 0x0301) == 0x0301
					&& (registers[0xfc] & 0x0600) == 0x0200
					&& (registers[0x01] & 0x8080) == 0) {
				result.orderedDacUnmutes++;
			}
		}
	}
	return result;
}

int
main()
{
	check_true("original Linux DAC1 sequence executes", r52_speaker_sequence(0) == 0);
	sequence_result singleDac = analyze_sequence(0);
	check_true("original Terra route has only DAC1 powered",
		singleDac.coldDacPower == 0x1800 && singleDac.warmDacPower == 0x1800
			&& singleDac.coldMixerInputs == 4);
	sEventCount[0] = 0;
	check_true("Linux dual-DAC speaker sequence executes", r52_speaker_sequence(1) == 0);
	if (kTerraRt5650SpeakerQuarantined) {
		check_true("Linux reference enables class D", analyze_sequence(0).coldAmpEdges == 1);
		test_speaker_quarantine();
		printf("R52 reference executes; R93 deliberately rejects speaker playback. "
			"Speaker sequence equivalence is NOT claimed.\n");
		return sFailureCount == 0 ? 0 : 1;
	}
	mock_rt5650 mock = {};
	terra_rt5650_codec codec;
	mock_load_reset_defaults(&mock);
	mock.jackAbsent = true;
	for (unsigned reg = 0; reg < 256; reg++)
		terra_sequence_record(1, 0, reg, mock.publicRegisters[reg], 0);
	mock.observeWrite = observe_write;
	terra_rt5650_bind(&codec, &sMockBus, &mock, 0x1a);
	sSnoozeTotal = 0;
	sPhase = 1;
	check_true("speaker cold prepare", terra_rt5650_prepare_playback(&codec, NULL) == B_OK);
	sPhase = 2;
	check_true("speaker shutdown", terra_rt5650_stop_playback(&codec) == B_OK);
	sPhase = 3;
	check_true("speaker restart", terra_rt5650_prepare_playback(&codec, NULL) == B_OK);

	sequence_result reference = analyze_sequence(0);
	sequence_result haiku = analyze_sequence(1);
	check_true("both dual-DAC traces power both pairs before the amplifier",
		reference.coldDacPower == 0x18c0 && reference.warmDacPower == 0x18c0
			&& haiku.coldDacPower == reference.coldDacPower
			&& haiku.warmDacPower == reference.warmDacPower
			&& reference.coldMixerInputs == 0 && haiku.coldMixerInputs == 0
			&& reference.extraDacOrdered && haiku.extraDacOrdered);
	printf("Gain-write bias: Linux=%04x Haiku=%04x; depop=%04x/%04x; settle=%lld/%lld us\n",
		reference.gainBias, haiku.gainBias, reference.gainDepop, haiku.gainDepop,
		reference.gainSettle, haiku.gainSettle);
	printf("DAC1 mutes at cold/stop/restart class-D edges: Linux=%04x/%04x/%04x"
		" Haiku=%04x/%04x/%04x\n", reference.coldDacMute, reference.stopDacMute,
		reference.warmDacMute, haiku.coldDacMute, haiku.stopDacMute, haiku.warmDacMute);
	printf("JD/LDO supply masks at gain write: Linux=%04x Haiku=%04x\n",
		reference.gainIdleSupplies, haiku.gainIdleSupplies);
	check_true("both traces contain cold, stop and restart amplifier transitions",
		reference.coldAmpEdges == 1 && reference.stopAmpEdges == 1 && reference.warmAmpEdges == 1
			&& haiku.coldAmpEdges == 1 && haiku.stopAmpEdges == 1 && haiku.warmAmpEdges == 1);
	check_true("original Linux gain write follows STANDBY bias and depop",
		reference.gainWrites == 1 && reference.gainBias == 0xe818 && reference.gainDepop == 0x1140
			&& reference.gainSettle >= 40000 && reference.gainIdleSupplies == 0x0006);
	check_true("production gain write follows Linux STANDBY prerequisite",
		haiku.gainWrites == 1 && haiku.gainBias == reference.gainBias
			&& haiku.gainDepop == reference.gainDepop && haiku.gainSettle >= 40000
			&& haiku.gainIdleSupplies == reference.gainIdleSupplies);
	check_true("speaker gain retains the original 200 ms RC clock guard",
		reference.gainClocked && haiku.gainClocked && reference.rcHold == 200000
			&& haiku.rcHold == reference.rcHold);
	check_true("both implementations retain physical mutes at class-D edges",
		reference.physicalMutesAtAmpEdges && haiku.physicalMutesAtAmpEdges);
	/* Cold reset can leave DAC1 open without an actual Linux register write.
	   Shutdown and restart establish the unambiguous deferred-control case. */
	check_true("Linux cold reset does not imply a physical DAC1 mute write",
		reference.coldDacMute == 0 && reference.orderedDacUnmutes == 1);
	check_true("production mutes DAC1 before amplifier shutdown like Linux",
		reference.stopDacMute == 0x4040 && haiku.stopDacMute == reference.stopDacMute);
	check_true("production retains DAC1 mute through restart amplifier setup",
		reference.warmDacMute == 0x4040 && haiku.warmDacMute == reference.warmDacMute
			&& haiku.orderedDacUnmutes == 2);
	printf("Speaker sequence comparison: %s (%u Linux records, %u Haiku records)\n",
		sFailureCount == 0 ? "PASS" : "FAIL", static_cast<unsigned>(sEventCount[0]),
		static_cast<unsigned>(sEventCount[1]));
	return sFailureCount == 0 ? 0 : 1;
}

/* end of terra_rt5650_sequence_test.cpp */
