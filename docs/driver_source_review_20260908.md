/*
    Project: Haiku Terra Sound
    File: driver_source_review_20260908.md
    Purpose: Record the R86 source review and remaining speaker investigation.
    Responsibilities: Separate reproduced defects, source comparisons, local
        validation, historical hardware evidence, and measurements still needed.
    This file intentionally does not claim a native build or audible speakers.
*/

# Terra driver source review, 2026-09-08

## Result and target state

This records the R86 pass. The [subsequent deeper review](driver_deeper_review_20260908.md)
documents the current R87 candidate and additional evidence.

The audio source candidate for this pass was `2026-09-08-r86-shutdown-diagnostics-1`.
The review reproduced and fixed incomplete codec cleanup, lost shutdown error
evidence, and a subsequent stop incorrectly returning success without trying
the unfinished shutdown. Final close and force-stop now shut down the analog
outputs before stopping their transport. Speaker diagnostics cover additional
source, gain, slot, and clock fields. Build/install helpers were also corrected.

A separate PCH I2C controller candidate fixes a reproduced endless timeout
loop and several interrupt/completion defects. It is deliberately outside the
audio build/install manifest and needs its own native validation.

The speakers remain unresolved. The last recorded target result is
[R85 on September 5](driver_install_test_20260905_r85.md). It showed a valid
speaker configuration and active PCM transport, but no coherent 440 Hz tone
in the microphone recording. This review made no target changes, firmware
loads, or playback attempts. TCP connections to SSH and Telnet failed at both
recorded addresses, `192.168.250.3` and `192.168.250.182`. A request for the
current target address/power state was sent during the review. There is also
no configured local Haiku jam/buildtools installation available for a native
build. R86 is source-tested, not a verified installed release.

## Source and evidence coverage

The working tree already contained extensive changes and untracked driver
files. They were preserved. This is a focused review of the audio path and
its dependencies, not a claim to have audited every file in the complete
Haiku or Linux repositories.

| Area | Sources examined and purpose |
| --- | --- |
| RT5650 | Complete focused codec implementation and header: reset/probe patch, PLL/DAI, mixers, supplies, combo-jack classification, depop, speaker events, reset recovery, self-test restoration, and error paths. |
| SST and multi_audio | Firmware parser/load boundaries, lifetime mappings, IRQ/IPC ownership, stream allocation/start/drop/free, buffer exchange and user copies, final close, force-stop, jack worker, report state, and LPE resource validation/diagnostic sampling. |
| Board-matched Linux | R52 `rt5645.c`, `rt5645.h`, machine driver `cht_bsw_rt5645.c`, and DAPM control/sequence behavior; Terra UCM routing and volume policy. The existing SST and BSD comparison notes were checked against the relevant local code. |
| Firmware and board support | R52 depthcharge RT5650 setup, coreboot Braswell LPE and Intel Strago/Terra GPIO configuration. These help distinguish firmware-initialized routing from audio-driver responsibilities. |
| Haiku dependencies | PCH I2C transfer and interrupt code, its initialization/teardown, I2C bus/device locking interfaces, condition-variable API, Media Kit multi_audio buffer-cycle handling, and kernel delay semantics. |
| Ancillary tools | Maintained source/build/install/verify workflow, old standalone builder and installer, firmware-copy helper, Media Kit tone generator, capture analyzer, Linux snapshot collector, and legacy raw codec setup. |
| Other references | Current upstream Haiku PCH I2C and Linux DesignWare/RT5645 sources as secondary comparisons. Available Windows material is metadata/binaries, not equivalent source; the BSD audit supplies no second native Terra RT5650 implementation. |

Local reference revisions:

| Reference | Commit |
| --- | --- |
| ChromiumOS R52 kernel | `72862e82e8292ef7a71217fa974779a1289d1391` |
| Terra board overlays | `fa240298fbf4b26fbd2824ac1254188b704f56d6` |
| R52 coreboot | `16c7b5486befd73c3e31624970ba1c97e526676f` |
| R52 depthcharge | `bc81edff82fb19a7b905efd415847d3476e2661f` |
| Local Haiku checkout | `5eb6e9a77e46a0e809f12fd3c636aa77d10ea7be` |

The current audio source is under `haiku_overlay`. The old copy staged in
the Haiku checkout is substantially behind and lacks the focused codec file.
It was not overwritten during this review. The maintained source package
reads from the overlay directly.

## Codec corrections

### Incomplete shutdown and failure attribution

A checked write consists of a write followed by a readback. A successful
write followed by a failed read still changes hardware. Fault injection
demonstrated that the temporary speaker-volume clock in `MICBIAS` could
remain on after this failure. Combo-jack boost could also survive cleanup.
The previous stop function then returned success when `playbackEnabled` or
`initialized` had already been cleared, even though shutdown was incomplete.

Full power-down now releases combo-jack state and clears the temporary clock
as well as the existing playback and diagnostic supplies. Every cleanup
level retains the first failing status/register/value across later writes.
Failed headphone depop retains the sequence-started flag for an explicit
shutdown retry.

