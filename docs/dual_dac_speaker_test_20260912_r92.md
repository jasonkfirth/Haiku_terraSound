<!--
Project: Haiku Terra Sound
File: dual_dac_speaker_test_20260912_r92.md
Purpose: Record the bounded ALSA dual-DAC routing experiment and its rollback.
Responsibilities: Separate source checks, register evidence and acoustic limits.
This file does not claim complete Linux equivalence or working speakers.
-->

# R92 dual-DAC speaker experiment, 2026-09-12

## Result and current deployment

R92 was implemented, built natively, installed on eMMC and tested once through
Media Kit. It booted and completed the three-second tone without a crash.
Both analog DAC pairs were powered and connected to the speaker mixers, as
intended. The PC recording contains no sustained 440 Hz tone. The room-mic
configuration and a listening result were not confirmed during this pass, so
this is not a conclusive acoustic failure measurement, nor a speaker fix.

R91 was restored from its verified backup and a second controlled reboot
confirmed its loaded build tag and the eMMC root device. R92 source remains
in the working tree and its artifacts remain in the test stage. **Do not treat
R92 as an acoustically qualified release or blindly deploy the current tree.**
The experimental summed-DAC route was not left as the installed driver.

The USB installation, SST owner, firmware and installed diagnostic helpers
were not replaced. No hardware EQ, haptic test, raw MMIO probe, firmware-copy
experiment or browser/OS change was performed. Firmware loaded normally at
boot through the existing autoload path.

## Source change

The lead comes from [the ALSA configuration research](alsa_config_research_20260912.md).
GalliumOS and current chtrt5650 UCM enable DAC1 and DAC2 in both speaker mixers;
Terra's older R52 UCM enables only DAC1. Neither configuration alone establishes
which difference is necessary on this board.

`TerraRt5650Codec.cpp` now implements the candidate as follows:

- Mute both speaker output layers before changing the added route.
- Select Stereo DAC Mixer on RT5650's analog A DAC2 mux, register 0x2d bits 1:0.
  This is not the separate digital DAC L2/R2 mux selecting IF2 or mono inputs.
- Connect DAC1 and DAC2 in both speaker mixers: 0x46/0x47 become 0x0038 rather
  than 0x003c. Power both analog DAC2 channels using 0x61 mask 0x00c0.
- Retain the existing stereo DAC filter, ASRC and serial clock path. No mono
  filter or mono ASRC is needed for this selected RT5650 stereo source.
- Keep the existing class-D power, detector-clock and final unmute sequence.
- On a headphone switch or shutdown, mute/stop the speaker amplifier before
  disconnecting and powering down DAC2. The shared DAC1 path remains available
  for headphones.

The speaker validator now checks this route and DAC2 power explicitly. Legacy
haptic self-tests isolate the added right-channel path too and restore both
speaker mixers after restoring their original sources and DAC power. Those
self-tests were exercised only in the offline model, not on the hardware.

`TerraSound.cpp` changes only its build tag to
`2026-09-12-r92-dual-dac-speaker-1`; the native build script expects that tag.
No transport, allocation, interrupt or user-copy implementation changed.

The tone helper adds `--half-amplitude`, applied once after option parsing.
This pass used amplitude 3072 and player volume 0.35, half the previous quiet
tone's PCM amplitude. Two identical analog DAC outputs can sum, so the old
speaker volume register setting alone no longer establishes the same total
output level. EQ and normal gain settings were deliberately unchanged for
this isolated experiment. A successful follow-up would still require gain
qualification before leaving this route enabled for arbitrary playback.

## Offline and native validation

- Strict host codec, user-copy, PCM and firmware-reader tests passed.
  Firmware-reader coverage includes 345 read/EOF boundaries.
- The codec fault matrix passed on Windows and native Haiku: 209 headphone
  preparation, 192 speaker preparation, 75 switches toward headphones,
  64 toward speakers, 90 normal self-test, 72 bypass self-test, 85 headphone
  shutdown and 77 speaker shutdown cases, totaling 864 injected failures.
  Jack-switch tests change the mock hardware jack bit as well as the mock
  expectation, and require a real completed transition before fault injection.
- The pinned R52 comparison checks the eight selected RT5650 routes and runs
  original Linux DAPM ordering/callback code for both the Terra single-DAC
  baseline and the distro dual-DAC case. Cold start, stop and restart assertions
  passed, including supplies before DAC2 and DAC2 before class-D. This is a
  selected-graph fixture, not full Linux graph discovery, an electrical model
  or proof of complete operating-system equivalence.
- Existing Linux-reference tests passed: 16 DSP payload comparisons and all
  65,536 short headers. The already documented PLL difference remains explicit.
- All six production kernel translation units passed the beta6-header check.
- The final full lint run passed all 67 jobs and confirmed sources unchanged
  during the run. An earlier run had passing individual jobs but rejected the
  overall result because the jack-switch test was edited while it ran; that
  run is retained separately and is not the accepted gate.
- Native Haiku GCC 13.3.0 built the candidate with strict warnings, the kernel
  ABI flags and the existing disassembly check against userspace red-zone use.
  Native codec/user-copy/PCM tests and artifact dependency/tag checks passed.
