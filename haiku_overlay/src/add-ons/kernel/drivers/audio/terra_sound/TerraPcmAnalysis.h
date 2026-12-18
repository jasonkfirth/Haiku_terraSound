/*
    Project: Haiku Terra Sound
    File: TerraPcmAnalysis.h
    Purpose: Measure the PCM supplied to the SST playback ring.
    Responsibilities: Decode stereo S16_LE and report bounded integer levels.
    This file intentionally does NOT contain DMA, gain control, or audio output.
*/

#ifndef TERRA_PCM_ANALYSIS_H
#define TERRA_PCM_ANALYSIS_H

#include <stddef.h>
#include <stdint.h>

struct terra_pcm_channel_level {
	uint32_t peak;
	uint32_t meanSquare;
	int32_t mean;
	uint32_t nonzeroSamples;
	uint32_t fullScaleSamples;
};

struct terra_pcm_levels {
	uint32_t frames;
	terra_pcm_channel_level channel[2];
};

/*
    Each frame is four bytes: left low/high, then right low/high. Decode bytes
    explicitly so unaligned addresses and host byte order cannot change the
    measurement. No floating point is used in the kernel. RMS in dBFS can be
    calculated off-target as 10 * log10(meanSquare / 1073741824.0).

    The caller owns the buffer lifetime and supplies a completed period.
    This is an observation of user-provided PCM, not an atomic DMA snapshot
    or proof that the DSP consumed these samples. The frame bound limits work
    in the exchange thread and keeps every accumulator comfortably in range.
*/
static inline bool
terra_measure_stereo_s16le(const void* buffer, size_t frames,
	terra_pcm_levels* levels)
{
	const size_t kMaxFrames = 4096;
	int64_t sums[2] = {};
	uint64_t squares[2] = {};

	if (levels == NULL)
		return false;
	*levels = {};
	if (buffer == NULL || frames == 0 || frames > kMaxFrames)
		return false;

	const uint8_t* bytes = static_cast<const uint8_t*>(buffer);
	for (size_t frame = 0; frame < frames; frame++) {
		for (size_t channel = 0; channel < 2; channel++) {
			const size_t offset = frame * 4 + channel * 2;
			const int32_t raw = bytes[offset]
				| (static_cast<int32_t>(bytes[offset + 1]) << 8);
			const int32_t sample = raw >= 32768 ? raw - 65536 : raw;
			const uint32_t magnitude = static_cast<uint32_t>(
				sample < 0 ? -sample : sample);
			terra_pcm_channel_level& level = levels->channel[channel];
			if (magnitude > level.peak)
				level.peak = magnitude;
			if (sample != 0)
				level.nonzeroSamples++;
			if (sample == -32768 || sample == 32767)
				level.fullScaleSamples++;
			sums[channel] += sample;
			squares[channel] += static_cast<uint64_t>(sample * sample);
		}
	}
	levels->frames = static_cast<uint32_t>(frames);
	for (size_t channel = 0; channel < 2; channel++) {
		levels->channel[channel].mean = static_cast<int32_t>(
			sums[channel] / static_cast<int64_t>(frames));
		levels->channel[channel].meanSquare = static_cast<uint32_t>(
			squares[channel] / frames);
	}
	return true;
}

#endif

/* end of TerraPcmAnalysis.h */
