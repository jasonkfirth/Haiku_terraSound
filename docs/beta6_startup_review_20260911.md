# Terra R91: Beta 6 startup and playback lifetime

Candidate: `2026-09-11-r91-beta6-startup-1`.
Scope: the Terra audio driver, its release workflow, and directly relevant
Haiku interfaces. No target access, installation or reboot was performed.
The user cannot provide access to the Beta 6 machine yet.

## Concrete defects corrected

### Ordinary playback could not initialize the DSP

R90's `terra_multi_ensure_pipeline()` required a running firmware image, but
no normal multi_audio operation loaded one. Every cold boot depended on an
external `safe-load` command. Without it, exchange used its fallback clock
instead of starting the DSP and codec pipeline.

R91 performs file I/O in `B_MULTI_GET_BUFFERS`, before the realtime exchange
loop. `TerraFirmwareFile.cpp` owns only file discovery and reading. The existing
complete-image parser, owned MMIO mappings, reset sequence, firmware copy and
initialization acknowledgment remain in `copy_sst_firmware_image()`.

The search order follows Haiku's system firmware convention, with the existing
Terra user installation as a final compatibility location:

1. `/boot/system/non-packaged/data/firmware/intel/fw_sst_22a8.bin`
2. `/boot/system/data/firmware/intel/fw_sst_22a8.bin`
3. `/boot/home/config/non-packaged/data/firmware/intel/fw_sst_22a8.bin`

The implementation obtains those base directories with `find_directory()`.
Only a missing file falls through to another location. A bad or unreadable
override is reported, rather than silently replaced by a lower-priority file.
The reader requires a regular 701,694-byte image, handles positive short
reads, rejects premature EOF and trailing data, closes the descriptor on all
paths, and transfers ownership of one allocation. It adds no persistent cache.

Each driver attachment permits one automatic file/load attempt. Failed resource
attachment can retry before that attempt begins. After an attempted load fails,
correcting the file and issuing the existing explicit `safe-load`, or reloading
the driver, is the recovery path. A running DSP takes precedence over the
failure latch. Conversely, an old successful autoload status cannot make setup
succeed after a later manual reload has failed and left the DSP stopped.
The reset function now clears the running state before its first reset write.
If readback fails, it reports the DSP as reset while retaining any DMA ownership
flags and pages until a successful stop/reset proves they can be released.
The startup fixture executes the actual reset function with failed mapping,
failed stall readback and successful stall cases.

Read-only diagnostic opens do not trigger autoload. Setup failure is returned
to Media Kit. The report adds `sst_firmware_autoload`, showing the attempted
flag, historical load status and selected path. Buffer setup stage 8 denotes
firmware initialization; earlier stage numbers are preserved.

### Open handles did not own their playback resources

R90 returned the same device pointer for every open and shut playback down only
when the aggregate open count reached zero. A diagnostic reader could therefore
keep DMA and a previous team's cloned PCM ring alive after the playback client
closed. A later client could encounter `B_BUSY` against that stale team.

R91 allocates a separate cookie per open. Successful PCM area setup assigns
that handle as the playback owner, including when a later descriptor copy
fails. Owner close performs teardown even while diagnostic readers remain
open. Diagnostic close leaves another handle's playback alone. Devfs's free
callback releases the cookie after I/O references have drained.

Buffer exchange and force-stop require the owner handle and the team into which
the PCM area was cloned. Competing opens cannot replace a ring, advance its
clock, or stop another client's stream. Repeated GET_BUFFERS while running is
rejected. All setup diagnostics and user copies now run under the SST operation
semaphore, matching report and shutdown synchronization.

DROP/FREE failures still retain DMA pages. Owner close clears its cookie pointer
even on failure, and another open cannot claim an orphaned allocated stream.
This avoids both a dangling cookie and reuse of memory still owned by firmware.
Mutating diagnostic firmware commands return `B_BUSY` while a DSP stream is
allocated or running. Parser-only validation remains available.

The historical `run_haiku_clocked_codec_restart_test.ps1` uses a separate
force-stop helper against Media Server's stream. That cross-handle operation
now returns `B_NOT_ALLOWED`; this old diagnostic is not an R91 restart test.
Restart testing must use the playback owner's stop/restart or close/reopen.

## Beta 6 compatibility and release checks

The reference is the official Haiku `r1beta6` commit
`c7bb70de354d1d816785909391e86b349ae5a3b6`. Only the remote tracking reference
was fetched; the dirty upstream working tree was not checked out or reset.