- All 25 staged source/script/firmware files matched the local normalized
  bundle manifest. Downloaded codec and tone binaries matched remote hashes.

The sequence input provenance is retained in
`out/dual-dac-review-20260912/r52-sequence-source-sha256.json`. The accepted
lint record is `out/dual-dac-review-20260912/lint-final/results.json`.

## Live observations

Target: `haiku64-fbc`, 192.168.250.3 via the established Telnet connection,
Haiku R1~beta6 hrev59866+79 x86_64. Both reboots explicitly verified `/boot`
on BFS device `/dev/disk/mmc/0/2`, not merely a returning IP address.

The R92 tone was bounded by a 12-second process timeout and requested three
seconds of 48 kHz stereo 440 Hz square wave. It exited zero with 600 callbacks,
144,000 frames, no format error and `TERRA_BOUNDED_TONE_COMPLETE`.

No full device-report reads ran during the tone. Previous evidence shows those
reads contend with buffer exchange and can distort a recording; that separate
issue was not modified in this pass.

After playback, the report showed:

| Observation | Value |
| --- | --- |
| Codec state | initialized=yes, playback=yes, no reset recovery |
| Selected output | speaker active, headphone stopped, jack absent (0x0222) |
| Speaker route validator | B_OK, acoustic_output=unverified |
| Analog DAC mux / speaker mixers | 0x2d=0000, 0x46=0038, 0x47=0038 |
| Digital power / stereo filter | 0x61=9bc1, 0x62=0800 |
| Speaker volume / EQ | 0x01=0c0c, 0xb1=0000 |
| ASRC / speaker volume clock | 0x83=0c00, 0x93=3000 |
| Hardware exchanges / startup software exchange | 7314 / 1 |
| Underruns / unknown messages / fallback | 0 / 0 / 0 |
| Nonzero PCM periods | 514, up from zero before the test |

The post-tone current PCM period was silence, as expected. Nonzero-period and
callback totals are different observations; they do not prove that every
generated frame reached the converter. The register validator cannot prove
electrical or acoustic output either.

The Realtek capture endpoint recorded 13.984 seconds of stereo 48 kHz signed
16-bit PCM. No samples clipped. Channel RMS was -60.62/-61.07 dBFS; the 440 Hz
half-second bins fluctuate near the neighboring noise bins, without a sustained
tone or matching third harmonic. These are ADC levels, not calibrated SPL.
The user was asked to confirm room-mic setup and audibility; neither answer
arrived before rollback. The driver did confirm the headphone jack was absent.

The R92 boot and post-tone 12 KiB syslog tails contained no panic, failed
assertion or page-fault report. There were no observed locks or disconnects
apart from the two commanded reboots. At rollback verification, R91 was loaded,
playback was not allocated, free RAM was 1,949,089,792 bytes, needed memory was
zero and the full 2,089,263,104-byte swap remained free. No recorder or tone
helper was left running.

## Artifacts and rollback

Remote stage: `/boot/home/terra_sound_r92_dual_dac`.
Rollback copy: `backup/terra_sound.r91` inside that stage. A guarded script
verified host, eMMC BFS root, canonical paths and old/new hashes before each
replacement. Only the codec driver was renamed into its installed path;
activation occurred by reboot, not a live kernel-module unload.

| Artifact | SHA-256 |
| --- | --- |
| R91 codec, restored and loaded | `664fe313de63c0b6d668bc4a4ffeff20a5ed5db4f03bd1012abe72993759814b` |
| R92 codec, test only | `e8ef82ac5ec9686b12203b1bbeb779507938446d2ff8755189a963fae6ca8f4c` |
| Unchanged SST owner | `1a8c5d67ac0ad68aee91af1766e95e4fac6e50a978e8a1ed767ad9039c8c5054` |
| R92 staged tone helper | `f48096c782d104179d215aa8ea542f13b250432fda61a899546ab401ae0722c4` |
| Normalized source bundle | `9e1ccd28a193338d99c36dc5af28e4257993e9586454bb1741e1f434b1a3e9cb` |
| PC recording, speaker-r92-01.wav | `dd5fbc43cd1f8c8f24d3bdae4aa6287c299f4e704849239da10812ca2ff24728` |
| Remote stage/evidence archive | `0fbbc5175cca82eb196a5b6a29529839fb0c85e26c314d637f7e9077d4c1465f` |

The remote archive is `/boot/home/terra_sound_r92_dual_dac_evidence.tar.gz`.
Local evidence, waveform analysis, before-source ZIP and R92 source ZIP are
under `out/dual-dac-review-20260912`. Reproduce the spectral analysis with
`scripts/analyze_haiku_tone.py` on `speaker-r92-01.wav`.

Do not repeat this route as a newly discovered fix or add another board's EQ
on top without separate evidence. The remaining useful discriminator is a
confirmed acoustic setup or the planned audible Linux baseline, recording its
actual UCM and codec state rather than assuming a distro profile works here.

<!-- end of dual_dac_speaker_test_20260912_r92.md -->