New `shutdownPending` state blocks preparation until an explicit stop finishes
the failed cleanup. Failed shutdown invalidates initialization, so a later
start rebuilds the codec state after cleanup succeeds. The report exposes
`codec_shutdown` with pending/status/register/value and labels amplifier state
unknown during incomplete shutdown. Successful later writes cannot make the
failed sequence look successful. A physical jack transition whose output
cleanup also fails escalates to full power-down.

The cleanup sequence makes a finite number of attempts and does not retry on
each jack poll. Its elapsed time still depends on the underlying I2C call
returning. The installed controller cannot be assumed to provide bounded
latency; this is why the separate PCH timeout finding matters.

### Transport lifetime during analog shutdown

Final close previously removed the route and SSP before powering down the
codec. Force-stop dropped the stream before headphone depop. Both now stop
the codec while the transport is still present, retaining the operation-lock
then codec-lock order used at startup. IRQ removal still precedes polling
DROP/FREE, so the interrupt handler and polling cleanup do not consume the
same IPC completion.

An I2C error does not prevent an attempt to stop DMA. Route/SSP teardown is
deferred if analog cleanup fails. DMA memory is released only when firmware
stream ownership has been cleared. This corrects a lifecycle ordering issue;
it is not evidence that shutdown caused the earlier cold-start silence.

### More complete speaker configuration checks

The existing snapshot checker now has 29 conditions, up from 21. The added
conditions verify:

- RT5650 DAC wire-slot selection in register `0x7a`, the correct RT5650
  register rather than RT5645's similarly named `0x79`;
- the ADDA clock predivider;
- IF1 as the DAC1 source, with ADC loopback excluded;
- DAC1 digital gain;
- exclusion of unintended sources in both speaker mixers;
- speaker-volume gain and class-D gain selection.

These checks use already captured registers and add no I2C transactions.
They do not alter normal gain, private register patches, or routing defaults.
The corresponding values in the saved R85 speaker report also match, so
these particular fields do not explain that recording's silence.

## Separate PCH I2C candidate

The local Haiku `pch_i2c.cpp` repeatedly waits inside `while (busy == 1)`.
Its timeout branch logs the failure and goes around again without clearing
busy or breaking. A lost/missing STOP can therefore keep the caller in the
kernel forever. The host test reproduces this with the original production
function, terminating after the seventeenth repeated timed-out wait.

