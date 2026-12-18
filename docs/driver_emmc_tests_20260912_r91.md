<!--
    Project: Haiku Terra Sound
    File: driver_emmc_tests_20260912_r91.md
    Purpose: Preserve bounded eMMC playback and stream-ownership test results.
    Responsibilities: Distinguish acoustic output, transport, and observer effects.
    This record does not claim a speaker fix or full playback qualification.
-->

# R91 eMMC tests, September 12, 2026

Headphone output is confirmed on the actual Beta 6 eMMC boot. The speaker
recording still contains no test tone. A separate problem was isolated:
reading the full diagnostic report during playback disrupts the waveform.
No installed driver, firmware image, mixer setting or OS package was changed.

## Preconditions

The user authorized further tests. The retained Telnet session confirmed
`haiku64-fbc`, `/boot` on `/dev/disk/mmc/0/2`, Beta 6 hrev59866+79, R91, and
successful automatic firmware loading. Before testing, no stream was running.
The installed tone helper matched SHA-256
`fda14394cafa17c24433384d3a79e3ded30487b5b544545730d223c4200df33e`.

Each tone used normal Media Kit, `--seconds 3`, quiet amplitude 6144 and
player volume 0.35, under a twelve-second timeout. No manual firmware load,
raw I2C write, codec-local tone, media-server restart or reboot was performed.

## Tests

| Test | Result |
| --- | --- |
| Initial speaker tone | Producer passed, nonzero PCM and hardware exchanges; no coherent 440 Hz room signal |
| Non-owner force-stop | Rejected with `B_NOT_ALLOWED`; Media Kit's stream continued |
| Headphone tone after jack insertion | Clear 440 Hz output; transient during full status read |
| Headphone repeat after cable confirmation | Clear 440 Hz output; transient repeated at the status read |
| Headphone repeat without in-tone report | Stable 440 Hz output in the inspected steady-state windows |

All four tone processes returned zero, with 600 callbacks, 144000 frames,
`format_error=no` and `TERRA_BOUNDED_TONE_COMPLETE`.

### Speaker baseline

The initial report had jack absent, value `0x0222`, speakers active and
headphones stopped. Codec setup and speaker register checks passed. SST
runtime reached five in 440859 us. The in-tone snapshot showed 216 hardware
exchanges, one startup software exchange, zero fallback, zero underruns and
zero unknown interrupts. Both supplied PCM channels had peak 3447 and 240
nonzero frames, with no full-scale samples.

The 13.984979-second room recording contains no sustained test fundamental
or harmonic pattern during the requested tone. Later room transients are not
the test signal. This reproduces the USB speaker result under the eMMC kernel.

### Playback ownership boundary

The existing `terra_multi_audio_force_stop.cpp` was read, uploaded and built
natively with strict warnings. Its source SHA-256 is
`f8c9653cded89a63a01affe570836e28e6a7cd5caff6d066f44b37e0d18de565`.
The temporary diagnostic stayed in the test directory, not the installed bin
directory. No maintained source was changed.

One independent write-only open attempted `B_MULTI_BUFFER_FORCE_STOP`.
The ioctl returned `0x8000000f` (`B_NOT_ALLOWED`) and close returned zero.
The helper's process exit one is the expected negative-test result, not an
unexpected failure. Stream allocation/running state remained true; hardware
exchanges advanced from 19710 to 19822 with no underruns or fallback.
This tests non-owner rejection and close, not playback-owner close/reopen.

### Headphone output

The jack worker detected insertion, classified a headphone, and switched
outputs successfully: headphone active, speaker stopped, one transition,
no reset recovery or switch error. The user then confirmed connecting the
headphone output to this PC's microphone input and requested a repeat.

The Realtek capture endpoint was the same one used for the room microphone.
The earlier `headphone-room.wav` filename is historical naming: it already
contains a strong electrical tone and was captured around the cable change.
`headphone-confirm.wav` is the explicit repeat after that confirmation.

Both recordings contain the expected fundamental and odd harmonics. In
steady-state half-second windows the fundamental is -38.51/-38.42 dBFS in
the two PC capture channels; the third harmonic is -48.05/-47.97 dBFS.
No capture clips. These are microphone ADC levels, not speaker SPL or a
measurement of absolute headphone voltage. An identical-channel tone through
this cable does not establish independent left/right stereo routing.