`tests/run_beta6_compile.py` reads original headers directly from that git
revision. A case-sensitive Clang VFS overlay preserves `ACPI.h` and `acpi.h`
on Windows. It neither edits those headers nor substitutes the host lint stubs.
All six driver translation units compile with strict warnings as errors,
the x86-64 Haiku target, freestanding kernel options, no red zone and disabled
exceptions. The script verifies ELF64/AMD64 relocatable output and records
source, header and object hashes plus each compiler command.
Its private include paths come directly from the standalone build script.
Both the Jamfile and standalone build include the architecture-specific system
headers required by `syscalls.h`; the native script rejects non-x86-64 kernels.

This checks real declarations and layouts for multi_audio, device-manager,
ACPI, I2C, areas, kernel file calls and directory lookup. The manually declared
`vm_clone_area` and `vm_delete_area` signatures were also compared with Haiku's
private VM header. Native linkage, installed SDK packaging and runtime behavior
still require the target. The standalone native linker now rejects undefined
symbols against `_KERNEL_`, in addition to checking the kernel dependency and
the no-red-zone disassembly.

The source package includes the new reader translation unit, the unchanged
firmware and its original Intel redistribution license. Binary staging bypasses
text newline conversion. Installation verifies the firmware SHA-256 before
changing files, backs up any existing image/license and installs them with
mode 0644. The verifier selects the same firmware override as the driver.

Run the complete offline gate from the repository root:

```powershell
./tests/run_release_checks.ps1
```

The gate covers:

- GCC and Clang strict compilation, clang-tidy analyzer/bugprone checks,
  Cppcheck portability/style/performance analysis, Ruff, ShellCheck and
  PSScriptAnalyzer. Diagnostics are errors; source hashes must remain stable.
- The actual firmware reader, including 345 injected read/EOF boundaries,
  directory precedence, access/stat/close/allocation failures and short reads.
- Extracted, unchanged production startup, cookie, owner validation, force-stop
  and shutdown functions. Tests cover all seven setup user-copy failures,
  missing firmware, failed boot, later resource attachment, manual recovery,
  stale-success rejection, competing readers/teams, area allocation failure,
  semaphore failure and retaining DMA pages after DROP/FREE failure.
- 675 codec transfer failures, user-copy bounds and stereo PCM analysis.
- Original ChromiumOS R52 command/layout and speaker-sequence comparisons,
  parser regressions, PCH I2C transfer tests and VNC helper regressions.
- Six actual Beta 6 header/ELF compilations.

The final gate passed: all 67 lint jobs, all regression suites and all six
Beta 6 compilations. Lint recorded unchanged source hashes throughout the run.
All 25 source-package members were compared with the maintained files, including
an exact binary comparison of the firmware and original license.

Evidence is retained in `out/beta6-driver-review-20260911`, including the
pre-edit source/documentation archives, final release log, lint report and
source comparison. The Beta 6 and startup runners also write generated inputs
and provenance to `build/tests/beta6-compile` and `build/tests/startup`.

The final [native-build source bundle](../out/beta6-driver-review-20260911/source-bundle.tar.gz)
has SHA-256
`062934f589e270ba1d1b225dc72f393a9602a03ee1f9026ea377a3389f738cee`.
It targets staging directory `/boot/home/terra_sound_r91_beta6` and contains
source, build/install scripts, the existing native unit tests and firmware.
It does not contain a linked, installable R91 driver binary.

## What remains unresolved about the speakers

Autoload is a proven missing initialization path in the source. It is not a
demonstration that the persistent speaker fault is solved. The R85 hardware
test already had manually loaded firmware and advancing DSP/PCM counters, yet
its acoustic capture contained no coherent 440 Hz tone.

R91 retains R90's speaker corrections: STANDBY bias and JD/LDO supplies before
gain programming, the Linux depop value and settle time at that boundary, and
DAC1 muting across amplifier startup/shutdown. R89's mono ASRC diagnostic
correction also remains. The unchanged R52 sequence comparison still passes.
See [the R90 review](speaker_sequence_review_20260911.md) for the measured
source differences and the limits of the selected DAPM model.

The next target run must first native-build/link R91 on Beta 6, then test normal
cold-start playback without a preceding firmware command. Capture autoload,
pipeline and PCM level reports alongside a speaker recording, and repeat with
headphones on the same build. Exercise stop/start and owner close/reopen while
a diagnostic reader remains open. Failed or absent sound must be correlated
with those current reports; historical headphone success and DMA progress
alone cannot establish a working speaker path.

The last recorded target build remains R85 on September 5, running hrev59869.
Neither audible speaker output nor a native R91 Beta 6 installation is claimed.

<!-- end of beta6_startup_review_20260911.md -->
