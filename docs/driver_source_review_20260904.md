# Terra driver source review, 2026-09-04

## Status and scope

R84 is a local source candidate with build tag
`2026-09-04-r84-speaker-state-safety-1`. It has not been built with the native
Haiku headers, installed, or tested on hardware. This review made no remote
connection and changed neither USB nor eMMC. The last recorded installed
driver remains R82; that is recorded history, not a new live identity check.

The user's lockup-investigation gate still applies. Package activation,
cleanup, deployment, and playback remain frozen until the next read-only
diagnostic pass classifies the latest failure. See
[the upgrade audit](haiku_beta6_upgrade_audit.md#lockup-classification-and-diagnostic-freeze).

This pass reviewed firmware parsing and MMIO boundaries, SST interrupt/IPC
ownership, stream-buffer lifetime, multi_audio user copies, codec sequencing,
jack switching, diagnostic rollback, and the build/staging gates. It is not
a proof that every hardware state or kernel scheduling interleaving is safe.

## Reference basis

The board-specific baseline remains ChromiumOS R52 kernel commit
`72862e82e8292ef7a71217fa974779a1289d1391`, with Terra board-overlay commit
`fa240298fbf4b26fbd2824ac1254188b704f56d6`. Relevant local files are the R52
`rt5645.c`, `rt5645.h`, `rl6231.c`, `cht_bsw_rt5645.c`, SST loader/platform
sources, and Terra UCM `HiFi.conf`. Exact locations and reference precedence
are in [the reference matrix](terra_sound_reference_matrix.md).

The [BSD/Haiku audit](bsd_haiku_equivalence_audit.md) supplies transferable
lifetime and interrupt rules, not a second board-equivalent codec driver.
HDA and catpt register constants are not applicable to Terra's `808622A8` SST
device. Current upstream Linux [rt5645.c](https://raw.githubusercontent.com/torvalds/linux/master/sound/soc/codecs/rt5645.c)
was also inspected as a secondary reference; it does not replace the pinned
board baseline.

## Findings fixed

### 1. User-copy fault handling was not an address-permission check

Haiku's `user_memcpy()` checks for invalid range crossings and catches faults.
It also accepts kernel-to-kernel copies. Passing a nested multi_audio pointer
straight to it therefore allowed a caller-supplied kernel address to reach
the copy routine. This was a concrete kernel-memory access flaw, not evidence
that it caused any particular photographed crash.

`TerraUserCopy.h` now validates the user side of every driver copy, including
nested channel arrays, enable bits, buffer rows, ioctl structures, report
destinations, and firmware payloads. It rejects null/low-hole addresses,
kernel and noncanonical addresses, and overflowing/cross-boundary extents
before calling `user_memcpy()`. Valid but unmapped user buffers still use
Haiku's fault handling.

The checked bounds are the x86-64 `USER_BASE` and `USER_TOP` in the local Haiku
`headers/private/kernel/arch/x86/arch_kernel.h`: `0x100000` through
`0x7fffffdfffff`. They are intentionally target-specific. The standalone SDK
does not supply the generated architecture dependencies needed by `kernel.h`.
Recheck these bounds for a new architecture or changed virtual-memory layout.

### 2. A single jack-mode mismatch could cause a destructive codec reset

The old worker treated lost mode bits in `A_JD_CTRL1` as proof of a complete
codec reset. The R82 diagnostic recorded one such recovery, but did not capture
independent reset evidence at that instant. The prior full-reset model test
could not distinguish an isolated mode disturbance from a real reset.

R84 requires three independent registers to match Linux reset defaults before
automatic recovery: `I2S1=8000`, `PLL_CTRL1=0000`, and `PWR_DIG1=0300`. An
isolated mode mismatch returns `B_BAD_DATA`, retains the current output, and
does not interpret the suspect status bit as a physical jack edge. A failed
corroborating I2C read cannot authorize recovery. A complete modeled reset
still recovers through the existing initialization sequence.

`codec_reset_check` reports the mismatch count, last read-pass status, and
register evidence. Its values are complete only when its status is `B_OK`.
This corrects the reset decision; it does not explain why R82's jack-mode
field changed or establish that the old recovery was definitely unnecessary.

### 3. A failed output transition could subsequently report success

The no-retry policy correctly avoids repeating a failed analog sequence every
250 ms. However, the next unchanged jack poll returned `B_OK`, even though
the route remained disabled. An already-powered `prepare_playback()` could
also return success after that failure.

Both paths now retain the failed transition status. The original failing
stage/register/value is saved before shutdown can overwrite the I2C evidence.
The common path remains powered under the existing policy so a later physical
jack edge can attempt a fresh transition. A failed identity reconfirmation
also clears the stale `confirmed` flag.

### 4. Speaker diagnostics could hide failed restoration

The restoration loop already attempted multiple writes, but later successful
writes could replace the register evidence for the first failed restoration.
The codec could remain marked active despite an incomplete route restore.

R84 retains operation and restoration failures independently. On restoration
failure it attempts the complete bounded power-down, invalidates initialized
state, and requires full initialization on the next explicit start. Exhaustive
single-transfer fault injection exposed a further cleanup gap: diagnostic
DAC2 and mono-filter power could survive failure to restore `PWR_DIG1/2`.
Shutdown now clears those resources as well as the production path.

The diagnostic refuses an already-busy haptic generator, even if its write-one
trigger has self-cleared. Persistent bus failure can still prevent physical
shutdown; software does not claim to overcome an unresponsive device. The
diagnostic remains excluded from routine playback testing.

### 5. Speaker configuration needed a bounded, interpretable verdict

`terra_rt5650_check_speaker_path()` examines the existing snapshot with no
additional bus transactions. It checks 21 owned clock, route, mute, bias,
PLL, mixer, volume, and class-D conditions. `codec_speaker_path` reports the
first failed register, mask, expected value, and actual value.

This checker covers the normal fixed R52 speaker path, not an experimental
diagnostic route. It returns an unavailable status if snapshot acquisition
fails or the selected route is not speakers. Even `B_OK` explicitly retains
`acoustic_output=unverified`. Static register values cannot prove supply-rail
behavior, analog settling, switching waveforms, or audible output.

## Broader audit results

| Area | Result and retained constraints |
| --- | --- |
| Firmware input | Full request copied to kernel-owned memory before parsing; exact image size and block extents remain enforced. No new loader mode was enabled. |
| MMIO | Preserve lifetime-owned ACPI mappings, reset-before-copy gating, and explicit 32-bit firmware stores. No generic byte copy to SST memory or new raw register writes. |
| Kernel ABI | Preserve `-mno-red-zone`, kernel export linkage, and native disassembly gate. Host tests do not validate these ABI requirements. |
| IRQ and IPC | Preserve one SST transaction owner, short IRQ-side locking, and separation of firmware init polling from the runtime handler. No codec I2C operations added to interrupt context. |
| DMA lifetime | Preserve DROP/FREE or confirmed DSP reset before releasing firmware-visible memory. Retain allocations when firmware ownership cannot be disproved. |
| Codec locking | Codec semaphore protects complete sequences and private index/data access; a bus lock around one transfer is insufficient. SST lock precedes codec lock when both are needed. Corrected stale snapshot comments that named only the SST lock. |
| Worker teardown | Existing stop-and-join precedes codec-state destruction. The local kernel's `wait_for_thread()` passes flags zero, so it is not the interruptible userspace wait variant. No speculative retry/timeout change made. |
| Speaker sequence | R52 active-low mixer switches, RC-clock-assisted speaker-volume writes with 200 ms settle, and class-D power/detector ordering remain intact. No newly justified mixer value was found. |
| Staging | New header and boundary test included in both source manifests. Build/install/verify scripts agree on R84. Native build runs both offline tests before an artifact can pass. |

## Verification performed locally

Run `tests/run_host_tests.ps1` from PowerShell with `g++` available. The harness
uses checked-in minimal test headers, optimized C++17 compilation, strict
conversion/format warnings, and `-Werror`. Test executables
go under `build/tests/source-review`; neither test accesses target hardware.

Results:

- 193 headphone preparation transfer failures injected individually: passed.
- 172 speaker preparation transfer failures injected individually: passed.
- 76 normal self-test transfer failures injected individually: passed.
- 58 mixer-bypass transfer failures injected individually: passed.
- Additional simultaneous operation/restoration failure: both errors retained,
  playback disabled, diagnostic DAC and amplifier power removed in the model.
- Complete reset, isolated jack-mode disturbance, failed corroborating reads,
  busy-generator rejection, identity failure, route-failure latching, and
  speaker-state localization regressions: passed.
- Twelve user-address boundary cases in both directions, plus propagation
  of unmapped-user errors: passed.
- Shell syntax checks, PowerShell staging-script parse, and tracked
  `git diff --check`: passed.

The fault matrix injects 499 single-transfer failures. It models a transfer
returning failure before changing the register, not arbitrary partial writes,
permanent bus loss, interrupt timing, or electrical behavior.

A supplementary Cppcheck warning/performance/portability pass over all five
driver translation units completed without diagnostics using local analysis
stubs. Those stubs model the Windows host widths and are not a native Haiku
ABI declaration. The separate style pass noted existing scope suggestions,
callback-const suggestions, defensive overflow tests, and diagnostic branches
excluded by the production firmware gate. These are not evidence of a clean
native build, and the defensive checks were not removed to silence them.

## Remaining speaker and stability gates

Speakers are still unproven on Haiku. The reported Linux/Windows success
prevents treating silent Haiku playback as proof of failed speaker hardware.
These fixes make state loss and failures explicit; they do not establish that
one of them is the original cause of speaker silence.

After the read-only lockup diagnosis is complete, build R84 with the installed
Haiku headers and run the existing ABI, dependency, identity, and offline-test
gates. Only then use the guarded deployment and non-hardware verification
workflow. The first playback pass should be the already-established bounded
PCM tone with one captured report and synchronized acoustic recording. Do not
automatically repeat a silent test or invoke the haptic diagnostics.

If the new speaker-path verdict identifies a mismatch, compare that field
and its transition to the pinned Linux sequence. If all checked fields match
but sound remains absent, the next useful evidence is an equivalent live
Linux speaker-state/sequence capture on this same machine. Do not infer full
functional equivalence from a register-model pass or replace the evidence
with further guessed class-D, GPIO, or gain writes.

## Subsequent installation and activation

The user's later explicit installation request authorized the driver-only
deployment. R84 passed the native hrev59869 build, both offline tests, kernel
dependency checks, the no-red-zone disassembly gate, and artifact hashes. It
was installed on USB with verified backups, then activated by reboot. The
September 5 read-only check confirmed the live R84 tag, attached modules,
successful Media Kit buffer setup, and an idle stream after over eight hours
of uptime. See [the installation record](driver_install_20260904_r84.md).
These checks do not prove speaker output or resolve the historical hard locks.

/* end of driver_source_review_20260904.md */
