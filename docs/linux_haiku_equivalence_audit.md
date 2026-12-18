/*
    Project: Haiku Terra Sound
    --------------------------

    File: linux_haiku_equivalence_audit.md

    Purpose:

        Record the source-backed comparison between the ChromiumOS R52
        Terra audio stack and the Haiku driver.

    Responsibilities:

        * identify the exact reference revisions
        * separate verified equivalence from intentional Haiku adaptations
        * identify crash-critical and playback-critical differences
        * define the conditions required before another target test

    This file intentionally does NOT contain:

        * a general Intel SST programming guide
        * a history of every experimental target run
        * authorization to install or run code on the Chromebook
*/

# Linux to Haiku Audio Equivalence Audit

## Current speaker conclusion, September 11, 2026

Normal speaker silence remains unexplained. The user has confirmed that the
speakers work under Linux and Windows. Older conclusions below that a silent
codec-local test isolates a physical speaker fault are superseded.

The focused R89 source review found that both haptic speaker diagnostics
omitted the mono DAC ASRC supplies selected in ASRC2. The candidate now powers
and restores those supplies. This corrects a Linux DAPM dependency mismatch,
but does not establish the cause of silence: the earlier audible headphone
haptic test also omitted those supplies, and normal PCM uses the already
powered stereo ASRC path. R89 has only been verified offline.

The R90 [normal speaker sequence review](speaker_sequence_review_20260911.md)
then executed the original Linux bias, volume and DAPM sequence code. It found
that Haiku programmed speaker gain before standby bias and omitted the shared
DAC1 automatic mute sequence. Both normal-path differences are corrected and
covered by failing-before/passing-after checks. R90 is also verified offline;
these sequence corrections do not yet establish an audible result or root cause.

See [the focused speaker source review](speaker_source_review_20260911.md)
for the source chain, counterevidence, expanded independent R52 comparisons,
and the remaining limits of the target observations. Matching register values
or command payloads does not prove a waveform reaches the speaker outputs.

## Audit scope

This audit covers the initial internal-speaker playback path on the Asus
Chromebook C202S, board name Terra:

```text
Haiku multi_audio client
    -> 48 kHz stereo S16_LE front-end PCM
    -> Intel SST media0 playback stream
    -> media1_in -> media0_out
    -> pcm0_in -> codec_out0
    -> SSP2, four 24-bit slots
    -> RT5650 AIF1
    -> stereo DAC and class-D speaker outputs
```

Capture, jack detection, headset switching, suspend/resume, and mixer controls
are not part of the first playback milestone. They must not be described as
implemented merely because the reference Linux stack supports them.

The audit treats Linux behavior, the Terra UCM policy, firmware configuration,
and the target observations as separate evidence. A Linux source pattern is
not copied blindly where Haiku has a different API, but every difference must
have a stated reason and equivalent safety properties.

## Pinned reference sources

| Source | Revision | Role |
| --- | --- | --- |
| ChromiumOS R52 kernel | `72862e82e8292ef7a71217fa974779a1289d1391` | SST firmware loader, IPC, PCM platform, machine driver, and RT5645/RT5650 codec |
| ChromiumOS R52 coreboot | `16c7b5486befd73c3e31624970ba1c97e526676f` | Terra/Strago LPE clock and GPIO setup |
| ChromiumOS R52 depthcharge | `bc81edff82fb19a7b905efd415847d3476e2661f` | Independent RT5650 reset and private-register patch evidence |
| ChromiumOS R52 board overlays | `fa240298fbf4b26fbd2824ac1254188b704f56d6` | Terra UCM routing, gains, and codec mixer policy |
| Linux v4.9 | `69973b830859bc6529a7a0468ba0d80ee5117826` | Later upstream comparison, not the Terra authority |

Important R52 kernel file hashes:

| File | SHA-256 |
| --- | --- |
| `sound/soc/intel/boards/cht_bsw_rt5645.c` | `0A331AC6E71BC5DB2E68659A479788F029C2CCCF5B6C7BD3C9DAF0BC9DBFD619` |
| `sound/soc/intel/atom/sst-mfld-platform-pcm.c` | `FC800B75FAB61F9DE620D3C81E88CB25078060CB2C408EC2F11C3260A266AC71` |
| `sound/soc/intel/atom/sst/sst_stream.c` | `2FB084BBFFE65AB56943C4096B9E76902F3D7F66041124CF03C7159DDF21524A` |
| `sound/soc/codecs/rt5645.c` | `22014C02C07669325A7C2058A07C38086F4D071B243A0B2F352BF5CA9ACAADD0` |
| `sound/soc/codecs/rt5645.h` | `6A6654E4865BC881566C043506E7E9D1903AC8EE97C2538E27C63053CF70FE66` |

The R52 kernel checkout is sparse because Windows cannot create an unrelated
Nouveau file named `aux.c`. The audio directories and referenced files are
from the exact revision above. The checkout's sparse status is not a product
worktree status.

## Initial audit result, superseded by the mapping regression

The first source comparison correctly found several PCM, IPC, routing, and
codec defects, but it incorrectly declared the SST resource lifetime
equivalent. That conclusion is superseded by the later firmware-copy KDL
described below. The playback formats and command payloads still have an exact
R52 source basis. The old Haiku mapping lifetime did not.

The audit found and corrected these independently blocking defects:

1. The front-end was changed from 24-bit-in-32-bit samples to the exact R52
   `S16_LE` representation.
2. START now publishes stream state while busy is masked and unmasks busy only
   after firmware consumes the command.
3. DROP and FREE now use the exact header-only R52 payloads.
4. The kernel playback lifecycle now owns the RT5650 reset, private patches,
   clock, DAI, mixer, bias, depop, DAPM power, and reverse shutdown sequence.
5. The DSP route now contains only Terra UCM's `codec_out0` path and uses its
   exact unity gains and ramp duration.
6. Final close now performs DROP, FREE, route removal, SSP shutdown, codec
   shutdown, and conservative DMA ownership recovery.
7. RT5650 I2C transfers now follow Haiku's required acquire, execute, release
   protocol.
8. The interrupt handler is removed before DROP so it cannot race the polling
   cleanup path for the final IPCD notification.
9. The deployment no longer loads a second legacy copy of the SST driver with
   independent locks and stream state.
10. The production write interface rejects all historical crash-boundary
    experiment modes before reset or MMIO.

These changes established source-backed playback behavior before the first
target test. They did not establish complete resource-lifetime equivalence.
The native Haiku build and link passed on hrev59869 with Haiku GCC 13.3.0.

## Firmware loading

### Linux reference

R52 `sst_loader.c` copies every non-custom firmware block with
`__iowrite32_copy()`. It does not scan the source block for zero-filled pages
before copying it. SST IRAM and DRAM receive complete 32-bit words.

### Empirical Terra boundary

The known successful full copy and boot totals are:

| Region | Bytes copied |
| --- | ---: |
| IRAM | 75,152 |
| DRAM | 159,472 |
| DDR | 465,328 |

The firmware initialization body observed on this machine is 30 bytes.

The recorded kernel fault in `firmware_range_is_all_zero()` happened while
reading a source address, before the reset or MMIO copy phase. It therefore
does not prove a bad SST destination address. It proves that speculative
kernel scanning of the firmware buffer crossed a known unsafe boundary.

### Haiku decision

The production Linux-format load path must:

* validate the complete source range once
* use checked additions for all offsets and lengths
* reject non-word-aligned SST copies
* copy only complete 32-bit words to SST memory
* never call the legacy zero-range scanner
* retain the empirically successful initialization-body exception until its
  meaning is understood from firmware code

The legacy selected-block, map-only, reset-only, copy-only, and post-boot
write modes remain as historical implementation code, but the production
write gate rejects them before resource validation, reset, or MMIO. The
installed helper exposes only parser validation and the exact guarded full
load. Playback configuration and stream control then proceed through
multi_audio, not further firmware-helper writes.

Status: **copy width and block order match R52; mapping lifetime correction is
prepared locally and remains unverified on the target**.

## SST IPC and interrupts

### Linux reference

R52 uses asynchronous driver ID zero. Short asynchronous IPC encodes:

```text
low 16 bits  : message ID
high 16 bits : pipe ID
```

The playback notifications relevant here are:

```text
0x0a : period elapsed
0x0b : underrun
```

The Linux interrupt flow masks SST busy, clears the busy interrupt status,
acknowledges DSP-to-host busy as done, and unmasks busy after handling.

START is a large IPC containing the eight-byte DSP command header and a
two-byte zero payload. DROP, PAUSE, RESUME, and FREE use the eight-byte DSP
command header with no DSP payload.

### Haiku comparison

The interrupt parser accepts the R52 short asynchronous format and validates
driver ID zero, pipe `0x90`, and the two playback message IDs. Its acknowledge
order matches the Linux flow.

START masks busy, clears stale playback wakeups, posts the exact ten-byte DSP
command, publishes conservative running ownership, waits a bounded time for
IPCX consumption, and then unmasks busy. DROP and FREE contain only their
eight-byte DSP headers.

All command posting is serialized. Once ALLOC or START is posted, a timeout
does not release the ring because the DSP may have consumed the command.
DROP is attempted before FREE, and DMA is released only after FREE succeeds
or a DSP reset proves that firmware can no longer reference it.

Before DROP, Haiku removes the period interrupt handler. The bounded polling
path therefore has sole ownership of the last asynchronous IPCD notification
and later command responses.

Status: **equivalent command formats, bounded waits, and conservative
ownership; interrupt teardown is a Haiku safety adaptation**.

## PCM format and buffer geometry

### Linux reference

The exact R52 `media-cpu-dai` front end supports `S16_LE`. The Terra machine
startup constrains playback to 48 kHz. The SSP back end is separately fixed to
stereo `S24_LE` because the wire slots are 24 bits wide.

R52 computes the SST fragment size from the front-end ALSA runtime:

```text
period bytes = samples_to_bytes(runtime, period frames)
frag_size    = period bytes * channels
pcm_wd_sz    = runtime sample_bits
```

The later 240-frame Linux period constraint is not present in exact R52. It
was added much later as a temporary workaround. A 240-frame period may still
be used by Haiku as a documented 5 ms design choice, but it is not an R52
requirement.

### Required Haiku representation

For 48 kHz stereo S16_LE and a chosen 240-frame period:

| Property | Value |
| --- | ---: |
| Sample bytes | 2 |
| Frame bytes | 4 |
| Period frames | 240 |
| Period bytes | 960 |
| Period count | 4 |
| Ring bytes | 3,840 |
| Area allocation | one 4,096-byte page |
| SST PCM word size | 16 bits |
| Haiku format | `B_FMT_16BIT` |
| Left channel offset | 0 |
| Right channel offset | 2 |
| Channel stride | 4 |

The driver now uses this representation consistently in multi_audio buffer
descriptors, the ALLOC payload, diagnostic sample generation, and the
compile-time geometry checks.

Status: **equivalent front-end format with an intentional 5 ms Haiku period**.

## SST timestamp and buffer exchange

R52 places stream timestamps at:

```text
SST_MBOX_DSP_BASE + 0x800 + stream_id * sizeof(struct snd_sst_tstamp)
```

