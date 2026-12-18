/*
    Project: Haiku Terra Sound
    --------------------------

    File: terra_media_tone_test.cpp

    Purpose:

        Run one short playback request through Haiku's normal Media Kit path.

    Responsibilities:

        - request 48 kHz stereo signed 16-bit playback
        - generate a bounded square wave or linear triangle-wave sweep
        - keep all real-time waveform generation in fixed-point arithmetic
        - offer louder loopback and half-amplitude routing-test levels
        - accept a bounded one-to-fifteen-second diagnostic duration
        - stop after the selected duration and report callback activity

    This file intentionally does NOT contain:

        - direct multi_audio ioctls
        - Intel SST firmware or MMIO access
        - codec register access
        - unbounded playback or retry loops
*/


#include <Application.h>
#include <MediaDefs.h>
#include <OS.h>
#include <SoundPlayer.h>
#include <SupportDefs.h>

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>


/* ------------------------------------------------------------------------- */
/* Bounded tone generator                                                    */
/* ------------------------------------------------------------------------- */

#define TERRA_TEST_SAMPLE_RATE 48000.0f
#define TERRA_TEST_CHANNEL_COUNT 2U
#define TERRA_TEST_TONE_HZ 440U
#define TERRA_TEST_SWEEP_START_HZ 250U
#define TERRA_TEST_SWEEP_END_HZ 5000U
#define TERRA_TEST_QUIET_AMPLITUDE 0x1800
#define TERRA_TEST_LOUD_AMPLITUDE 0x4000
#define TERRA_TEST_QUIET_VOLUME 0.35f
#define TERRA_TEST_LOUD_VOLUME 1.0f
#define TERRA_TEST_DEFAULT_DURATION_SECONDS 1U
#define TERRA_TEST_MAX_DURATION_SECONDS 15U
#define TERRA_TEST_US_PER_SECOND 1000000U
#define TERRA_TEST_BUFFER_BYTES 960U

struct tone_state {
	uint32 phase;
	uint32 phaseIncrement;
	uint32 phaseIncrementDelta;
	uint32 callbackCount;
	uint64 frameCount;
	uint64 sweepFramesRemaining;
	int16 amplitude;
	bool formatError;
	bool sweep;
};


static int16
next_sweep_sample(tone_state* state)
{
	uint32 position = state->phase >> 16;
	int32 triangle;
	int32 scaled;

	/*
		The upper sixteen phase bits describe one complete triangle cycle.
		The intermediate value remains within signed 16-bit magnitude, and
		the scaling product remains within signed 32-bit range.
	*/
	if (position < 32768U)
		triangle = static_cast<int32>(position) * 2 - 32767;
	else
		triangle = 98303 - static_cast<int32>(position) * 2;

	scaled = triangle * state->amplitude / 32767;
	state->phase += state->phaseIncrement;

	if (state->sweepFramesRemaining > 0) {
		state->sweepFramesRemaining--;
		if (state->sweepFramesRemaining > 0) {
			state->phaseIncrement += state->phaseIncrementDelta;
		}
	}

	return static_cast<int16>(scaled);
}


static void
fill_tone(void* cookie, void* buffer, size_t size,
	const media_raw_audio_format& format)
{
	tone_state* state = static_cast<tone_state*>(cookie);
	uint8* bytes = static_cast<uint8*>(buffer);
	size_t frameBytes = sizeof(int16) * TERRA_TEST_CHANNEL_COUNT;
	size_t frames;

	if (state == NULL || buffer == NULL)
		return;

	if (format.format != media_raw_audio_format::B_AUDIO_SHORT
			|| format.channel_count != TERRA_TEST_CHANNEL_COUNT
			|| size % frameBytes != 0) {
		memset(buffer, 0, size);
		state->formatError = true;
		return;
	}

	frames = size / frameBytes;
	for (size_t frame = 0; frame < frames; frame++) {
		int16 sample;
		size_t offset = frame * frameBytes;

		if (state->sweep) {
			sample = next_sweep_sample(state);
		} else {
			sample = state->phase < 24000U
				? state->amplitude : static_cast<int16>(-state->amplitude);
		}

		memcpy(bytes + offset, &sample, sizeof(sample));
		memcpy(bytes + offset + sizeof(sample), &sample, sizeof(sample));

		if (!state->sweep) {
			state->phase += TERRA_TEST_TONE_HZ;
			if (state->phase >= 48000U)
				state->phase -= 48000U;
		}
	}

	state->callbackCount++;
	state->frameCount += static_cast<uint64>(frames);
}


/* ------------------------------------------------------------------------- */
/* Program entry                                                             */
/* ------------------------------------------------------------------------- */

static void
print_usage(const char* program)
{
	fprintf(stderr,
		"usage: %s [--loud] [--half-amplitude] [--sweep] [--seconds 1..15]\n", program);
}


static bool
parse_duration_seconds(const char* text, uint32* durationSeconds)
{
	char* end;
	unsigned long value;

	if (text == NULL || durationSeconds == NULL || text[0] == '\0')
		return false;

	errno = 0;
	end = NULL;
	value = strtoul(text, &end, 10);
	if (errno != 0 || end == text || *end != '\0'
			|| value < 1 || value > TERRA_TEST_MAX_DURATION_SECONDS) {
		return false;
	}

	*durationSeconds = static_cast<uint32>(value);
	return true;
}


