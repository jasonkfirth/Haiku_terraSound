#!/usr/bin/env python3
"""
Project: Haiku Terra Sound
File: analyze_haiku_tone.py
Purpose: Measure a bounded room recording around the 440 Hz playback test.
Responsibilities: Check PCM input, measure each channel independently, and
report half-second tone/neighbor bins with an explicit amplitude convention.
This file intentionally does not record audio, play tones, or operate Haiku.
"""

import array
import json
import math
import sys
import wave


def dbfs(amplitude):
    return round(20.0 * math.log10(max(amplitude, 1e-12)), 2)


def tone_amplitude(samples, frequency, rate, window_sum):
    """Goertzel evaluates one DFT bin without a third-party FFT dependency.

    The Hann-window coherent gain gives sinusoidal peak amplitude relative
    to full-scale PCM, not broadband RMS or calibrated sound pressure.
    """
    coefficient = 2.0 * math.cos(2.0 * math.pi * frequency / rate)
    previous = 0.0
    previous_two = 0.0
    for sample in samples:
        current = sample + coefficient * previous - previous_two
        previous_two = previous
        previous = current
    power = (previous * previous + previous_two * previous_two
             - coefficient * previous * previous_two)
    return 2.0 * math.sqrt(max(power, 0.0)) / window_sum


def analyze(path):
    with wave.open(path, "rb") as recording:
        channels = recording.getnchannels()
        rate = recording.getframerate()
        frames = recording.getnframes()
        if (recording.getsampwidth() != 2 or channels not in (1, 2)
                or recording.getcomptype() != "NONE"
                or not 8000 <= rate <= 192000
                or not rate <= frames <= 60 * rate):
            raise ValueError("Expected 1-60 seconds of mono/stereo 16-bit PCM")
        payload = recording.readframes(frames)
        if len(payload) != frames * channels * 2:
            raise ValueError("Truncated PCM recording")

    pcm = array.array("h", payload)
    if sys.byteorder != "little":
        pcm.byteswap()
    block_frames = rate // 2
    window = [0.5 - 0.5 * math.cos(2.0 * math.pi * index / (block_frames - 1))
              for index in range(block_frames)]
    window_sum = sum(window)
    frequencies = (420, 430, 438, 440, 442, 450, 460, 1320, 2200)
    result = {
        "file": path,
        "sample_rate": rate,
        "channels": channels,
        "duration_seconds": round(frames / rate, 6),
        "window_seconds": block_frames / rate,
        "bin_units": "Hann-corrected sinusoidal peak dBFS, not SPL",
        "channel_results": [],
    }
    for channel in range(channels):
        samples = [value / 32768.0 for value in pcm[channel::channels]]
        windows = []
        for start in range(0, frames - block_frames + 1, block_frames):
            block = samples[start:start + block_frames]
            weighted = [sample * weight for sample, weight in zip(block, window, strict=True)]
            bins = {str(frequency): dbfs(tone_amplitude(
                weighted, frequency, rate, window_sum))
                for frequency in frequencies}
            windows.append({
                "start_seconds": start / rate,
                "rms_dbfs": dbfs(math.sqrt(sum(x * x for x in block) / len(block))),
                "bins_dbfs": bins,
            })
        result["channel_results"].append({
            "channel": channel,
            "peak_dbfs": dbfs(max(abs(x) for x in samples)),
            "rms_dbfs": dbfs(math.sqrt(sum(x * x for x in samples) / len(samples))),
            "clipped_samples": sum(abs(x) >= 32767.0 / 32768.0 for x in samples),
            "windows": windows,
        })
    return result


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit("usage: analyze_haiku_tone.py recording.wav")
    print(json.dumps(analyze(sys.argv[1]), indent=2))

# end of analyze_haiku_tone.py