For stream ID one and the packed 76-byte R52 structure, this is
`0xff34484c`. The Haiku driver now derives the address from the packed
structure size instead of using the stale experimental address
`0xff344850`.

The planned Haiku cycle starts at `-1`, advances to cycle zero on the first
period interrupt, and reports the completed four-period ring cycle to
multi_audio. This is a suitable API adaptation once the interrupt is actually
unmasked and the timeout path is bounded.

Buffer exchange waits at most two seconds for a period notification and
returns the kernel status on timeout or underrun. The cycle begins at `-1`,
advances to zero on the first period, and wraps across the four-period ring.

Status: **address and interrupt-driven completion equivalent, with a bounded
Haiku API wait**.

## DSP route, gain, and SSP

### Terra UCM policy

Terra R52 UCM enables:

```text
media0_out <- media1_in
codec_out0 <- pcm0_in
```

It sets the ramp delay to 50 for `media1_in`, `pcm0_in`, and `codec_out0`.
The 80 percent UCM volume maps to a zero, or unity, SST gain with the R52 gain
range. UCM does not enable `codec_out1` for this path.

### Linux SSP setup

The R52 flow is:

1. `SBA_VB_START`
2. `SBA_HW_SET_SSP` for the codec SSP
3. apply the codec output slot map when `codec_out0` powers up

The SSP is master, network mode, full duplex, four 24-bit slots, 48 kHz, with
active masks `0x0f`, reserved masks `0xff`, and slot values
`1, 2, 4, 8, 16, 32, 64, 128`.

### Haiku comparison

The packed 26-byte SSP command is guarded by a compile-time size check and
matches the exact R52 fields. The driver routes only `media1_in` to
`media0_out` and `pcm0_in` to `codec_out0`.

The later analog test found two gain differences that this initial audit had
missed:

1. R56 used the software-mixer endpoint IDs `0x90ff`, `0x8dff`, and `0x02ff`
   as gain destinations. Linux uses path index plus gain instance zero:
   `0x9000`, `0x8d00`, and `0x0200`.
2. R57 corrected those IDs but sent all three gains during route power-up.
   R52 creates `media1_in` through `ALLOC_STREAM` and sends its gain later from
   the CPU DAI digital-unmute callback. Only the static `pcm0_in` and
   `codec_out0` gains belong in route power-up.

Local candidate R58 uses unity gain and ramp 50 for the same three cells, but
orders the dynamic front-end command as:

```text
ALLOC_STREAM -> media1_in gain -> START_STREAM
```

Status: **equivalent SSP fields and route graph; corrected gain identifiers and
lifecycle are awaiting a native R58 build and target verification**.

## Terra platform clock

Exact Terra/Strago coreboot selects the LPE codec clock from the crystal and
programs platform clock zero on. The source is 19.2 MHz and is described as
always running. The matching GPIO is configured for its native clock
function.

The initial Haiku driver must rely on this firmware-owned clock. It must not
experimentally toggle the PMC clock register during playback. The generic
Linux machine-driver comment about ACPI turning MCLK off is not the behavior
implemented by the exact Terra coreboot source.

Status: **intentional firmware-owned equivalence**.

## RT5650 codec

### Probe and private patches

Exact R52 Linux resets register zero, then writes these private registers
through selector `0x6a` and data register `0x6c`:

| Private register | Value |
| --- | ---: |
| `0x3d` | `0x3600` |
| `0x1c` | `0xfd20` |
| `0x20` | `0x611f` |
| `0x21` | `0x4040` |
| `0x23` | `0x0004` |

It also writes ASRC4 register `0x8a` to `0x0120` and, for RT5650, register
`0xf6` to `0x0100`. Exact R52 depthcharge independently contains the same
private patch values and RT5650 write.

### Clock and digital audio interface

For Terra speaker playback, the codec requires:

* PLL1 sourced by the 19.2 MHz MCLK and producing 24.576 MHz
* PLL control values `0x0f03` and `0x3000`
* system clock selected from PLL1
* I2S1 ASRC source selections `0x1111`
* I2S1 DSP_B, inverted BCLK, normal frame sync, codec slave
* four 24-bit TDM slots, with the machine-driver masks
* ADDA predivider ratio two

### Focused speaker mixer and power path

The first Haiku milestone needs only the Terra UCM speaker path:

* DAC1 MIX left and right from DAC1
* stereo DAC MIX left and right from DAC1 L/R
* speaker MIX left and right from DAC L/R
* SPOL from SPKVOL L and SPOR from SPKVOL R
* speaker volume channels unmuted
* I2S1 and stereo DAC ASRC clocks
* I2S1, DAC L/R, stereo DAC filter, speaker mixers and volumes
* PLL and class-D speaker power
* the Linux bias reference and digital-gate sequence

The focused kernel codec component implements this path with checked I2C
reads, writes, read-modify-writes, and private-register window writes. Every
Haiku transfer acquires and releases the I2C bus around `exec_command()`.

The OFF to STANDBY to PREPARE bias transition includes both Linux reference
settles, the `0x1140` depop write and its 40 ms delay, and the digital-gate
transition. Speaker class-D power is applied only after the route supplies
are active. Shutdown mutes first, reverses the route power, selects the
internal RC clock, writes depop `0x1100`, and removes the bias references.

An offline register-model test verifies the exact active and stopped register
states, the five private patches, the required 80 ms total reset/bias settling
time, balanced I2C bus ownership, wrong-device rejection, and best-effort
rollback after an injected I2C failure.

Status: **equivalent focused RT5650 internal-speaker path**.

## Ownership, synchronization, and teardown

One kernel object owns the SST command sequence, playback allocation,
interrupt state, and RT5650 playback state. The device cookie reaches the
multi_audio setup and stop paths, and a kernel semaphore serializes setup,
START, DROP, FREE, route changes, and codec transitions.

The production installation contains the driver only in the device-manager
module namespace. The legacy Haiku loader would map another copy of the same
binary with an independent set of locks, firmware state, interrupt state, and
stream flags. Installing that second copy would violate the Linux single-card
ownership model even if its devfs node had a different name. The installation
workflow now preserves any old legacy binary in the run backup and removes the
active legacy binary and symlink. Firmware loading, the stored ACPI resource
report, and playback all use `/dev/audio/hmulti/terra_sound/0`.

The old userland RT5650 register utility is no longer built, installed, or
executed by the production workflow. Its source remains available only as
historical diagnostic material. This prevents a second codec programmer from
racing the kernel-owned playback state.

Final close removes the interrupt handler, issues DROP then FREE, removes the
route, switches SSP off, idles the SBA, and powers the codec down. Firmware
remains resident across an ordinary close. A failed DROP or FREE retains the
DMA pages and the uncertain ownership flags. Driver removal resets the DSP
before releasing such retained memory.

Status: **complete bounded playback lifecycle with conservative failure
ownership**.

## Initial target-test gate, superseded

No installation, reboot, or playback command should be sent to the Chromebook
until all of these conditions are satisfied:

1. The application PCM path is consistently 48 kHz stereo S16_LE.
2. Buffer sizes, channel offsets, SST word size, and diagnostic sample writes
   agree with that format.
3. START publishes state and unmasks the SST busy interrupt.
4. DROP and FREE match their exact R52 payload lengths.
5. The DSP route and gains match Terra UCM for `codec_out0`.
6. The exact RT5650 probe patch, PLL, DAI, mixer, and speaker power sequence
   is implemented with checked I2C operations.
7. Normal and failure teardown cannot release memory still owned by the DSP.
8. Buffer exchange has a bounded failure result and cannot spin indefinitely.
9. The driver builds and links natively with the Haiku headers and all new
   source files are part of the Jam target.
10. A final source review finds no unresolved MMIO, DMA, IPC-size, or pointer
    lifetime uncertainty in the bounded test path.

All ten items were considered to pass before the first bounded run. The later
KDL invalidated item 10: the firmware path still created and deleted a Haiku VM
area for each block, while R52 retains all five SST mappings in the ACPI driver
context. The earlier gate result must not be used to authorize another target
write.

## Bounded target result

Build `2026-07-26-r52-equivalent-speaker-3` was installed on the USB-booted
Chromebook after the offline gate passed. The installation left one production
driver instance at `/dev/audio/hmulti/terra_sound/0` and removed the active
legacy duplicate. After reboot, the driver reported the exact ACPI resource
layout, RT5650 IDs `0x10ec` and `0x6419`, and parser-only acceptance of the
701,694-byte firmware image.

The guarded `safe-load` operation then completed:

| Result | Value |
| --- | ---: |
| IRAM copied | 75,152 bytes |
| DRAM copied | 159,472 bytes |
| DDR copied | 465,328 bytes |
| Firmware init IPC | acknowledged |
| Runtime state | initialized |

A one-second, low-amplitude Media Kit tone request caused the complete target
transport to enter runtime state 5:

```text
codec: initialized=yes playback=yes
sst_interrupt: installed=yes irq=29
sst_pipeline: runtime=5 buffers=yes ssp=yes route=yes
sst_stream: allocated=yes running=yes
sst_interrupt_counts: period=2137 underrun=0 unknown=0
sst_last_interrupt: message=0x01 command=0x000a pipe=0x90
```

The 2,137 period notifications cover about 10.7 seconds at the configured
5 ms period, which agrees with the external test window. The machine remained
reachable and no kernel page fault or panic appeared.

The tone client itself reached the 12-second external timeout and exited with
status 124 before printing its callback totals. A later read-only check showed
that the client process was gone, while the persistent Media Server and media
add-on server still owned the audio device and its clean period count had
advanced to 19,745. This proves firmware initialization, codec setup, SSP and
DSP routing, stream allocation, START, IRQ acknowledgement, and multi_audio
buffer exchange on the hardware. It does not prove that the generated tone was
audible, and it does not exercise final-close DROP/FREE because Media Server
kept the global output device open.

The later syslog showed the deterministic cause of the userland timeout:

```text
BTimeSource::RealTimeFor: performance time too large
```

Both the tone producer and `media_addon_server` entered the debugger with that
message. Haiku's `MultiAudioNode::_OutputThread()` does not check the status
returned by `B_MULTI_BUFFER_EXCHANGE`. Before firmware was loaded, the driver
returned `B_NO_INIT` without writing the caller's `multi_buffer_info`.
MultiAudioNode then consumed uninitialized cycle and timestamp fields and
retried at real-time priority without pacing. The invalid timestamp eventually
corrupted the physical output time source.

Candidate `2026-07-26-r52-media-clock-1` corrects that API mismatch without
changing firmware, MMIO, codec, route, or IPC command code. Before SST is
ready, the driver now returns a complete software-paced 5 ms exchange record.
The frame clock remains monotonic across the handoff to SST, the first hardware
period uses Haiku's current-buffer convention, and completed DMA periods record
nonzero byte and checksum diagnostics. Hardware timeout and underrun paths also
return initialized clock data because MultiAudioNode ignores their status.