The same file writes to DesignWare `IC_CLR_*` registers in its interrupt
handler, although these acknowledge on read. Linux's
[DesignWare interrupt implementation](https://raw.githubusercontent.com/torvalds/linux/master/drivers/i2c/busses/i2c-designware-master.c)
uses the individual read-to-clear registers and handles TX abort before
normal completion. The
[current upstream Haiku implementation](https://raw.githubusercontent.com/haiku/haiku/master/src/add-ons/kernel/busses/i2c/pch/pch_i2c.cpp)
was also inspected. Its condition-variable organization has changed since
the local revision, so it is not an interchangeable source file for this tree.

The candidate:

- uses one absolute deadline for write completion and breaks on wait failure;
- subscribes before unmasking interrupts and rechecks state before waiting;
- acknowledges interrupt latches by reading them;
- propagates TX abort to the read/write/completion waiters, including an abort
  arriving with STOP;
- masks interrupts and clears software ownership on completed error paths;
- reports failed controller enable/disable operations;
- removes an enabled TX_EMPTY interrupt that had no active transmit waiter;
- validates transfer pointers, parent-driver acquisition, and register mapping;
- masks delivery before the existing interrupt-handler removal at teardown.

Artifacts are the overlay source and
[`pch_i2c_bounded_transfers_20260908.patch`](../patches/haiku/pch_i2c_bounded_transfers_20260908.patch).
The patch applies cleanly with `git apply --check` to the pinned local tree;
it was not applied there or installed. The normal audio package excludes it.

This is a focused transfer/interrupt candidate. The existing general-purpose
long-write FIFO handling, SMBus block behavior, read STOP completion semantics,
and ACPI child-resource edge cases need separate coverage before treating it
as a complete controller repair. The native module's attachment/ABI and real
interrupt scheduling have not been tested. No evidence ties this defect to
the historical VM/KDL failures or proves it caused the silent R85 playback.

## Ancillary corrections and boundaries

`build_haiku_audio_driver.ps1` now checks jam's exit status before selecting
an output file. Previously a failed build could fall through to a stale
artifact. The maintained native shell build already uses failure gates.

`install_haiku_audio_driver.ps1` was an obsolete single-binary path that could
install a legacy driver alongside the device-manager driver. Those instances
have independent locks while controlling the same SST hardware. It now
stops before any target access and directs callers to the maintained workflow,
which installs and verifies the codec driver and LPE owner together.

`terra_sst_firmware_copy.cpp` rejects a file whose length differs from the
driver's required 701,694-byte image before allocating its contents or opening
the device. It also saves `write()`'s errno before `close()` can replace it.
The kernel still owns firmware parsing and validation; length alone does not
authenticate or validate the image.

The old raw `terra_rt5650_setup.cpp` and experimental codec helpers bypass the
production codec sequence lock and may apply different register policy.
They are not substitutes for the driver's serialized playback/self-test API
and must not run concurrently with it. The maintained workflow does not
execute these experiments. Firmware load, playback, suspend/resume, capture,
and a general mixer implementation were not added to this revision.

## Verification and retained artifacts

| Check | Result |
| --- | --- |
| Expanded tests against pre-fix codec | 232 failed checks reproduced cleanup/state/evidence problems. |
| Final codec suite | Pass: 199 headphone preparation, 175 speaker preparation, 76 normal self-test, 58 bypass self-test, 72 headphone shutdown, and 61 speaker shutdown transfer faults; 641 total. Existing sequence, reset, transition, and new snapshot checks also pass. |
| User-copy boundary tests | Pass. |
| Original PCH transfer function | Reproduced repeated timeout; retained failure log. |
| Candidate PCH transfer functions | Pass: missing/early/late STOP, abort plus STOP, spurious wakeups, ready/read-timeout cases, enable failure, argument checks, interrupt acknowledgement, and ownership cleanup. |
| Main driver host syntax | Pass with strict warnings and a documented local Haiku stub adapter. This is not native ABI validation. |
| Static analysis | Configured cppcheck run passed for the audio driver directory and firmware/tone/speaker helpers. Haiku format macros were supplied by the local adapter; earlier configuration failures are retained in the logs. |
| Firmware helper | Strict host compile passed; empty file rejected before device access. |
| PowerShell and shell syntax | Changed PowerShell entry points and maintained workflow parsed; build/install/verify shell scripts pass `bash -n`. |
| Source bundle | Offline Pack succeeded; all 19 files match the current sources after line-ending normalization. |
| PCH patch | `git apply --check` passed against the local Haiku checkout. |

Codec tests use a register model, not silicon. In particular, simplified reset
defaults and mock I2C timing do not establish analog settling, PLL lock, or
controller electrical behavior. PCH tests compile the actual extracted
transfer functions; they do not compile native module registration or emulate
all hardware/scheduler interleavings.

Logs and the initial driver/tests/workflow backup are under
`out/source-review-20260908`. The backup `before-source.zip` has SHA-256
`D4F3ED67BA2EAEEBF1C68F01E9B1694DB2FFF84506B3E1D6FAD9547CDB2EDE3D`.
The two old PowerShell entry points were backed up separately there.

The normalized audio source archive is
`out/haiku-lpe-owner5/20260908_224020-Pack/source-bundle.tar.gz`, SHA-256
`EAE696A4605184448F13FDE8E816B035B941D822CBF4893B6374C3E6EE1CC67B`.
It contains source, tests, and build/install/verify scripts, not native binaries.
All audio build identity gates now expect the R86 tag.

## What will distinguish the remaining speaker fault

The saved R85 test had 216 hardware exchanges, no underruns, 213 nonzero PCM
periods, a roughly 447 ms preparation sequence, and matching normal speaker
registers. Its recording had no coherent 440 Hz signal. Those observations
establish software progress and configuration; they do not establish a
correct serial waveform or a powered, switching speaker output.

The reference review found no source-backed missing external speaker-enable
GPIO. Terra uses the RT5650's internal class-D path. Coreboot pad/MCLK state
and sampled pin activity cannot decode audio words or prove PLL lock. The
earlier AUTODISABLE and supply-order corrections are already in R85; repeating
them is not a new explanation. See the
[R52 sequence audit](speaker_sequence_audit_20260905.md) for that history.

The speakers are known to work under Linux and Windows, as recorded in the
August 9 correction in `linux_haiku_equivalence_audit.md`. That constraint
supersedes a physical-speaker diagnosis and keeps the Haiku software path as
the primary investigation. An R52 source comparison is not a trace from that
working Linux installation.

Once target access returns, the useful sequence is:

1. Preserve current boot/log/module identity and classify any intervening
   failure. Build R86 with native headers and run its native codec tests before
   installation or playback. Keep PCH changes in a separate test cycle.
2. Capture a bounded 440 Hz headphone electrical result and unplugged speaker
   acoustic result on the same installed build, with matching reports and
   jack state. A historical headphone result from an older build is not a
   present-day positive control.
3. If headphones also fail, continue with the shared SSP/clock/DAC path:
   actual LRCLK/BCLK frequency and polarity, slot-aligned decoded samples,
   and codec clock behavior. GPIO transition counts alone cannot resolve it.
4. If headphones pass and speakers fail, compare the speaker branch's actual
   initialization and power transitions with the working driver. Class-D
   supply and output activity can locate the failed transition; matching
   final registers do not rule out a software sequencing difference.

These measurements are still outstanding. The local fixes are useful
independently, but none has yet been demonstrated to restore speaker output.

/* end of driver_source_review_20260908.md */
