# Haiku Terra Sound

This repository is for bringing up sound on the Asus C202S Chromebook
family, also known in ChromeOS as Terra.

This repository contains the driver overlay, host tests, sound bring-up notes,
upstream audio references, and Haiku source checkout used for driver work.

## Safety hold and current source, 2026-09-12

The user reported apparent physical damage at an internal speaker. No further
powered testing, reboot, target build, or activation should occur until the
damaged assembly is safely isolated or repaired and inspected. Do not run the
staged R92 follow-up or treat an older driver as a safe automatic rollback.

The current offline source is `2026-09-12-r93-speaker-quarantine-1`. It rejects
speaker playback and diagnostics, restores the Realtek protection settings,
checks inherited amplifier shutdown, and gates DSP reset on that shutdown.
Headphones remain supported in the software model; unplug selects silence.
It passes 864 transfer-fault cases, beta6 compilation and 67 release-lint jobs.
It has NOT been linked on the target or activated. R91 is the last verified
installation on eMMC and USB, not a fresh remote observation.

See [R93 containment and deployment hold](docs/speaker_safety_containment_20260912_r93.md)
for evidence and remaining limits. R93 is not a completed or electrically
validated speaker driver. The following September 11 status is historical.

## Historical status, 2026-09-11

The local candidate is `2026-09-11-r91-beta6-startup-1`. It loads the installed
SST firmware during PCM buffer setup, gives each open its own playback
ownership, and includes the firmware and original Intel license in the source
package. It retains the R89 mono-ASRC diagnostic correction and R90 speaker
bias, gain-write timing and mute sequencing fixes. See the
[Beta 6 startup review](docs/beta6_startup_review_20260911.md) for behavior,
regressions, build evidence and validation limits.

All six driver sources compile to x86-64 ELF objects against the original
headers at Haiku Beta 6 revision `c7bb70de354d1d816785909391e86b349ae5a3b6`.
This is a target compilation check, not a native link or playback test. Target
access is unavailable; R91 has not been installed. A separate PCH I2C candidate
remains excluded from the normal audio package.

The last recorded hardware test is R85 on September 5. Its speaker registers
and DMA activity passed their checks, but the microphone recording contained
no coherent 440 Hz tone. The speakers are reported working under Linux and
Windows; the Haiku software path remains the focus. The fault is unresolved. Historical
headphone success must be repeated on the same build to establish a current
working comparison. Firmware autoload fixes ordinary cold-start initialization;
it does not explain the earlier silent recordings made after manual firmware
loading had already succeeded.

See [the deeper September 8 review](docs/driver_deeper_review_20260908.md) and
[the preceding source review](docs/driver_source_review_20260908.md)
for the changes, reference coverage, test evidence, source package, and next
hardware measurements. The milestones below are historical evidence.

## Current Hardware Evidence

The last recorded Haiku target address was `192.168.250.3`; earlier sessions
used `192.168.250.182`. Recorded PCI enumeration reports:

```text
vendor 8086, device 2284
Atom/Celeron/Pentium Processor x5-E8000/J3xxx/N3xxx Series High Definition Audio Controller
```

The internal codec is now confirmed through Haiku's ACPI namespace:

```text
\_SB.PCI0.I2C5.RTEK._STA: 0x0000000f
\_SB.PCI0.LPEA._STA: 0x0000000f
```

That confirms the Realtek `10EC5650` codec on `I2C5` and Intel `808622A8`
LPE audio engine are visible and enabled.

The board lead from the previous notes is `GOOGLE-Terra-1.0` with an ALSA card
name of `chtrt5650`. Upstream Linux and ChromeOS source point at the
Cherry Trail/Braswell RT5645/RT5650 machine driver:

```text
sound/soc/intel/boards/cht_bsw_rt5645.c
```

For Terra, the important codec ACPI HID is expected to be:

```text
10EC5650
```

That maps to the RT5650 path and the ALSA card name:

```text
chtrt5650
```

## Repository Layout

```text
docs/
    Sound bring-up notes and hardware observations.

third_party/linux_audio/
    Small upstream Linux and ChromeOS audio source snapshot used as reference.

third_party/upstream/haiku/
    Local Haiku source checkout used for driver integration.

scripts/
    Source checkout helpers and the phased target recovery workflow.
```

The SST/LPE and codec deployment is split into `Capture`, `Pack`, `Stage`,
`Build`, `Install`, `Reboot`, and `Verify` phases through
`scripts/haiku_lpe_owner_workflow.ps1`. The process requires a session-only
`HAIKU_TELNET_PASSWORD` value for target access; `Pack` works offline. These
phases do not perform firmware-copy or MMIO tests.
The expected evidence and stop conditions are recorded in
`docs/haiku_lpe_owner_runbook.md`.

## Verified Attach-Only Milestone

Build `2026-07-22-lpe-acpi-owner-5` completed a clean target boot and
verification on Haiku hrev59869. That historical attach-only installation was:

```text
drivers/audio/terra_sst_lpe   attach-only ACPI resource owner
drivers/audio/terra_sound     RT5650 device-manager module
drivers/bin/terra_sound       legacy diagnostic and firmware endpoint
```

The current internal-speaker candidate deliberately does not install the third
entry. A legacy and a device-manager copy of the same binary would have
independent SST locks and stream state even though they control the same
hardware. The production firmware, report, and multi_audio endpoint is now the
single device-manager node at `/dev/audio/hmulti/terra_sound/0`.

The previously observed boot KDL was caused by taking the writer side of a
Haiku seqlock with interrupts enabled. Haiku's writer seqlock contains a
spinlock and debug kernels reject that use. The resource snapshot writer now
disables and restores interrupts around the short seqlock critical section.

The verified ACPI resources are:

```text
LPE registers: 0x91000000, size 0x00200000
configuration: 0x9131e000, size 0x00001000
firmware RAM:  0x20000000, size 0x00200000
IPC IRQ:       29
```

The RT5650 also returned codec IDs `0x10ec` and `0x6419`. No firmware, reset,
MMIO, or playback operation is part of this boot-safe milestone.

The later exact R52 source audit corrected that early PCM interpretation.
Terra's front end is stereo `S16_LE`; only the SSP codec back end is
`S24_LE`. Haiku intentionally uses a 240-frame, 5 ms period, which is 960
bytes, and four periods occupy 3,840 bytes in one page. The packed SST
timestamp record is 76 bytes, so stream one's timestamp address is
`0xff34484c`.

The most useful stable transport result is
`2026-07-27-r56-linux-ack-1`. It retains the Linux-style lifetime mappings,
loads the exact 701,694-byte firmware image, and completes bounded Media Kit
playback with hardware period interrupts. The report showed one software
priming exchange, more than 21,000 hardware exchanges, no fallback exchanges,
and no underruns. Nonzero PCM reached the shared SST DMA ring. A simultaneous
headphone capture did not contain the requested 440 Hz tone, so this proves the
Media Kit, ring-buffer, and interrupt path but not analog output.

Review of the exact R52 controls found that R56 incorrectly reused software
mixer endpoint IDs as gain destinations. R57 corrected those IDs, but sent the
dynamic `media1_in` gain before `ALLOC_STREAM` created the Media1 pipe. Its one
actual playback attempt produced a large near-DC analog transient, no coherent
440 Hz tone, and a target hard lock.

The historical `2026-07-27-r60-kernel-abi-1` candidate retained
R59's source-proven `ALLOC_STREAM -> media1_in gain -> START_STREAM` lifecycle
and the three problems corrected by the second offline audit:

1. GET_BUFFERS and BUFFER_EXCHANGE retain the operation semaphore while they
   use the shared area and playback semaphore, preventing final close from
   deleting either object underneath an active request.