That candidate built and booted, but its guarded firmware load entered KDL.
The fault stack includes `get_firmware_write_target()`,
`copy_firmware_block()`, `copy_sst_firmware_image()`, and
`legacy_write_locked()`. The firmware functions in the last surviving
`speaker-3` binary and the crashing `media-clock-1` binary have identical
instruction bodies and stack-frame sizes, apart from relocated addresses.
The clock patch therefore did not directly alter the copy routine. It exposed
an unsafe resource-lifetime path that was already present.

## Mapping-lifetime correction after the regression

R52 `sst_acpi.c` performs these mappings once during ACPI probe:

```text
ctx->iram
ctx->dram
ctx->shim
ctx->mailbox
ctx->ddr
```

R52 `sst_loader.c` then forms each firmware destination directly as the stable
IRAM, DRAM, or DDR pointer plus `block->ram_offset`. Reset, IPC, and interrupts
reuse the stable SHIM and mailbox pointers. It does not create and delete a VM
mapping for each block or command.

The earlier Haiku owner claimed ACPI device `808622A8`, but it published only
physical resources. The sound driver continued mapping and deleting firmware
blocks, SHIM, and mailbox ranges during active operations. That was not
functionally equivalent to Linux, and the prior audit statement was wrong.

Candidate `2026-07-26-r52-owner-mapping-1` moves all five mappings into the
ACPI owner:

* IRAM, DRAM, SHIM, mailbox, and DDR are mapped uncached once during owner
  attachment.
* Every range is checked against the exact ACPI resource before mapping.
* The owner publishes kernel pointers and sizes through its synchronized
  resource snapshot.
* Firmware writes use `mapped_base + ram_offset`, matching R52 directly.
* Reset, DCCM, IPC, interrupt, START, DROP, and FREE reuse the owner's stable
  mappings.
* The operational path no longer calls `map_physical_memory()` or
  `delete_area()`.
* The output-parameter `get_firmware_write_target()` helper shown in KDL is
  removed.

The correction compiled natively, installed, rebooted, and survived the exact
guarded firmware load. The former per-operation mapping fault did not recur.

## First-exchange time-source ordering

The next bounded test proved that SST continued to generate the configured 200
periods per second, but both the producer and media add-on still reached
`BTimeSource::RealTimeFor: performance time too large`.

The remaining mismatch was specific to Haiku's MultiAudioNode lifecycle:

1. MultiAudioNode publishes a provisional time mapping before starting its
   output thread.
2. The Terra driver's first buffer exchange synchronously performed RT5650
   settling and all SST pipeline IPC.
3. A producer could schedule against the provisional mapping during that
   setup interval.
4. The first returned hardware timestamp then caused TimeComputer to establish
   a near-zero performance-time base.
5. The already scheduled event was outside `BTimeSource`'s float-precision
   window, so both Media Kit threads entered the debugger.

Build `2026-07-27-r53-media-prime-1` returns one ordinary software-paced 5 ms
exchange before starting the synchronous hardware pipeline. This is an API
adaptation for Haiku, not a change to the Linux-equivalent firmware, buffer,
IPC, route, interrupt, or codec programming.

The native target regression test completed normally:

```text
TERRA_TONE_STOPPED
tone callbacks=200 frames=48000 format_error=no
TERRA_BOUNDED_TONE_COMPLETE
process status=0
```

The post-test report showed one software priming exchange, zero fallback
exchanges, zero underruns, zero unknown interrupts, and a running SST stream on
IRQ 29. The current boot log contained no `BTimeSource` debugger call, page
fault, assertion, or panic.

## Analog capture and gain-command correction

R56 completed playback without a kernel fault and provided stronger transport
evidence than the earlier producer-only result:

```text
software exchanges: 1
hardware exchanges: 21423
fallback exchanges: 0
nonzero periods during the request: 201
underruns: 0
```

The recorded Chromebook-headphone loopback still contained no coherent 440 Hz
tone. This proves nonzero Media Kit samples reached the SST DMA ring and that
firmware generated clean period interrupts. It does not prove the downstream
DSP graph, SSP signal, or RT5650 output.

Exact comparison with `sst-atom-controls.h` then found that a software-mixer
endpoint ID is not a gain-cell destination. `SST_DEFAULT_CELL_NBR` contributes
the low `0xff` byte to mixer endpoints, while the Terra UCM gain controls use
gain instance zero. R57 corrected the three destination values to `0x9000`,
`0x8d00`, and `0x0200`.

R57 loaded firmware safely, but its one real playback attempt printed only the
producer start marker. The target then stopped answering Telnet. The retained
6.986-second analog capture has a -5.41 dBFS peak caused by a near-DC transient
beginning around 6.4 seconds. Its strongest 440 Hz window is -50.59 dBFS and
4.05 dB below the neighboring 400 and 480 Hz components. It is a depop or path
activation event, not the requested tone.

The second source mismatch is command lifetime. The R52 `media1_in` widget has
no route-power event because the front-end pipe is created dynamically by
`sst_media_prepare()` through `ALLOC_STREAM`. In `soc_pcm_prepare()`, ASoC then
powers the stream and calls `sst_media_digital_mute()`, which sends the Media1
gain before trigger START. R57 sent that valid gain destination before the
firmware object existed.

Local build tag `2026-07-27-r58-post-alloc-gain-1` moves only the Media1 gain
after successful allocation and before START. It retains the static PCM0 and
codec output gains during route setup. This is source-proven ordering, but R58
has not been built or installed because the R57 attempt left the target hard
locked.

Current status: stable Linux-style resource ownership, guarded firmware load,
nonzero SST DMA data, and interrupt-driven multi_audio exchange are verified.
Analog audio is not verified. The last installed R57 build must not be replayed;
R58 still requires a native build, clean reboot, and one bounded test after the
machine is power-cycled. Capture, jack detection, suspend/resume, and general
system power management remain outside this milestone.

## Second pre-live audit

The R58 candidate was held back for another complete source comparison before
any target build or installation. The comparison used these exact revisions:

```text
ChromiumOS R52 kernel  72862e82e8292ef7a71217fa974779a1289d1391
R52 coreboot           16c7b5486befd73c3e31624970ba1c97e526676f
R52 board overlays     fa240298fbf4b26fbd2824ac1254188b704f56d6
Haiku source           5eb6e9a77e46a0e809f12fd3c636aa77d10ea7be
```

The SST firmware parser, lifetime mappings, reset and start sequence, IPC
header encoding, mailbox sizes, allocation payload, PCM address and fragment
geometry, timestamp address, START, period message decoding, interrupt
acknowledgement, DROP, and FREE all agree with the focused R52 path. The
RT5650 identity, R52 patch values, DSP_B/I2S framing, S24_LE backend slots,
19.2 MHz PLL input, ASRC, DAPM power bits, active-low headphone controls,
depop sequence, and power-down sequence also agree. No new command-byte,
MMIO-boundary, or codec-register mismatch was found in those paths.

The audit did find Linux DAPM ordering and Haiku lifetime defects:

1. R58 grouped route commands by signal flow. R52 DAPM groups them by widget
   sequence class. Power-up must send the codec_out0 slot map and static gain,
   the software mixers, then the media0 and pcm0 path commands and PCM0 gain.
   Power-down must disable the path widgets before the mixers. R59 now uses
   those source-derived orders.
2. GET_BUFFERS released the global operation semaphore before exporting
   descriptors from the shared area. Final close could delete the area during
   that copy. R59 holds the semaphore until all descriptors and the completed
   buffer list have been copied.
3. GET_BUFFERS also marked the endpoint configured before all those copies
   succeeded. R59 publishes that state only at the final success point.
4. BUFFER_EXCHANGE released the operation semaphore before waiting on the
   period semaphore and inspecting the kernel buffer clone. Final close could
   delete the semaphore or area during an active exchange. R59 retains the
   operation semaphore through the bounded wait, inspection, result copy, and
   return-path decision. The interrupt handler does not take that semaphore,
   so this does not block period acknowledgement.

Area ownership was separately checked against Haiku's USB multi_audio driver.
That driver intentionally calls public `create_area()` with `B_ANY_ADDRESS`,
then clones the same pages for kernel access and deletes both area IDs during
teardown. R59 retains that canonical model. An intermediate audit change that
used private `create_area_etc()` and `vm_delete_area()` was removed before
validation.

Local candidate `2026-07-27-r59-prelive-audit-1` passes:

```text
strict GCC host syntax and warning gate
GCC -fanalyzer with kernel-style exceptions disabled
RT5650 in-memory startup, failure rollback, and shutdown tests
cppcheck warning, performance, and portability checks
build, install, and verify shell syntax
PowerShell workflow parser
static IPC-order and object-lifetime assertions
git diff --check
```

This establishes source equivalence for the bounded wired-headphone playback
path, not for a general sound driver. Capture, speakers, jack policy,
suspend/resume, and general power management remain outside this milestone.
R59 is local and unbuilt on Haiku. It has not been copied to, installed on, or
run by the Chromebook. The last installed R57 binary remains unsafe to replay.

## Kernel ABI correction from the photographed R57 panic

The next crash photograph showed a page fault at kernel address `0x14` in the
Media Server output thread. Its sound-driver stack was:

```text
fill_sst_dsp_header() + 0x42
post_sst_alloc_stream_ipc()
terra_multi_ensure_pipeline()
terra_multi_buffer_exchange()
terra_sound_control()
```

The retained R57 artifact makes the failure deterministic to interpret.
`fill_sst_dsp_header()` begins at object address `0x4a74`, so offset `0x42` is
instruction `0x4ab6`:

```text
mov %dx,0x4(%rax)
```

A fault at `0x14` therefore means the header pointer in `rax` had become
`0x10`. The source passed the address of an ordinary stack-local header, so
this was not a Linux IPC-layout error.

Disassembly found the build defect. R57's leaf helper wrote its arguments to
`-0x8(%rbp)` through `-0x14(%rbp)` without subtracting from `rsp`. Those slots
are GCC's userspace x86-64 red zone. Kernel interrupt entry is permitted to
overwrite them. An interrupt between the parameter spill and header write can
therefore replace the valid header pointer with interrupt-frame data.

Haiku's own x86-64 `ArchitectureRules` explicitly applies:

```text
-mno-red-zone -fno-omit-frame-pointer
```

Its common kernel C++ rules also apply `-ffreestanding`, `-fno-exceptions`,
`-fno-use-cxa-atexit`, and the other kernel compilation constraints. The
standalone Terra build used only `_KERNEL_` headers and linkage; it did not use
the KernelAddon compiler flags.

Every retained standalone Terra driver artifact, from the July 22 owner build
through R57, has the same unreserved red-zone prologue. This is a common,
timing-dependent corruption source that can explain multiple otherwise
unrelated playback and firmware-path crashes.

Candidate `2026-07-27-r60-kernel-abi-1` applies the relevant Haiku kernel C++
flags to all five driver and owner translation units. Its build gate
disassembles `fill_sst_dsp_header()` and refuses any object that does not
explicitly reserve stack space. A local System V ABI probe proves that the
gate rejects the former red-zone code and accepts the `-mno-red-zone` form.
Strict host compilation and workflow syntax checks pass.

## R60 native build and bounded target result

