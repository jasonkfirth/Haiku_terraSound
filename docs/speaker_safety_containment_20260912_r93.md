<!--
Project: Haiku Terra Sound
File: speaker_safety_containment_20260912_r93.md
Purpose: Record the containment changes following reported speaker damage.
Responsibilities: Separate source/test evidence from device and electrical state.
This file does not authorize powered tests on damaged hardware.
-->

# R93 speaker containment, 2026-09-12

## Device status and deployment hold

R93 is an offline source candidate, not an activated driver. No connection,
installation, reboot, recording, or playback was performed during this change.
The last verified remote installation was R91 on eMMC; USB was also left at
R91. R92 remains staged, not active. Those are last-known observations, not a
fresh device check.

The user reported apparent heat damage at the speaker and requested a stop.
The photo and audio capture do not establish the failed component or cause.
No DC voltage, speaker current, amplifier temperature, or protection trip was
measured. Absence of audible output is not evidence of absence of electrical
power. Software changes cannot make a damaged assembly safe to energize.

Deployment and native target builds remain on hold until the damaged speaker
assembly is safely isolated or repaired and inspected. Do not boot the old
driver merely to build this candidate. Do not run the staged R92 follow-up
script or restore R91/R92 as an automatic rollback after R93 deployment.

## Source changes

Build tag: `2026-09-12-r93-speaker-quarantine-1`.

- The source policy permanently disables internal-speaker playback in this
  build. There is no setting, ioctl, environment variable, or test override.
- A missing headphone jack rejects preparation before transport clock/route
  hooks. A headphone unplug edge selects a muted, no-output route. Headphone
  reinsertion remains supported. An open Media Kit stream cannot energize
  speakers through this policy, even if it runs indefinitely.
- Speaker gain/route setup is skipped. Normal and mixer-bypass haptic tests
  return `B_NOT_ALLOWED` without accessing I2C. Raw legacy firmware/IPC writes
  are disabled because those diagnostic paths lack codec ownership.
- The lowest codec write layer rejects class-D power bits, clearing physical
  speaker mutes, and haptic trigger writes as a second barrier.
- Stop no longer trusts zero software playback flags. It confirms codec
  identity and reads back speaker mute and class-D power-off, including state
  inherited from a previous driver or warm reboot. Headphone shutdown also
  checks physical amplifier power rather than only the sequence flag.
- Class-D mute/off failures remain errors. The clock-loss detector is not
  cleared before successful mute and amplifier power-off readbacks. Failed
  analog shutdown blocks later shared-clock/bias removal and playback restart.
- Device attach must quiesce the codec. The central DSP reset routine requires
  a live codec binding and successful checked shutdown before any reset MMIO.
  This also covers firmware loading and the teardown reset. A legacy loader
  with no codec binding cannot reset the DSP.
- Reports identify the quarantine. Unknown speaker shutdown is not reported as
  stopped merely because the cached amplifier flag is false.

## Upstream protections and deliberate differences

Restored Realtek's two-setting speaker protection change: private register
`0x1c=0xfd70` and `CLSD_OUT_CTRL` mask/value `0x00c0`. The patch does not change
`CLSD_OUT_CTRL1`. Keeping an older R52 profile was not a sufficient reason to
exclude this protection. [Linux commit 105e56f](https://github.com/torvalds/linux/commit/105e56f1ec335ab62b920882e755da49e81e5b60).

The existing R52 clock-loss detector came from Realtek's system-clock detection
change intended to prevent DC at the speaker output. It was already present;
R93 changes failure ordering so detector removal cannot precede verified
amplifier shutdown. This is not a measured DC detector or a guarantee of
physical safety. [Linux commit ca8457b](https://github.com/torvalds/linux/commit/ca8457bb02d8ecddf7f49ab874127dd4df782b16).

The pinned Terra overlay also supplies board-specific CRAS compression and
high-pass/EQ processing under `speaker_eq`:
`third_party/chromeos_board_overlays/overlay-terra/chromeos-base/chromeos-bsp-terra/files/audio-config/cras-config/TERRA2/dsp.ini`
and `TERRA3/dsp.ini`. Those stages are not implemented or certified by R93.
Neither is an energized-speaker timeout or a thermal/current feedback loop.
Speaker quarantine stays in place instead of treating a generic software
limiter or application tone duration as a substitute for that work. Filtering
PCM would not protect against DC introduced after the DAC.

R93 is deliberately NOT speaker-functionally-equivalent to Linux. The R52
reference fixture still executes its original speaker sequence, while the
production R93 test must reject speaker playback. Historical R92 enabling
scenarios remain in test source as evidence; they are explicitly not counted
as R93 coverage and do not disable the production quarantine for testing.

## Offline verification and retained evidence

The regression suite exercises cold headphone preparation, denied speaker
preparation, headphone restart, silent unplug/replug, inherited live speaker
state, and both denied speaker diagnostics. Transfer faults are injected at:

| Path | Transfer boundaries |
| --- | ---: |
| Inherited-state shutdown | 77 |
| Headphone preparation | 344 |
| Denied speaker preparation and cleanup | 252 |
| Headphone stop | 86 |
| Unplug to silence | 38 |
| Replug headphones | 67 |
| Total | 864 |

Persistent amplifier-off write failure and discarded writes with mismatching
readback are separate cases. They check that the detector, PLL, ASRC and bias
remain unchanged on uncertain shutdown. User-copy and PCM tests pass; the
firmware reader passes its 345 read/EOF fault boundaries. The R52 wire-format
and sequence-reference checks pass, with speaker equivalence explicitly not
claimed. These are software-model checks, not electrical measurements.

Six maintained translation units were compiled against the pinned Haiku beta6
headers. This produces offline ELF objects, not a linked deployable driver.
The release-lint result and final source hashes are retained under
`out/safety-review-20260912/lint-final/results.json`: 67 jobs passed, zero
failures, with all source hashes unchanged throughout the run. Test transcripts
are alongside that directory. A separate unexpected-power injection verifies
that the low-level write barrier rejects an unsafe read-modify-write before
the high-level output-route selection is reached.

Before-change archive: `out/safety-review-20260912/before-sources.zip`, SHA-256
`afb29290b745ecfc8ab8d0f4d9c329f2d1fb8451b365feea4bad9b2616169a16`.
It preserves the R92 working files before this change, including untracked
source. Existing unrelated changes were not reset or overwritten.

Final candidate archive: `out/safety-review-20260912/r93-sources.zip`, SHA-256
`af4d91f9d707f1600b509ff1e929de14af6f48b7beb2cbdd325a64f98d88fbb9`.

The normal installer still rejects builds other than its prior R91 tag. It was
not loosened during this offline safety hold. Before eventual deployment, its
exact-build check must be updated to a verified, natively linked R93 artifact;
do not bypass that check. Standalone I2C diagnostic programs outside this
driver can bypass its register-write policy and must not be run on the damaged
device. The quarantine is a driver policy, not hardware isolation.

<!-- end of speaker_safety_containment_20260912_r93.md -->