The repeat in-tone report had 49703 hardware exchanges, one startup software
exchange, no fallback, underruns or unknown messages, and PCM peaks 3447.
This current positive control confirms the shared SST/serial/DAC playback
path can produce analog output on R91. It does not prove every shared control
is correct after switching back to speakers.

## Full diagnostic reads interfere with playback

Both headphone captures made with a report read have a localized disturbance
in the 2.5-second analysis window. That coincides with the command which waits
1.5 seconds after tone launch and reads the full driver report. The capture
starts approximately one second before the tone command.

At that window, the confirmation recording's 440 Hz bin falls from -38.51 to
-53.56 dBFS in channel zero, while the 450 Hz bin rises to -41.08 dBFS. The
ordinary steady-state bins return afterwards. No hardware underrun counter
increments, so those counters alone cannot qualify playback continuity.

One final three-second recording omitted all in-tone device-report reads.
Its complete interior half-second windows retain the fundamental at
-38.51/-38.42 dBFS, including 2.5 seconds. The third harmonic stays at
-48.05/-47.97 dBFS. No clipping or equivalent disturbance appears in those
windows. This is a bounded A/B observation, not a long-duration glitch test.

A timed full read after the tone took 334 ms wall time, 47 ms user time and
244 ms system time. Source inspection explains a mechanism:

- `TerraSound.cpp:6204` takes `sSstOperationSemaphore` in the report reader.
- `build_report()` calls the synchronous codec register snapshot while that
  semaphore remains held (`TerraSound.cpp:1390`).
- `terra_multi_buffer_exchange()` takes the same semaphore at line 6854.
- The report is rebuilt on subsequent reads, including the eventual EOF
  check. Its nonblocking acquisition of the codec semaphore only avoids
  waiting to enter; it does not make the register transfers nonblocking.

The PCM ring covers only four five-millisecond periods. Holding up its
producer during slow register inspection can therefore replay stale data
while DSP DMA still advances. The exact per-call lock duration was not
instrumented, but the source and A/B captures identify the full report as an
intrusive observer. Further acoustic continuity tests should omit that read.
A future correction should separate cached register diagnostics from the
short critical section used for playback state. No such code change was
implemented or deployed in this testing pass.

This observer effect cannot explain the persistent speaker silence by itself:
the speaker tests are silent outside the brief report interval too.

## Final state and evidence

The system remained responsive on eMMC, uptime eleven minutes at 13:01:41.
Free RAM was 1947234304 bytes, needed memory zero, and all 2089263104 swap
bytes free. Final PCM was silence. No panic, assertion or page-fault entry
appeared in the inspected final 24 KiB syslog tail. No recorder or tone helper
was intentionally left running. The headphone cable remained connected.

Local evidence: `out/playback-evidence/20260912_r91_emmc`.
Remote directory: `/boot/home/terra_audio_tests_20260912_r91`.

The verified report/source/helper archive is
`/boot/home/terra_audio_tests_20260912_r91_evidence.tar.gz`, SHA-256
`f1eb3bcd382e4310aa55a66de2e4976614ffb8e4987b53f0c453696c1555d226`.
The first archive attempt inside the source directory warned that the directory
changed during creation; that attempt is retained remotely but excluded from
the successful, independently verified archive outside the directory.

| Recording | SHA-256 |
| --- | --- |
| `speaker-room.wav` | `3a6c8921a7d6bf60909585e851932ba3583ab3d9c44763c0eba33bb61e1e06b4` |
| `headphone-room.wav` | `2cb7bb917cfc36fba6f4f8a1c6b9a0b838968b169705c638e7a1b3b31dd350f7` |
| `headphone-confirm.wav` | `c9db770e231221c6f9c5d32448d265a66e71390f5c756ced329772dbca965359` |
| `headphone-no-poll.wav` | `234feb560ce49f00f83a4bbd82453bc89816668c343702b70d5c04621ce05ada` |

Each recording has its capture stdout/stderr alongside it. The spectral
measurements are reproducible with `scripts/analyze_haiku_tone.py`.

<!-- end of driver_emmc_tests_20260912_r91.md -->