R60 was staged and compiled on hrev59869 with Haiku GCC 13.3.0. All retrieved
artifacts matched the target manifest:

```text
terra_sound                 37dea1ae2d696a032ab207477b59863dce86b0467fc3dca6480bd829cd8f1904
terra_sst_lpe               12ff19fbe001bdaedb84ccd45ef36a0f11a194870959a626bc57e7f1b8bb33c6
terra_sst_firmware_copy     19cd09cf2b189b15ed1075c6cff9a350f3bdc13d9cce5e3ac6b84ba163f6971b
terra_media_tone_test       1c37d0b46e1f28c82ae3c05dbbf2f8b6a3c1b27feab166e3c661a75816e05f03
```

The build gate and a separate inspection of the linked driver found:

```text
fill_sst_dsp_header:
    push   %rbp
    mov    %rsp,%rbp
    sub    $0x18,%rsp
```

Both modules depend on Haiku's `_KERNEL_` image. R60 installed with a preserved
backup, rebooted cleanly, published `/dev/audio/hmulti/terra_sound/0`, and
reported the expected ACPI owner mappings and IRQ 29.

One guarded `safe-load` accepted the exact 701,694-byte firmware image. It
copied 75,152 IRAM bytes, 159,472 DRAM bytes, and 465,328 nonzero DDR bytes,
acknowledged firmware initialization, and reached runtime state 4 without a
page fault or panic.

The one permitted bounded Media Kit request then timed out before reaching the
driver. Syslog records:

```text
debug_server: Thread 239 entered the debugger: Segment violation
mixer.media_addon AudioMixer::Connected() + 0x126
```

The post-failure Terra report remained at `buffers=no`, `attempted=no`,
`allocated=no`, zero exchanges, and zero interrupts. This result neither
passes nor fails the R60 kernel playback path because Haiku's userland mixer
failed while connecting the producer. The Chromebook remained reachable and
firmware stayed idle at runtime state 4. No second playback request, service
restart, or additional hardware command was issued.

## Media Server buffer-area correction and R62 result

The R60 Media Server failure was traced to a Haiku VM ownership error, not to
an SST command. The driver created its DMA area in the kernel team and returned
that kernel-team virtual address through `B_MULTI_GET_BUFFERS`. A Media Server
thread cannot dereference an address which exists only in the kernel team's
address space, so `mixer.media_addon` faulted while connecting the physical
output.

Build `2026-07-27-r62-team-buffer-area-1` keeps the kernel-owned area as the
physical SST allocation, then uses Haiku's exported `vm_clone_area()` to create
an explicit shared mapping in the calling user team. The multi_audio buffer
descriptors contain addresses from that user-team mapping. The kernel retains
its separate mapping for interrupt-time inspection and deletes both mappings
under the operation semaphore during final close.

The correction removed the `AudioMixer::Connected()` failure. One bounded
Media Kit request completed normally:

```text
TERRA_TONE_STARTED
TERRA_TONE_DATA_DISABLED
TERRA_TONE_STOPPED
tone callbacks=200 frames=48000 format_error=no
TERRA_BOUNDED_TONE_COMPLETE
```

The post-test driver state showed:

```text
runtime=5
buffers=yes
ssp=yes
route=yes
allocated=yes
running=yes
underruns=0
unknown_messages=0
software_exchanges=1
hardware_exchanges advancing
nonzero_periods advancing
```

This proves Media Kit producer data reached the shared SST ring and that the
firmware continued to generate period notifications. A 30-second analog
headphone-loopback recording in
`out/playback-evidence/20260727_r62_team_buffer_capture3` contained no coherent
440 Hz component. Period interrupts therefore remain evidence of stream
progress, not proof that the DSP copied bytes to SSP2.

## R63 firmware timestamp diagnostic

R52 defines `snd_sst_tstamp.hardware_counter` as the number of bytes DMAed to
or from the SSP. This is the first available counter which directly separates
the host ring and firmware scheduler from the codec-facing serial transport.

Build `2026-07-27-r63-firmware-timestamp-1` adds a report-only snapshot of the
exact packed 76-byte R52 timestamp structure. It reads the stream-indexed
mailbox location established by the successful allocation. The snapshot uses
aligned volatile 32-bit reads and copies those words into a local structure,
avoiding unaligned 64-bit MMIO accesses.

The diagnostic reports:

```text
ring_bytes
hardware_bytes
frames_decoded
bytes_decoded
bytes_copied
sampling_frequency
left and right channel peaks
```

No additional firmware or codec command is sent by a report read. If
`ring_bytes` advances while `hardware_bytes` remains zero, the remaining fault
is in the DSP graph or SSP transport. If both advance, the remaining fault is
after the DSP's SSP DMA boundary, which limits further work to serial framing,
the codec clock, or the RT5650 output path.

R63 passed the strict native build and RT5650 model tests and was installed
with matching hashes. Its requested reboot disconnected the target, but the
Chromebook had not returned to the network when this section was recorded.
No R63 firmware load or playback request has been made.

## R63 through R65 transport evidence

The earlier R63 status above is superseded by the completed target runs.
The R63 firmware timestamp advanced both counters by the same two-period
interval:

```text
ring_buffer_counter : bytes copied from the host DDR ring
hardware_counter    : bytes DMAed to SSP2
```

Media Kit data inspection also found nonzero samples in the shared ring.
The firmware therefore consumed the same byte count from the ring and
delivered it to the serial port. There were no firmware underruns or unknown
messages.

R64 added one read-only snapshot of seven documented SSP2 registers. It does
not read the SSDR data register and does not write the SSP page. During the
bounded playback run it reported:

```text
SSCR0 = 83d003b7
SSCR1 = 41301dc3
SSSR  = 0000591c before playback, 00006c1c after playback
SSPSP = 00010005
SSTSA = 0000000f
SSRSA = 0000000f
SSACD = 00000000
```

The port was enabled and busy, transmit slots zero through three were active,
and the status contained no transmit-underrun or bit-count error. `SSACD`
being zero is expected because the audio-clock-select mode is not enabled.

R65 added a single read-only PMC platform-clock register to the owner report.
The live value was:

```text
PMC PLT_CLK0 raw = 00000001
source           = crystal
state            = on
```

This is the exact clock source and state programmed by the Terra coreboot
reference. The result rules out an off platform MCLK and reinforces the rule
that the audio driver must not write that firmware-owned register.

## Live RT5650 downstream-state audit

A read-only register dump was made after the R64 playback run. The selectors
which Linux normally inherits through regmap defaults were included so the
comparison did not rely on reset assumptions:

```text
AD_DA_MIXER   8080
STO_DAC_MIX  1616
A_DAC_SOUR   0000
TDM_CTRL1    85a0
TDM_CTRL2    0000
TDM_CTRL4    0123
I2S1_SDP     8123
ADDA_CLK1    1110
GLB_CLK      4000
PLL_CTRL1    0f03
PLL_CTRL2    3000
ASRC1        0c00
ASRC2        1111
ASRC4        0120
HP_VOL       1111
HPO_MIXER    4000
```

`A_DAC_SOUR=0` selects the direct DAC1 path. `TDM_CTRL4=0x0123` maps TDM slot
zero to left DAC1 and slot one to right DAC1. The remaining mixer, power,
PLL, ASRC, DAI, headphone-volume, and depop registers match the exact R52
RT5650 operations.

Linux regmap's cached reset value for `ADDA_CLK1` is `0x7770`, while the live
silicon retained `0x1110` after Haiku's masked update. Both values program the
same AIF1 divide-by-two field. The differing lower fields belong to the other
audio interfaces and cannot mute this AIF1 path.

## IPC response-validation audit

R52 matches every blocking reply on both its private driver ID and the exact
IPC message ID, then checks the four-bit result in the IPC header. ALLOC has
one additional result field in the large `snd_sst_alloc_response.str_type`
payload.

The Haiku code already checked the private ID and header result, but accepted
either `CMD` or `SET_PARAMS` for every wait and did not inspect the secondary
ALLOC result. Candidate R66 closes those two audit gaps:

```text
* require the reply message ID to equal the posted message ID
* validate the normal eight-byte ALLOC stream-type response
* retain the ALLOC firmware result in the read-only status report
```

These checks do not add an IPC, MMIO access, or codec operation. They make a
firmware rejection stop the setup transaction instead of allowing a
partially configured graph to reach START.

The remaining bounded target gate is therefore narrow. Build and link must
pass with the Haiku kernel ABI flags, R66 must boot and publish the device,
the ALLOC response must report success, and one existing Media Kit playback
run may then be used to confirm that the previously proven ring, firmware,
SSP, and codec state remains stable.

R66 passed that gate. The blocking ALLOC reply reported both header result
zero and embedded firmware result zero. A bounded cold run completed 199
callbacks and 47,760 frames; a bounded warm run completed 200 callbacks and
48,000 frames. Both completed without an SST underrun, unknown interrupt,
kernel panic, or hard lock.

The cold run recorded 132 period interrupts, 114 user-supplied nonzero
periods, 126,720 firmware ring bytes, and 124,800 bytes DMAed to SSP2. The
two-period difference is the firmware pipeline depth. The SSP2 snapshot
remained enabled and error-free, and the live RT5650 register audit retained
the exact intended R52 headphone state.

## Completed Linux-to-Haiku playback audit

The post-R66 audit rechecked every remaining boundary against the pinned R52
source rather than inferring behavior from successful IPC alone:

```text
firmware parser       complete 32-bit Linux word-count copies, no zero elision
ALLOC payload         packed 100-byte R52 layout and embedded result handling
front-end PCM         48 kHz stereo S16_LE, four 960-byte periods
back-end SSP          48 kHz stereo S24_LE, four 24-bit slots
route graph           media1_in -> media0_out -> pcm0_in -> codec_out0
gain order            static routes, ALLOC, dynamic media1 gain, START
buffer exchange       active cycle reported; Media Kit fills reported - 1
DMA allocation        cached, contiguous, below 4 GiB, matching Linux
user mapping          explicit shared team clone retained until final close
codec DAI and PLL     DSP_B, inverted BCLK, MCLK PLL1, 24.576 MHz system clock
codec DAPM path       DAC1 -> HPOVOL -> HPOL/HPOR, exact RT5650 depop sequence
board endpoint        Ext HP is a DAPM endpoint, not an external GPIO amplifier
```

R66 used flags `0xc0300007`, which select the guarded Linux-load path. That
path bypasses the legacy all-zero scanner and copies every complete dword.
The live report showed `firmware_zero_fill: bytes=0 written=0 skipped=0`.
The copied IRAM, DRAM, and DDR totals match the known successful Linux-shaped
firmware load. The legacy zero-fill code remains available only to historical
selected-range diagnostics and is not on the production load path.

No source-level Linux equivalence mismatch remained in the implemented
forced-playback firmware, IPC, PCM, SSP, or RT5650 DAPM path at this point in
the audit. This statement did not include the codec's jack-detect probe policy,
which the focused Haiku component intentionally omitted. The remaining
silence was therefore a downstream diagnostic problem rather than
justification for changing a known-good command or memory sequence. The next
live revision had to add only bounded evidence which distinguished the
serialized sample stream from the codec's analog output. It could not alter
firmware copy boundaries.

