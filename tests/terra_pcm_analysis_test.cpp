/*
    Project: Haiku Terra Sound
    File: terra_pcm_analysis_test.cpp
    Purpose: Verify level measurements used to diagnose silent playback.
    Responsibilities: Exercise signed PCM, channel layout, and bounded inputs.
    This file intentionally does NOT model the DSP or codec.
*/

#include <cstdio>
#include <cstdlib>
#include "TerraPcmAnalysis.h"

static void
require(bool condition)
{
	if (!condition) {
		std::puts("PCM level check failed");
		std::exit(1);
	}
}

int
main()
{
	terra_pcm_levels levels;
	/* Deliberately unaligned: left alternates full scale, right stays at 1. */
	const uint8_t samples[] = {0, 0x00, 0x80, 1, 0, 0xff, 0x7f, 1, 0};
	require(terra_measure_stereo_s16le(samples + 1, 2, &levels));
	require(levels.frames == 2 && levels.channel[0].peak == 32768
		&& levels.channel[0].meanSquare == 1073709056
		&& levels.channel[0].fullScaleSamples == 2
		&& levels.channel[0].nonzeroSamples == 2);
	require(levels.channel[1].peak == 1 && levels.channel[1].mean == 1
		&& levels.channel[1].meanSquare == 1
		&& levels.channel[1].fullScaleSamples == 0);

	uint8_t period[4096 * 4] = {};
	require(terra_measure_stereo_s16le(period, 4096, &levels));
	require(levels.frames == 4096 && levels.channel[0].peak == 0
		&& levels.channel[1].meanSquare == 0);
	/* Exhaust the signed 16-bit domain in both channel positions. */
	for (uint32_t base = 0; base < 65536; base += 4096) {
		for (uint32_t frame = 0; frame < 4096; frame++) {
			uint32_t raw = base + frame;
			period[frame * 4] = period[frame * 4 + 2]
				= static_cast<uint8_t>(raw & 255);
			period[frame * 4 + 1] = period[frame * 4 + 3]
				= static_cast<uint8_t>(raw >> 8);
		}
		require(terra_measure_stereo_s16le(period, 4096, &levels));
		require(levels.channel[0].meanSquare == levels.channel[1].meanSquare
			&& levels.channel[0].peak == levels.channel[1].peak);
		const int32_t first = base >= 32768
			? static_cast<int32_t>(base) - 65536 : static_cast<int32_t>(base);
		const int64_t last = first + 4095;
		const int64_t count = 4096;
		const int64_t sumSquares = count * first * first
			+ first * count * (count - 1)
			+ count * (count - 1) * (2 * count - 1) / 6;
		require(levels.channel[0].mean == (first + last) / 2);
		require(levels.channel[0].meanSquare
			== static_cast<uint32_t>(sumSquares / count));
	}
	require(!terra_measure_stereo_s16le(period, 4097, &levels));
	require(levels.frames == 0);
	require(!terra_measure_stereo_s16le(NULL, 1, &levels));
	require(!terra_measure_stereo_s16le(period, 0, &levels));
	require(!terra_measure_stereo_s16le(period, 1, NULL));
	std::puts("all PCM level checks passed");
	return 0;
}

/* end of terra_pcm_analysis_test.cpp */