int
main(int argc, char** argv)
{
	setvbuf(stdout, NULL, _IONBF, 0);
	setvbuf(stderr, NULL, _IONBF, 0);

	printf("TERRA_TONE_PROCESS_BEGIN\n");
	BApplication application("application/x-vnd.Terra-media-tone-test");
	printf("TERRA_TONE_APPLICATION_READY\n");
	media_raw_audio_format format = media_raw_audio_format::wildcard;
	tone_state state = {};
	float playerVolume = TERRA_TEST_QUIET_VOLUME;
	const char* levelName = "quiet";
	const char* signalName = "440-hz-square";
	uint32 durationSeconds = TERRA_TEST_DEFAULT_DURATION_SECONDS;
	bool halfAmplitude = false;

	state.amplitude = TERRA_TEST_QUIET_AMPLITUDE;
	for (int index = 1; index < argc; index++) {
		if (strcmp(argv[index], "--half-amplitude") == 0) {
			halfAmplitude = true;
			continue;
		}
		if (strcmp(argv[index], "--loud") == 0) {
			state.amplitude = TERRA_TEST_LOUD_AMPLITUDE;
			playerVolume = TERRA_TEST_LOUD_VOLUME;
			levelName = "loud";
			continue;
		}

		if (strcmp(argv[index], "--sweep") == 0) {
			state.sweep = true;
			signalName = "250-to-5000-hz-linear-triangle-sweep";
			continue;
		}

		if (strcmp(argv[index], "--seconds") == 0 && index + 1 < argc) {
			index++;
			if (parse_duration_seconds(argv[index], &durationSeconds))
				continue;
		}

		print_usage(argv[0]);
		return 1;
	}

	/* Apply once after parsing, independent of option order. Two identical
	   analog DAC contributions can sum; halve the source for that comparison. */
	if (halfAmplitude)
		state.amplitude = static_cast<int16>(state.amplitude / 2);
	format.frame_rate = TERRA_TEST_SAMPLE_RATE;
	format.channel_count = TERRA_TEST_CHANNEL_COUNT;
	format.format = media_raw_audio_format::B_AUDIO_SHORT;
	format.byte_order = B_MEDIA_HOST_ENDIAN;
	format.buffer_size = TERRA_TEST_BUFFER_BYTES;

	if (state.sweep) {
		uint64 sweepFrames
			= static_cast<uint64>(durationSeconds) * 48000U;
		uint64 startIncrement
			= (static_cast<uint64>(TERRA_TEST_SWEEP_START_HZ) << 32)
				/ 48000U;
		uint64 endIncrement
			= (static_cast<uint64>(TERRA_TEST_SWEEP_END_HZ) << 32)
				/ 48000U;

		state.phaseIncrement = static_cast<uint32>(startIncrement);
		state.phaseIncrementDelta = static_cast<uint32>(
			(endIncrement - startIncrement) / sweepFrames);
		state.sweepFramesRemaining = sweepFrames;
	}

	printf("TERRA_TONE_PLAYER_CONSTRUCT_BEGIN\n");
	BSoundPlayer player(&format, "Terra bounded tone", fill_tone, nullptr,
		&state);
	printf("TERRA_TONE_PLAYER_CONSTRUCT_COMPLETE\n");
	status_t status = player.InitCheck();
	if (status != B_OK) {
		fprintf(stderr, "tone player initialization failed: 0x%08" B_PRIx32
			"\n", static_cast<uint32>(status));
		return 1;
	}

	printf("TERRA_TONE_PLAYER_START_BEGIN\n");
	status = player.Start();
	if (status != B_OK) {
		fprintf(stderr, "tone player start failed: 0x%08" B_PRIx32 "\n",
			static_cast<uint32>(status));
		return 1;
	}
	printf("TERRA_TONE_PLAYER_START_COMPLETE\n");

	printf("TERRA_TONE_STARTED performance_time=%" B_PRId64
		" latency=%" B_PRId64 " level=%s amplitude=%" B_PRId16
		" player_volume=%.2f duration_seconds=%" B_PRIu32
		" signal=%s\n",
		player.PerformanceTime(), player.Latency(), levelName, state.amplitude,
		playerVolume, durationSeconds, signalName);
	player.SetVolume(playerVolume);
	player.SetHasData(true);
	snooze(static_cast<bigtime_t>(durationSeconds)
		* TERRA_TEST_US_PER_SECOND);
	player.SetHasData(false);
	printf("TERRA_TONE_DATA_DISABLED\n");
	player.Stop(true, true);
	printf("TERRA_TONE_STOPPED\n");

	printf("tone callbacks=%" B_PRIu32 " frames=%" B_PRIu64
		" format_error=%s\n", state.callbackCount, state.frameCount,
		state.formatError ? "yes" : "no");

	if (state.formatError || state.callbackCount == 0 || state.frameCount == 0)
		return 1;

	printf("TERRA_BOUNDED_TONE_COMPLETE\n");
	return 0;
}

/* end of terra_media_tone_test.cpp */