## hrev59869 modified-page teardown regression

The subsequent panic was in thread `telnetd`, but its stack contained only
kernel team and VM teardown functions. The exact assertion in hrev59869 is:

```text
vm_page.cpp:3172
PAGE_ASSERT(page, page->State() != PAGE_STATE_MODIFIED)
```

The failure was introduced by Haiku commit `3bfaa91290`, which gave different
disk devices separate modified-page queues. `vm_page_free_etc()` can no longer
identify the queue for a modified page and now rejects that state.

The same commit correctly changed `VMCache::_FreePageRange()` to clear the
page's modified flag and move it to `PAGE_STATE_CACHED` before freeing it.
`VMCache::Delete()` retained its old direct call to `vm_page_free_etc()` and
did not receive the matching state conversion.

This omission is reachable without any driver corruption. Under page
pressure, `full_scan_inactive_pages()` explicitly moves dirty pages belonging
to temporary process caches into `PAGE_STATE_MODIFIED`. If the process exits
before the page writer changes that state, `VMCache::Delete()` passes the page
to the new assertion. The photographed `low resource pages` transition,
followed by the `telnetd` team-exit stack, is the exact source-level sequence.

The containment for this target is:

```text
* bundle related checks into one Telnet connection
* verify memory before starting firmware or playback helpers
* do not attribute this assertion to whichever user process happened to exit
* use quick reboot on hrev59869 to avoid roster-driven deletion of every team
```

The source-level kernel correction is also clear. `VMCache::Delete()` must
perform the same modified-page conversion which this commit added to
`VMCache::_FreePageRange()`:

```text
clear page->modified
move PAGE_STATE_MODIFIED to PAGE_STATE_CACHED
call vm_page_free_etc()
```

That correction belongs in the hrev59869 kernel and is independent of the
Terra audio modules. Rebuilding the complete kernel solely to apply it would
broaden this audio test, so the current pass uses the containment above. The
photographed telnetd stack has no Terra driver, I2C, SST, interrupt, DMA, or
codec frame and is not evidence that an audio command corrupted telnetd.

The conversion is deliberately performed before `page->SetCacheRef(NULL)`.
The per-device modified queue is selected through the page's cache, so moving
the page afterward would dereference a cleared cache association. The cache
lock is held throughout `VMCache::Delete()`, matching the locking requirement
of `vm_page_set_state()`.

The workflow therefore continues to use `shutdown -rq` on this kernel. It
bypasses application teardown, but it avoids multiplying the confirmed VM
panic window during a reboot. This is a kernel workaround, not an SST or
RT5650 behavior change.

## SSP2 physical-pad evidence gate

The completed Linux and Haiku audit proves the stream through SSP2's internal
DMA request. It does not by itself prove that Braswell still connects SSP2 to
the package pins. A correct SSP register dump can coexist with silence if a
pad is left in GPIO mode.

Terra's pinned R52 coreboot source supplies the exact board configuration:

```text
southwest pad 92  GP_SSP_2_CLK   Native_M1
southwest pad 94  GP_SSP_2_RXD   Native_M1
southwest pad 96  GP_SSP_2_FS    Native_M1
southwest pad 97  GP_SSP_2_TXD   NATIVE_FUNC(1, 0, inv_tx_enable)
```

Braswell divides pad numbers into families of 15. Each family occupies
0x400 bytes and begins at community offset 0x4400; each pad has two 32-bit
configuration registers spaced eight bytes apart. With southwest community
base 0xfed80000, the four register pairs are:

```text
CLK  0xfed85c10 / 0xfed85c14
RXD  0xfed85c20 / 0xfed85c24
FS   0xfed85c30 / 0xfed85c34
TXD  0xfed85c38 / 0xfed85c3c
```

The owner maps their common page at 0xfed85000 read-only. It reports raw
values and an exact configuration verdict without changing a pad. Coreboot's
expected pairs are `00010300/05c00000` for CLK, RXD, and FS, and
`00010300/05c00020` for TXD. PAD_CONF0 bits 1:0 are live pin state rather than
configuration, so the verdict ignores only those two bits.

The live target matched all four pairs exactly. A subsequent bounded run
completed 201 Media Kit callbacks, 48,240 frames, and 137 hardware period
interrupts. It had no firmware underrun, unknown interrupt, panic, or hard
lock. The firmware ring and SSP DMA counters retained the exact two-period
pipeline depth.

The simultaneous microphone recording contained the codec power-up transient
but no narrow 440 Hz component. That establishes that the analog path powered
up while the intended sample signal did not reach the headphone output. It
also rules the SSP2 pad mux out without disturbing the proven Linux firmware,
IPC, DMA, SSP, and codec sequence.

## Codec MCLK physical-pad evidence gate

Terra's codec master clock uses a separate GPIO community from SSP2. The
pinned R52 coreboot source configures southeast pad zero, `MF_PLT_CLK0`, as
`Native_M1`. The Braswell southeast community begins at physical
`0xfed98000`; pad zero's configuration pair is at community offset `0x4400`:

```text
MCLK  0xfed9c400 / 0xfed9c404
```

Coreboot's expected pair is `00010300/05c00000`. The existing PMC observation
proves that platform clock zero is sourced from the crystal and enabled, but
it does not prove that this clock is connected to the package pin. An MCLK pad
left in GPIO mode fits the current evidence: the RT5650 can accept I2C writes
and power the headphone path while its PLL has no physical input clock.

The owner revision extends the existing read-only GPIO diagnostic to the
single southeast page at `0xfed9c000`. It reads only the MCLK configuration
pair and applies the same live-state mask used for SSP2. It contains no pad,
clock, codec, firmware, or DSP write.

The live target matched `00010300/05c00000` exactly. The same report retained
PMC clock zero in the expected crystal-sourced on state and retained exact
matches for all four SSP2 pads. This closes the remaining physical pin-mux
boundary. Further work must obtain evidence of clock and sample arrival at the
RT5650 without changing the known-good Linux firmware, IPC, PCM, or SSP
sequence.

Braswell PAD_CONF0 bit zero exposes the live pad receiver state. Terra's
native audio configuration leaves the receivers enabled, including on the
output pins. The next evidence-only owner revision therefore samples MCLK,
SSP2 BCLK, frame sync, and TXD 1,024 times while building one report. It
records which logic levels were seen and the transition count for each pin.
The loop performs exactly 4,096 read-only 32-bit MMIO reads and has no retry,
delay, write, or interrupt-side behavior.

One inactive report establishes the baseline. One report taken during a
bounded nonzero tone can then distinguish these cases:

```text
BCLK and frame sync idle       SSP command accepted but wire transport absent
BCLK and frame sync active     SSP timing reaches the package pins
TXD active during the tone     nonzero serialized data reaches the codec pin
MCLK active in both reports    codec PLL has a physical reference clock
```

This is the narrowest remaining test before introducing any codec-side
diagnostic.

The target produced the expected inactive baseline:

```text
MCLK    states 0x03, 725 transitions
BCLK    states 0x01,   0 transitions
FS      states 0x01,   0 transitions
TXD     states 0x01,   0 transitions
```

The guarded tone then completed 201 callbacks and 48,240 frames. A report
taken while its shared-ring period contained 960 nonzero bytes produced:

```text
MCLK    states 0x03, 640 transitions
BCLK    states 0x03, 637 transitions
FS      states 0x03,  17 transitions
TXD     states 0x03, 256 transitions
```

The final report retained active BCLK and frame sync but showed TXD constant
low after Media Kit returned to silence. Firmware ring and hardware counters
were 1,920 bytes apart, exactly two 960-byte periods, with zero underruns and
zero unknown interrupts.

This proves that the nonzero Media Kit stream reaches the physical SSP2 TXD
pin with live BCLK and frame sync. Together with the independently active
MCLK pin, the remaining fault is confined to RT5650 serial decoding or its
internal DAC/headphone route. Further DSP, DMA, SSP, and pin-mux changes are
not justified by the evidence.

## R69 and R70 codec-policy correction

R69 added one serialized, read-only pass over the public RT5650 registers.
The active target retained the intended headphone route, power state, serial
format, PLL, ASRC, and depop values while nonzero samples were present on the
physical SSP2 TXD pin.

The follow-up source audit corrected one overbroad earlier conclusion. Exact
R52 selects `general_platform_data` on Google Braswell machines:

```text
dmic1_data_pin = disabled
dmic2_data_pin = IN2P
jd_mode = 3
```

The Linux I2C probe consequently programs DMIC pin selection, passive
jack-detect policy, the codec IRQ output, and the JD1 mode. The focused Haiku
component does not implement codec IRQ ownership or automatic jack switching.
Enabling Linux's `IRQ_JD_1_1_EN` and routing GP1 to IRQ without a Haiku
handler could create an unhandled interrupt source. Those writes are not safe
playback substitutions and remain intentionally disabled. Haiku instead
reports and enables the wired-headphone endpoint directly.

This distinction does not excuse missing sample-path state. R69 omitted eight
public registers which can still identify a mute, gain, TDM selector, or
soft-volume difference. R70 extends the same bounded read-only snapshot with:

```text
DAC1_DIG_VOL
DAC_CTRL
DMIC_CTRL1
TDM_CTRL2
TDM_CTRL3
HP_CALIB_AMP_DET
SV_ZCD1
SV_ZCD2
```

The revision changes no codec register, SST command, MMIO access, interrupt
source, playback lifecycle, or buffer geometry. Its report explicitly states
that wired-headphone policy is forced and codec jack detection and codec IRQ
handling are disabled. Any later behavioral change must be justified by the
new live register evidence or by an exact Linux playback operation, not by
the unrelated `jd_mode=3` interrupt policy.

## hrev59869 telnetd teardown panic

The retained panic photograph is not an audio-driver stack. Thread 893 is
`telnetd`, and the assertion occurs while Haiku removes the process address
space:

```text
VMCache::Delete()
delete_area()
VMAddressSpace::RemoveArea()
team_delete_team()
thread_exit()
```

The assertion is in `vm_page_free_etc()`:

```text
page->State() != PAGE_STATE_MODIFIED
```

The exact hrev59869 source is tag commit
`27b634271934d60f1405b4f78e7cf3b65844db93`. Commit
`3bfaa91290` introduced per-device modified-page queues. Once
`page->SetCacheRef(NULL)` has run, the generic page-free path can no longer
determine which device queue owns a modified page, so the commit made freeing
a `PAGE_STATE_MODIFIED` page an assertion failure.

That change normalized modified pages in `VMCache::_FreePageRange()`, but the
parallel loop in `VMCache::Delete()` retained the old direct free sequence.
A dirty page in a temporary process cache can consequently panic the kernel
when the process exits. The current upstream Haiku source inspected on
2026-07-27 still contains the same omission.

The local Haiku patch adds the missing normalization immediately before
`SetCacheRef(NULL)`, matching `_FreePageRange()`:

```text
PAGE_STATE_MODIFIED -> PAGE_STATE_CACHED -> clear cache reference -> free
```