2. Buffer configuration is published only after the shared-area preparation
   succeeds, so a failed setup cannot leave the endpoint marked ready.
3. Static route IPC now follows Linux's DAPM sequence classes: codec_out0 slot
   map and gain, software mixers, then media paths and PCM0 gain. Power-down
   uses Linux's path-before-mixer order.

The shared-area ownership was also rechecked against Haiku's USB multi_audio
driver. R60 deliberately retains Haiku's public `create_area()` plus kernel
`clone_area()` pattern instead of depending on private VM interfaces.

The last crash photograph then exposed a build-system defect outside the Linux
logic comparison. Every retained standalone driver artifact, including R57,
was compiled with GCC's userspace x86-64 red zone enabled. Haiku's KernelAddon
rules explicitly disable that red zone because interrupt entry may overwrite
memory below the stack pointer. R60 applies the complete relevant Haiku kernel
C++ flags to every driver and owner translation unit. The build also
disassembles a leaf helper and refuses the artifact unless that helper
explicitly reserves stack space.

R60 was built natively on hrev59869 with GCC 13.3.0. The build gate and an
independent linked-image inspection both found the required stack reservation:

```text
fill_sst_dsp_header:
    push   %rbp
    mov    %rsp,%rbp
    sub    $0x18,%rsp
```

The verified driver was installed, rebooted, and completed one guarded
701,694-byte firmware load without a kernel fault. The machine remained
reachable at SST runtime state 4. The subsequent bounded Media Kit request did
not enter the driver: Haiku's `mixer.media_addon` took a userland segment
violation in `AudioMixer::Connected()+0x126`. Driver diagnostics remained at
zero stream allocations, zero exchanges, and `attempted=no`. Testing stopped
without a second playback request.

## Current Driver Direction

The production path is the Intel SST/I2S device and RT5650 codec, not the
Chromebook's separate PCI HDA function. The following boundaries are now
verified on hrev59869:

1. Boot-safe ACPI resource ownership and lifetime mappings.
2. A guarded load of the exact 701,694-byte SST firmware.
3. Linux-equivalent IPC routing, stream allocation, SSP2 setup, IRQ handling,
   and Haiku multi_audio buffer exchange.
4. Nonzero Media Kit samples at the DMA ring and physical SSP2 pins.
5. A coherent 440 Hz electrical signal from the headphone jack through the
   exact RT5650 combo-jack and depop sequence.

Historical candidate `2026-07-30-r77-codec-reset-recovery-1` retained the Linux Terra
speaker route and 250 ms polled jack selection without enabling codec IRQs.
It also detects loss of the static JD1 mode signature before interpreting the
jack status bit. That signature exposed a live RT5650 register-file reset
which had left the driver claiming active playback while the codec had
returned to power-on defaults. R77 invalidates the stale software state and
reruns the complete checked codec setup without touching SST firmware, DMA,
or interrupt state. The strict target build and complete in-memory RT5650
transition and reset-recovery model passed at that milestone. R84 later
required three additional reset-default registers to corroborate a reset;
R85 corrected the playback power sequence. The current status above
supersedes this earlier candidate description.

Capture, headset microphone/buttons, suspend/resume, and general mixer UI
remain outside this playback milestone.
## Licensing

Original TerraSound work is licensed under the [MIT License](LICENSE), as is
most of [Haiku's own code](https://github.com/haiku/haiku/blob/master/License.md).
Preserve the upstream copyright and license notices on Haiku files and patches.

The [Linux and ChromeOS audio references](third_party/linux_audio/README.md)
are distributed under [GPL version 2](third_party/linux_audio/COPYING).
Intel SST firmware is governed by the
[Intel redistribution license](third_party/linux_firmware/LICENCE.fw_sst_0f28).
That license permits redistribution of the unchanged binary under its stated
conditions and restricts reverse engineering, decompilation, and disassembly.

/* end of README.md */