The patch applies cleanly to hrev59869. Until a patched kernel is installed,
remote work should minimize short-lived Telnet sessions and combine related
commands into one session. This is containment for a kernel VM defect, not a
driver workaround. The Terra driver does not map its firmware or PCM areas
into telnetd and does not occur in the panic stack.

## R72 complete Linux equivalence recheck

The final pre-live audit compared the Haiku command layouts, values, and
ordering against the pinned R52 Linux driver and the later upstream RT5645
fixes relevant to RT5650 playback.

The following boundaries are equivalent:

* The PCM allocation is S16 stereo at 48 kHz with 240-frame, 960-byte
  periods, four periods, one SG entry, and the Linux `0, 1, ff...` channel
  map.
* Media Kit's reported hardware cycle and its previous-buffer fill rule agree
  with Terra's period-interrupt cycle update. Reversing it would introduce an
  off-by-one underrun.
* The Media1, Media0, PCM0, and codec_out0 graph, the post-allocation Media1
  gain, and the START ordering match Linux.
* All three gain commands are packed 20-byte `MMX_SET_GAIN` messages. They use
  the same default command destination, path and module IDs, one gain cell,
  0 dB left and right gain, and the UCM-selected 50 ms ramp.
* Linux UCM's `Gain ... Switch off` means `mute = false` in
  `sst_gain_put()`. It therefore sends the stored 0 dB value, exactly as
  Haiku does. Sending `SST_GAIN_MIN_VALUE` would incorrectly mute the path.
* The SSP2 command is the exact packed 26-byte R52 command, including four
  24-bit slots, 48 kHz, network PCM mode, provider clocks, polarity, duplex
  mode, active-slot masks, and slot maps.
* The RT5650 DAI, TDM, PLL, ASRC, DAPM dependencies, mixer controls, depop
  sequence, charge pump, private values, and headphone gain match Linux.
* The later upstream HP_L and HP_R correction is present. Haiku clears the
  bits at initialization, sets them after `DEPOP_M2 = 0x1140`, waits the
  Linux 90 ms interval, and clears them during shutdown.

Later Linux changes were classified before use. The explicit
`AD_DA_MIXER = 0x8080` post-reset write is a robustness fix for a codec which
occasionally fails to reset that register. Terra's read-back was already
`0x8080`, so it cannot explain this run's silence. Jack detection, push-button
IRQ, and DAC dither changes do not repair the playback route and would add
unowned interrupt or unrelated analog behavior, so they remain omitted.

## R72 loaded bounded result

The valid loaded run is retained under:

```text
out/playback-evidence/20260727_r72_headphone_power_edge_loaded_pass3
```

It reused the one firmware load already active in runtime state 5. It did not
install a driver, reload firmware, restart media services, or reboot. The one
bounded tone completed 200 callbacks and 48,000 frames with no format error.
The driver remained reachable and reported:

```text
nonzero periods             402 -> 603
period interrupts        679871 -> 683405
firmware underruns                       0
unknown interrupts                       0
ring bytes                       656068800
hardware bytes                   656066880
```

The 1,920-byte difference is the intended two-period pipeline depth. Runtime
state remained 5, the stream remained allocated and running, and SSP status
retained no error. The codec register snapshot retained the reviewed Linux
playback state.

The simultaneous 9.989-second, 48 kHz stereo microphone capture has SHA-256:

```text
475F60BFD4136C967EADFDCB5C914CB7C0AF9E8F51BC6AAD32B501BA8EB06EA8
```

Its best 440 Hz result is about -97.9 dBFS in both channels with less than
0.7 dB prominence, so it does not contain a coherent test tone. This clean
run confirms the earlier physical-pin evidence: Media Kit samples advance
through firmware DMA and appear as nonzero serialized TXD data, but the
analog headphone output remains silent. No further firmware, DMA, interrupt,
multi_audio, gain, SSP, or pin-mux change is justified by the current
evidence. The unresolved boundary is inside the RT5650 serial receive and
DAC/headphone path, or in the external analog observation.

## R72 in-tone status capture

One subsequent pass read the driver report while the one-second loud tone was
still active. It reused the same loaded R72 runtime and performed no install,
firmware load, service restart, or reboot.

The tone completed 200 callbacks and 48,000 frames. At the instant of the
report:

```text
filled period nonzero bytes        960 of 960
filled period checksum             0x9832d608
ring bytes                           940835520
hardware bytes                       940833600
firmware underruns                           0
unknown interrupts                           0
MCLK activity                    states 0x03, 505 transitions
BCLK activity                    states 0x03, 506 transitions
frame-sync activity              states 0x03,  18 transitions
TXD activity                     states 0x03, 306 transitions
```

The two-period firmware depth remained exact. Every reviewed codec register
retained the expected value during, rather than merely after, nonzero
playback. This confirms that R72 supplies nonzero sample data to the physical
codec pins while the codec route is powered.

The RT5650 register interface does not expose a supported data-present or PLL
lock status through the pinned Linux driver. Public Linux and Depthcharge
sources also do not provide a supported internal DAC test-tone control. A
codec-local test must therefore use a documented capture/loopback route or an
external electrical observation. Calibration and test bits must not be
guessed from their names.

## R73 AD/DA reset robustness

Current Linux and ChromeOS Depthcharge both explicitly write
`AD_DA_MIXER = 0x8080` after a software reset. This handles codec instances
which do not reliably reset that register. R72 eventually cleared the DAC1
mute bits with a checked read-modify-write, but it did not explicitly restore
the ADC loopback selection first.

Local candidate `2026-07-27-r73-ad-da-reset-1` adds the exact checked write
immediately after the five private probe patches. The RT5650 register-model
test now counts writes to this register and requires one explicit post-reset
write. The strict warnings-as-errors build and model test pass.

The live R72 register was already `0x8080`, so this correction cannot explain
the current silent capture and is not a reason by itself to disturb the
stable loaded runtime. R73 has not been installed or tested on the target.

## R72 physical SSP2 RXD observation

The owner-only diagnostic
`2026-07-27-lpe-owner-rxd-activity-1` adds the RT5650-to-SoC RXD pad to the
existing bounded physical-pin sampler. It performs one additional read from
the already mapped Braswell GPIO page in each of the 1,024 rounds. It does not
write GPIO, codec, SST, firmware, or stream state.

The owner compiled natively on hrev59869 with the full strict warning set and
the kernel ABI flags. Its installed SHA-256 is:

```text
f3432a9ef4703b91779264a40926a2d35d7f802594c8d1c4e6fc7a08282f4f48
```

The R72 codec driver remained byte-for-byte unchanged at:

```text
647824bb52cf35966d225d02f7bd69aba9cfdf567b15f3a1ea993a8ed655294f
```

The first post-reboot tone completed in userland but was excluded from the
hardware result because firmware runtime remained zero. One proven guarded
`safe-load` was then performed, followed by one hardware-bound tone. During
that tone the driver reported:

```text
runtime                              5
nonzero bytes                      960
period interrupts                  101
firmware underruns                   0
unknown interrupts                   0
ring minus hardware bytes         1920
BCLK activity          states 0x03, 511 transitions
frame-sync activity    states 0x03,  16 transitions
TXD activity           states 0x03, 330 transitions
RXD activity           states 0x01,   0 transitions
MCLK activity          states 0x03, 559 transitions
```

The tone completed 200 callbacks and 48,000 frames, and the machine remained
reachable. The full transcript is retained at:

```text
out/playback-evidence/20260727_rxd_activity_loaded_pass2/telnet.txt
```

Constant-low RXD is the expected playback-only baseline. `TDM_CTRL2` retained
its Linux reset/default value `0x0000`, whose RT5650 source order begins with
`IF_ADC1`; Haiku did not power or request a capture path. This result does not
show a codec fault by itself.

The pinned Linux driver defines a narrower follow-up diagnostic. RT5650
`TDM_CTRL2[4:0] = 12` selects
`DAC_REF/IF_ADC1/IF_ADC2/Null`, putting the codec's documented DAC reference
first in the active IF1 transmit order. Playback already powers I2S1 and the
stereo DAC path. Any future use must save the complete `TDM_CTRL2` value,
write only bits 4:0, verify the read-back, sample RXD while the bounded tone is
active, and restore the exact saved value even after an error. No such codec
write was made in this pass.

## R74 analog headphone proof

Build `2026-07-28-r74-combo-jack-prepare-1` added the exact insertion half of
Linux `rt5645_jack_detect()`: the jack-detect charge-pump state, JD type
control, manual-detect pulse, combo-jack boost, 100 ms preparation interval,
600 ms classification interval, and bounded type read. This was the missing
codec boundary after R72.

Normal Media Kit playback then produced a coherent 440 Hz electrical signal
from the Chromebook headphone jack. The captured channels measured
approximately 439.992 Hz. The SST report showed runtime state 5, 391 hardware
periods, no underruns, and no unknown interrupts. This proves the complete
Media Kit to firmware DMA to SSP2 to RT5650 DAC to HPOL/HPOR path.

## R75 Linux-equivalent output selection

Candidate `2026-07-28-r75-auto-output-switch-1` extends the proven headphone
path with Terra's Linux speaker and jack policy.

The pinned board and UCM sources establish that Terra has no separate speaker
amplifier GPIO. Its internal speakers are the RT5650 `SPOL` and `SPOR`
class-D outputs. The Haiku speaker route therefore implements the same
controls:

```text
SPK MIXL <- DAC L1
SPK MIXR <- DAC R1
SPOL MIX <- SPKVOL L
SPOR MIX <- SPKVOL R
speaker mixer power           PWR_MIXER 0x3000
speaker volume power          PWR_VOL   0xc000
class-D power                 PWR_DIG1  0x0301
class-D detector clock        GEN_CTRL3 0x0200
```

The speaker volume is capped at raw `0x0c0c`, equivalent to the Terra CRAS
curve's -6 dB maximum. Codec HWEQ remains disabled because Linux receives no
RT5650 HWEQ parameter block on this board; `speaker_eq` is a CRAS DSP name,
not a codec register preset.

Terra matches Linux's general Braswell platform data, whose `jd_mode = 3`
selects JD1 mode 2 in `A_JD_CTRL1[1:0]`. The same register's bit `0x0020` is
clear for an inserted one-port jack and set when absent. Haiku checks that bit
every 250 ms without enabling the codec IRQ. Insertion runs Linux's bounded
700 ms combo-jack classification before the speaker is disabled. Removal
mutes the headphone, asserts manual detect, clears the combo-jack boost,
releases microphone-detect power, stops the headphone depop path, and then
enables the class-D speaker route.

Codec transitions have a device-local semaphore. They do not hold the SST
operation semaphore, so Linux-mandated analog delays cannot stop the 5 ms
multi_audio exchange loop. Driver teardown sets the worker stop flag and
joins the worker before deleting either semaphore or the codec instance.
A failed output transition mutes and powers down both physical outputs and is
not retried until a new physical jack edge occurs.

The hrev59869 target build uses the complete strict warning set with warnings
as errors. Its in-memory codec model covers inserted startup, absent startup,
speaker to headphone switching, headphone to speaker switching, exact
register snapshots and shutdown, partial headphone failures, and a failed
class-D transition with no retry loop. All checks pass. The candidate driver
SHA-256 is:

```text
7194764ba093b48fca57359dc4596952d19f80c76c3f74e1406c6470b546e4e8
```

The candidate was then installed and survived a clean attach-only reboot.
The jack worker published as running with both outputs stopped before
playback. One guarded firmware load and one normal three-second Media Kit tone
selected the inserted headphone route. The in-tone report showed:

```text
output                         headphone
headphone amplifier            active
speaker amplifier              stopped
jack status                    present, A_JD_CTRL1 0x0202
hardware exchanges             390
fallback exchanges             0
firmware underruns              0
unknown interrupts              0
ring minus hardware bytes       1920
```

The simultaneous electrical capture peaked at -27.9 dBFS in the 440 Hz band,
matching the earlier R74 proof. Its SHA-256 is:

```text
6EEC5986C9B39C744FBFC312C29D881E010FFAAD51DE42F8B91CFE14D4C9FB9B
```

The complete evidence is retained under:

```text
out/playback-evidence/20260728_r75_headphone_pass1
```

## R77 stale codec-state recovery

Two back-to-back 15-second loud-tone requests completed every Media Kit
callback after the headphones were unplugged, but the internal speakers
remained silent. The live driver report isolated a codec-state failure rather
than an SST transport failure:

```text
driver software route          headphone
driver software playback       enabled
A_JD_CTRL1                      0x0200
I2S1                            0x8000
global clock                    0x0000
digital power 1                 0x0000
private patch 0x3d              0x2800
SST runtime                     5
firmware underruns              0
unknown interrupts              0
```

The codec values are RT5650 reset defaults. In particular, Terra's static
JD1 mode 2 bits were missing from `A_JD_CTRL1`; the driver nevertheless
interpreted the clear `0x0020` status bit as a newly inserted jack and moved
its stale software route to headphones. The previously proven R75 snapshot
had `A_JD_CTRL1=0x0202`, `I2S1=0x8123`, `GLB_CLK=0x4000`,
`PWR_DIG1=0x9800`, and private patch `0x3d=0x3600`.

Candidate `2026-07-30-r77-codec-reset-recovery-1` treats loss of the static
JD1 mode signature as proof that the hardware register file no longer matches
the driver's state. It invalidates the codec-only software flags and reruns
the complete checked RT5650 reset, patch, clock, mixer, power, jack, and output
sequence. The running SST firmware, DMA ring, and interrupt handler are not
changed.

The in-memory model now resets the codec during active unplugged-speaker
playback and verifies the restored private patch, serial clock, JD mode,
class-D power, route, bounded delays, and balanced I2C ownership. All codec
tests and the strict hrev59869 native build passed. The candidate driver is:

```text
SHA-256 05bd809fb611eee33e299c2c9967366fef4435f5243164259b066305778c4416
```

The candidate was installed with a timestamped backup. Its activation reboot
had not returned on either known network address when this entry was written,
so no firmware or playback test has yet been made against R77.

## R77 live recovery and silent-speaker isolation

The R77 activation did return and its codec reset recovery has now been
exercised twice without a kernel failure. The stable speaker-state report
after recovery was:

```text
codec initialized              yes
codec playback                 yes
codec reset recoveries         2
output route                   speaker
headphone amplifier            stopped
speaker amplifier              active
HP_VOL / SPK_VOL               0xd1d1 / 0x0c0c
AD_DA_MIXER / STO_DAC_MIXER    0x8080 / 0x1616
SPK_L_MIXER / SPK_R_MIXER      0x003c / 0x003c
SPO_MIXER                      0xd806
PWR_DIG1 / PWR_DIG2            0x9b01 / 0x0800
PWR_ANLG1 / PWR_ANLG2          0xe81a / 0x0204
PWR_MIXER / PWR_VOL            0x3002 / 0xc000
I2S1 / TDM1 / TDM4             0x8123 / 0x85a0 / 0x0123
GLB_CLK / PLL1 / PLL2          0x4000 / 0x0f03 / 0x3000
ASRC1 / ASRC2 / ASRC4          0x0c00 / 0x1111 / 0x0120
private class-D 0xa0           0xa0a8
SST runtime                    5
firmware underruns             0
unknown interrupts             0
```

Bounded Media Kit and codec-local speaker tones remained silent. This moves
the problem past stale codec recovery and SST transport. Headphone playback
already proves the serial clocks, firmware DMA, DAC1 playback path, and Media
Kit exchange implementation.

The retained electrical capture under
`out/playback-evidence/20260728_haptic_headphone_jack_prepared_pass8` provides
a second, independent boundary. The RT5650 haptic generator produced a
sustained 800 Hz line through the haptic to DAC R2 to stereo DAC R1 to
headphone path. The 800 Hz band reached -21.0 dBFS. The same local generator
was silent when routed through the documented speaker mixer and SPKVOL path.
The unresolved portion is therefore downstream of DAC generation: SPK MIX,
SPKVOL, the class-D stage, or the physical speaker connection.

### HWEQ, protection, and supply audit

R52 `rt5645_enable_hweq()` walks a zero-initialized `eq_param` allocation and
stops at its first zero register. Terra's UCM only names the CRAS userspace
`speaker_eq` DSP and never writes the codec's `Speaker HWEQ` control.
TERRA2/TERRA3 `dsp.ini` implements that name as CRAS DRC and EQ. Codec HWEQ
is consequently not a missing Linux initialization step.

The R52 speaker event changes only the class-D power bits, detector clock,
and optional HWEQ state. It does not program public registers `0x8c`, `0x8d`,
or `0x92`, the speaker limiter, or the class-D gain. A later generic Linux
speaker-protection update changes private `0x1c`, `CLSD_OUT_CTRL`,
`CLSD_OUT_CTRL1`, and `GEN_CTRL3` as one bundle. It is not present in the
pinned R52 Terra playback path. A guarded diagnostic applied and restored
that complete bundle without leaving changed state, but did not provide
confirmed speaker output. It is not suitable as a partial production fix.

The Linux codec also requests `avdd` and `cpvdd`, but Terra's ACPI codec node
provides no regulator mappings and the R52 ACPI platform declares full
regulator constraints. Those requests resolve to always-on dummy regulators
on this board. CPVDD is the headphone charge-pump supply; the class-D outputs
use separate SPKVDDL and SPKVDDR pins. There is no missing OS-controlled
speaker regulator or external amplifier GPIO in the Terra board sources.

The generic Depthcharge RT5645 boot-audio setup was also compared. It uses a
different PLL, serial format, and power policy, and no Terra board call site
enables it in the pinned R52 source. Terra's R52 SST machine driver remains
the authoritative clock and TDM model. The already proven headphone output
also confirms that Haiku's current clock values are operational.

### Next diagnostic boundary

Linux's public DAPM graph permits `DAC R1` to feed `SPOL MIX` directly. This
route bypasses both SPK MIX and SPKVOL while retaining the same DAC1, class-D
event, SPOL pin, and physical speaker. The normal live `SPO_MIXER=0xd806`
decodes as:

```text
DAC L1 to SPOL                 muted
DAC R1 to SPOL                 muted
SPKVOL L to SPOL               active
SPKVOL R to SPOL               muted
DAC R1 to SPOR                 muted
SPKVOL R to SPOR               active
```

The diagnostic-only helper now has a `--speaker-direct-dac1-left` mode. Under
mask `0xf005`, it requires the normal route bits `0xd004`, then applies direct
route bits `0xb005`. With the unrelated preserved bits this changes the live
register from `0xd806` to `0xb807`: the proven haptic to DAC1 R source feeds
only SPOL, both SPKVOL output legs are disconnected, and other mixer inputs
remain muted. The helper stops the local source and restores the exact
snapshot before returning.

If this path is audible, the fault is isolated to SPK MIX or SPKVOL. If it is
silent, the remaining boundary is the class-D output, speaker supply or
physical speaker wiring. No installed driver behavior is changed by this
diagnostic.

### Speaker channel and class-D transition order

Correction, 2026-09-05: the following R78 argument mistook requested DAPM
control state for a physical register write. R52's AUTODISABLE kcontrol
actually unmutes after the SPK amp callback, not before. See the
[source-level sequence correction](speaker_sequence_audit_20260905.md) and
its failing-before/passing-after regression results. Retain this section as
historical reasoning, not as the current hardware-order authority.

The final speaker register snapshot concealed one transition mismatch. Terra's
R52 UCM enables `Speaker Channel Switch`, register `0x01` bits 14 and 6,
before enabling the two DAPM `SPKVOL` switches in bits 15 and 7.
`snd_soc_dapm_put_volsw()` recalculates power as each DAPM switch changes, so
`rt5645_spk_event()` raises the class-D power bits only after the ordinary
speaker channel control is already unmuted and an SPKVOL branch is active.

Haiku previously kept both channel mutes asserted while raising class-D power,
then cleared the mutes as its last enable step. Although the final registers
matched Linux, the class-D power edge did not. The local candidate now clears
the ordinary channel mutes first, enables the speaker mixer and volume
supplies, opens the DAPM SPKVOL switches, then enables class-D power and the
detector clock. Failure cleanup remains bounded and begins by restoring both
mute layers.

The codec model records every transition from incomplete to complete class-D
power. It fails if either ordinary channel mute remains set or if both DAPM
SPKVOL branches remain closed at that edge. This covers initial speaker
startup, headphone removal, and codec-reset recovery rather than checking only
the final `SPK_VOL=0x0c0c` and `PWR_DIG1=0x9b01` values.

The local candidate build tag is
`2026-07-30-r78-speaker-ucm-order-1`. Its strict host build and complete
RT5650 register-model suite pass.

## R78 native build and loaded speaker pass

The same candidate passed the complete strict native build on hrev59869. The
target-side codec model printed `all RT5650 codec checks passed`, and the
installed driver SHA-256 is:

```text
40ea571fa31cfaa6f5447f03f7e45c0747be8e6fe21df506538875505ce62f84
```

The activation reboot loaded R78 from the USB boot volume. The read-only
verification confirmed the regular-file driver layout, `_KERNEL_`
dependencies, ACPI owner, stable Linux-lifetime mappings, IRQ 29 selection,
and exact firmware parser acceptance. No current-boot panic or page fault was
present.

An initial three-second Media Kit request ran before the guarded firmware
load. Its 597 producer callbacks completed, but the driver remained at
runtime state zero with SSP, route, and interrupt ownership disabled. Only
software-clock exchanges advanced. A Media Roster inspection then proved that
Terra was nevertheless the sole physical raw-audio output, the default output,
and connected to the system mixer. This pass was not a hardware speaker test.

The one guarded `safe-load` request accepted the exact 701,694-byte firmware
image with flags `0xc0300007`. Because the Media Kit output node was already
connected, it continued directly to runtime state 5 with SSP, route, stream,
and IRQ 29 active. The unplugged jack classified as absent and selected the
speaker route.

One three-second loud 440 Hz request then completed 600 callbacks and 144,000
frames. Its in-tone report showed:

```text
output route                     speaker
speaker amplifier                active
SPK_VOL                          0x0c0c
PWR_DIG1 / PWR_VOL               0x9b01 / 0xc000
hardware period interrupts       6848
nonzero producer periods          188
nonzero bytes in current period   960
ring minus hardware bytes        1920
firmware underruns                   0
unknown interrupts                   0
BCLK / frame sync / TXD          both states observed
```

At the end of the request, the driver had counted 601 nonzero producer
periods. Every codec route, power, serial, PLL, and ASRC register retained its
expected Linux-equivalent value, and no codec failure or reset recovery
occurred. The audible result still requires the listener's confirmation. The
durable target logs are:

```text
/boot/home/terra_r78_speaker_loaded_pass1.tone
/boot/home/terra_r78_speaker_loaded_pass1.middle
/boot/home/terra_r78_speaker_loaded_pass1.after
```

## R79 through R81 class-D audit

R79 temporarily applied the later generic Linux RT5650 speaker-protection
bundle: private `0x1c=0xfd70`, `CLSD_OUT_CTRL` protection bits `0x00c0`,
`CLSD_OUT_CTRL1=0x4059`, and a persistent detector clock. The machine stayed
stable, but synchronized microphone capture found no coherent output. This
bundle postdates the pinned Terra R52 driver and was removed rather than
retained as an unproven production change.

R80 restored the exact R52 class-D event and protection state:

```text
private 0x1c                  0xfd20
CLSD_OUT_CTRL                 0xa0a8
CLSD_OUT_CTRL1                0x0059
GEN_CTRL3 while speaker on    0x0200
```

The R80 driver completed 920 playback periods with no underrun or unknown
interrupt and no kernel failure. A synchronized five-second, 440 Hz room
capture contained no coherent 440 Hz line.

R81 removed three generic probe writes which the pinned R52 Terra driver does
not perform: `PWR_ANLG1=0x0002`, `IL_CMD3=0x6728`, and private `0x3a=0x0000`.
Preserving the R52 reset state changed the active analog power result from
`0xe81a` to the expected `0xe8da`. Live hardware reported `IL_CMD3=0x6724`
and private `0x3a=0x0002`, confirming that these fields are not fixed reset
constants in practice and should not be overwritten by the Terra port.

The R81 normal playback route remained stable with the exact expected speaker
registers and no SST transport errors. Neither a loud five-second 440 Hz tone
nor a 15-second 250 Hz to 5 kHz sweep produced a coherent acoustic trace in the
room microphone. The sweep completed 2,999 callbacks and 719,760 frames while
all class-D state remained unchanged.

## Final board and class-D boundary audit

The pinned Strago coreboot GPIO table keeps `SATA_GP0` high and assigns all
four SSP2 pads to their native functions. It exposes no speaker-amplifier GPIO.
The pinned ACPI codec node contains the RT5650 and its jack interrupt only.
There is consequently no omitted board-level amplifier-enable action in the
Linux model.

Read-only live inspection during R81 speaker playback found:

```text
SPK_FUNC_LIM             0x3333
class-D over-current     0x0007
class-D output mode      0x0000
PV detection and gain   0x0000
CLSD_OUT_CTRL            0xa0a8
CLSD_OUT_CTRL1           0x0059
```

These are the R52/reset values. Terra Linux does not change the limiter,
over-current detector policy, output mode, PV detector, or automatic gain.
Enabling any of them on Haiku would therefore be a speculative hardware write,
not a Linux-equivalence correction.

A raw-I2C haptic pass also routed the codec-local 800 Hz generator through
DAC L2, SPK MIXL, SPKVOL L, and SPOL at the Linux UCM 0 dB setting. The codec
accepted the one-shot command and reported its busy state, but the synchronized
microphone capture contained no 800 Hz line. That pass coincided with one
driver reset recovery because the raw helper was outside the driver's codec
semaphore. Its negative acoustic result is useful but not the clean final
boundary test.

R82 moves the same source-backed route into the kernel codec owner. The
one-shot ioctl holds the codec semaphore for the complete test, refuses any
route other than an already active R52 speaker state, uses no SST or raw MMIO,
and restores every changed codec register. The register model verifies the
exact active route, a total 2.66-second bound, exact restoration, headphone
rejection, balanced I2C ownership, and rollback after an injected write
failure. Haiku's strict native build passed all checks. The installed R82
driver has SHA-256:

```text
eb0c070737c1e22ad75ff64ab1144f6bef400ec2bcb81040e48862cc8164acbb
```

The first reboot after installation had not returned to the network when this
entry was written. No R82 self-test or firmware request had been issued.

## R82 serialized self-test result

After the machine was manually restarted, R82 passed the complete read-only
deployment verifier. One hash-checked `safe-load` reached runtime state four.
A one-second Media Kit request then established runtime state five and the
exact unplugged-speaker route before the diagnostic ioctl was permitted.

The serialized self-test completed in 2,747,762 microseconds. The driver
confirmed the retained haptic fields and busy state:

```text
HAPTIC_CTRL1 readback       0x1888
HAPTIC_CTRL2 busy/duration  0x4c80
self-test count             1
self-test status            B_OK
```

Every route, power, clock, private patch, and class-D register was restored to
the pre-test R52 state. SST completed 891 period interrupts with zero underrun
and zero unknown messages. No kernel panic or page fault occurred.

The synchronized 17.97-second room capture is
`diagnostics/terra_r82_serialized_self_test_roommic.wav`. Its strongest 800 Hz
half-second bin was `-70.2 dBFS`, with no time-coherent 800 Hz line. The 440 Hz
route-prime tone was also absent. The spectrogram is
`diagnostics/terra_r82_serialized_self_test_roommic_spectrum.png`.

The jack worker performed one reset recovery immediately after the self-test.
Because the codec semaphore excluded every concurrent driver I2C operation,
this disproves the earlier theory that the raw helper's recovery was merely an
I2C race. The haptic operation or its restoration transiently disturbs the
reset-sensitive jack-mode field. The ioctl remains dormant and must not be
repeated as a normal speaker test until that side effect is understood.

The remaining boundary is outside the source-backed software route. Headphone
output already proved the SST, SSP, PLL, DAC1, and codec supplies. The haptic
generator separately proved a codec-local DAC source. Both normal and direct
speaker paths are silent with exact R52 class-D state, and Terra exposes no
external amplifier GPIO. The next meaningful action is a powered-off physical
inspection of the separate speaker connector, speaker assembly, SPKVDD rail,
or SPOL/SPOR switching waveform.

## 2026-08-09 focused R82 speaker revalidation

The target had remained stable for more than four days with the exact R82
driver and firmware artifacts:

```text
terra_sound SHA-256   eb0c070737c1e22ad75ff64ab1144f6bef400ec2bcb81040e48862cc8164acbb
firmware SHA-256      5f79292e95e16f3cd708dbab0317951d17728cdeadaf3317f05003bd115213ee
firmware validation  accepted, 701694 bytes
current-boot faults  none
```

The clean boot was still at runtime state zero, so one previously proven
`safe-load` was followed by one bounded five-second 440 Hz speaker request.
The producer completed 1,001 callbacks and 240,240 frames. Its in-tone report
showed:

```text
output route                  speaker
speaker amplifier             active
nonzero active-period bytes   960 of 960
active-period checksum        0x257afd50
hardware period interrupts    537, then 1089 after the tone
firmware underruns            0
unknown interrupts            0
TXD activity                  both states, 346 transitions
```

The RT5650 retained the expected R52 route, power, serial, PLL, ASRC, and
class-D values. No panic, page fault, debugger entry, Media Kit crash, or hard
lock occurred.

The simultaneous 13.985-second room-microphone capture contained no bounded
440 Hz line. Ignoring the initial recorder transient, its strongest 440 Hz
half-second window was about -98.3 dBFS and was weaker than its neighboring
bins. The retained evidence is:

```text
out/playback-evidence/20260809_focused_speaker_pass1
room-microphone.wav SHA-256 CD115A0864005B2F9AFD1ECF1790DBB9EB04C0AF653F0A89CBC15557EA007C56
```

This independent pass reproduces the existing boundary and does not justify
another codec or SST write. The next discriminating test remains a known-good
Linux speaker check or powered-off inspection of the speaker connector,
speaker assembly, SPKVDD rail, and SPOL/SPOR waveform.

## 2026-08-09 hardware-mixer boundary correction

The Chromebook's internal speakers are known to work under both Linux and
Windows. That evidence supersedes the earlier physical-speaker conclusion.
The silent Haiku path must still contain a software-visible codec state or
sequence difference, even though the public R52 register snapshot agrees with
Linux.

A second hardware-mixer audit found no omitted UCM control. The three SST gain
controls set to 80 percent by Terra's Linux UCM resolve to raw gain zero, and
the Linux `Switch off` values mean that those gains are not muted. Haiku
already sends left and right gain zero with the same 50 millisecond ramp. The
RT5650 active-low mixer switches, speaker volume, speaker output mixer,
class-D ratio, and DAPM power bits also match the pinned Linux driver and UCM.
Haiku currently publishes no `multi_audio` mixer controls, but the fixed codec
route is programmed directly and is not dependent on a missing Media Kit
volume control.

The next candidate therefore adds one discriminating mixer-bypass diagnostic.
It uses the Linux DAPM route:

```text
Haptic Generator -> DAC R2 -> Stereo DAC MIXR -> DAC R1 -> SPOL
```

This route bypasses both `SPK MIXL` and `SPKVOL L`, while retaining the same
codec-local source, DAC1, class-D stage, and physical speaker pin. The ioctl is
owned by the driver codec semaphore, starts only from the exact active Linux
speaker state, makes no SST, SSP, DMA, firmware, or raw-MMIO change, and
restores every touched register.

The host register-model test passed every RT5650 check. It verified the exact
direct route, one haptic trigger, a 2.26-second total bound, balanced I2C bus
ownership, and byte-for-byte restoration of all public and private registers.
The candidate was not installed or run on hardware. FTP data transfers timed
out and target-initiated HTTP/raw-TCP connections did not reach the
workstation, while sshd remained excluded because of its known hrev59869
teardown panic. The installed R82 driver was left unchanged.

## 2026-09-04 R84 offline safety and speaker-state review

The next local candidate is R84, `2026-09-04-r84-speaker-state-safety-1`.
It has not been built natively, installed, or tested on hardware. The current
lockup-investigation freeze remains in force.

The [source review](driver_source_review_20260904.md) records new user-address
checks, corroborated codec-reset detection, retained output-switch errors,
safe diagnostic rollback, and a no-additional-I2C speaker snapshot verdict.
The offline suite passed all 499 individually injected preparation/self-test
transfer failures, plus boundary and targeted regression tests.

The earlier R82 reset-recovery counter proves that the worker entered its
recovery branch, not that the entire codec had reset. That branch tested only
one jack-mode field. R84 requires independent I2S, PLL, and digital-power reset
defaults before recovery, and preserves a mode-only disturbance as an error
without resetting the active codec. This does not resolve the cause of the
original field disturbance or justify repeating the haptic test.

Speaker sound is still unverified. No newly justified R52 mixer or class-D
value was identified, and no speculative hardware programming was added.

/* end of linux_haiku_equivalence_audit.md */
