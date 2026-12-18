# Release lint review, September 9, 2026

Candidate: `2026-09-09-r88-release-lint-1`.

The final offline release gate completed successfully: 61 lint jobs passed with
no unsuppressed diagnostics, alongside the regression suites. Every recorded
source hash still matched after the run. The session's dated result copy is
`out/release-lint-20260908/final-lint-results.json`; the complete gate output is
`release-gate.stdout` and `release-gate.stderr` in that directory. The stderr
file contains unittest's normal progress and successful summary.

This pass covers the maintained audio driver, the PCH I2C and Bluetooth
overlays, target diagnostic utilities, host Python tools, PowerShell workflows,
shell helpers, and offline regression tests. The imported Linux, firmware and
Haiku reference trees are dependencies, not targets for wholesale lint fixes.
The existing R86 shutdown work and R87 PCM diagnostics remain in the candidate.

## Repeatable gate

From the repository root on Windows:

```powershell
powershell -NoProfile -File tests/run_release_checks.ps1
```

Run lint alone with `python tests/run_release_lint.py`. A focused rerun can use
`--suite cppcheck-TerraSound` or another job-name prefix. The default output is
`out/release-lint/latest`: commands, tool versions, stdout/stderr, PowerShell
diagnostics, source SHA-256 values, and machine-readable pass/fail results.
The runner fails on a tool error, timeout, diagnostic, missing dependency, or
source modification during a run. A focused rerun is not a complete gate.

Tools used: GCC 16.1.0, Clang/clang-tidy 22.1.7, Cppcheck 2.21.0, Ruff 0.16.6,
ShellCheck 0.11.0, PSScriptAnalyzer 1.25.0 and Python 3.14. GCC, Clang, Cppcheck
and Python must be available through PATH. Ruff and ShellCheck may instead be
under `build/lint-tools`; PSScriptAnalyzer's module must be under that directory.
`--tools-root` can select another installation directory. The gate does not
download or install tools implicitly. The official downloaded release metadata
and hashes from this session are retained under `out/release-lint-20260908`.

## Strictness and deliberate exceptions

- The five audio translation units pass both GCC and Clang with warnings as
  errors: conversion/sign conversion, shadowing, casts/alignment, format strings,
  enum switches, uninitialized values, bounds, overflow, VLAs, virtual dispatch,
  and compiler-specific suspicious-expression checks. The standalone firmware
  probe and all seven codec probes also receive the strict GCC profile.
  Regression executables compile
  with warnings as errors.
- clang-tidy enables the Clang static analyzer, bugprone, performance,
  portability and redundant-expression checks. All remaining diagnostics fail
  the gate. Enum shrinking and integer-to-pointer performance suggestions are
  excluded because they conflict with ABI layouts and kernel address handling.
  Reserved Haiku API identifiers and similar-typed parameter ordering are not
  renamed for lint. Individual MMIO byte-to-word conversions have named
  suppressions beside their alignment/range checks; casting checks remain on.
- Cppcheck uses warning, style, performance and portability checks, including
  inconclusive findings. Most translation units use exhaustive value flow and
  up to 32 configurations. The large TerraSound front end uses normal value
  flow and one configuration with its headers present. Exhaustive attempts
  exceeded the ten-minute limit; artificially predefining header guards also
  removes required type definitions and produces misleading results. GCC,
  Clang and the Clang analyzer independently cover the complete front end.
- `tests/lint/cppcheck.suppressions` records the C ABI/aggregate-constructor,
  callback-constness, legacy cast notation and declaration-scope exceptions.
  Dangerous casts, actual uninitialized use, buffer errors and allocation
  checks remain enabled. Imported buffer API constness and private syscall
  layout members have file-specific exceptions. The historical firmware
  command guard and single-entry Bluetooth receive windows have local,
  explained constant-condition suppressions; their defensive checks remain.
- Ruff enables correctness, import, bugbear, modernization, performance and
  maintainability rules with a 100-column limit and Python 3.10 minimum.
  Existing percent-format strings are retained rather than rewritten for
  UP031. ShellCheck enables all optional checks through style severity;
  SC2250 is excluded because requiring braces around every ordinary shell
  variable would replace the project's established style.
- PSScriptAnalyzer includes information, warning and error diagnostics.
  Environment-variable *names* are strings, not passwords, and have narrowly
  named suppressions. Script parameters consumed by nested workflow functions
  and the intentionally rejecting legacy installer have explicit justifications.
  No password or unused-parameter rule is disabled globally.

Host compiler checks use the committed `tests/lint/haiku_stubs` declarations.
Clang targets freestanding Haiku x86-64 so NULL and integer widths are correct.
GCC's format attributes select GNU/Haiku formats instead of old MSVCRT formats.
Windows resolves Haiku's separate `ACPI.h` and `acpi.h` names without case
distinction, requiring a host-only include-case warning exception. These
fixtures are not a native Haiku SDK or an ABI test.

## Changes prompted by the review

The DSP header serializer now emits every byte in little-endian wire order.
All command header storage is initialized, and byte counts widen before PCM
offset multiplication. Mailbox offsets explicitly distinguish bytes from
32-bit words. LPE physical-range validation checks the last byte before
forming subregion addresses. Codec private-index snapshot storage is initialized
and the restore result has the narrow scope where it is used. The final
acknowledged interrupt return no longer tests a condition already known true.

The host firmware report parser now rejects incomplete headers, modules and
blocks, truncated payloads and trailing container data before printing a report.
All three Python parsers give consistent failures for short headers. They retain
the actual Braswell module signature and do not invent restrictions on reserved
metadata. The target firmware probe copies bounded packed records into local
objects and rejects impossible allocation sizes before reading. Its file-size
comparison also avoids a 32-bit addition overflow. The firmware-copy helper's
allocation check no longer contains an impossible zero-length exception.

ACPI result buffers explicitly satisfy the result type's alignment. PCI capability
visit maps use aggregate initialization. Diagnostic waits use Haiku's `snooze`
microsecond API, including multi-second delays, and use its returned status
directly when handling an interrupted wait. Haiku's current `usleep` already
delegates to a snooze API, so this change is not evidence of a speaker fix.
Bluetooth changes clarify packet/module casts and remove unreachable/redundant
statements without changing the exported interface. The PCH command buffer is
const; its separate patch was regenerated and checked against its recorded base.

Shell helpers now observe `uname`/`readlink` failures before comparing results.
Git attributes require LF line endings for executable shell sources.
PowerShell progress uses the information stream, retry catches emit optional
verbose diagnostics, and private helper names follow approved verbs/singular
nouns. Native FTP/Plink failures now stop the affected legacy scripts.

The five legacy scripts that accepted `-Password` as a string now accept a
`SecureString`: `install_haiku_audio_probe`, `probe_haiku_sound`,
`run_haiku_acpi_probe`, `run_haiku_i2c_codec_probe`, and
`run_haiku_lpe_acpi_probe`. Their `HAIKU_TELNET_PASSWORD` environment fallback is
unchanged. Existing callers supplying a string argument must supply a
SecureString instead. The legacy FTP/Telnet transport still requires plaintext
at its input boundary; the type change does not encrypt that transport.
VNC's private authentication helper accepts byte material which the caller
clears after use, rather than adding another plaintext password parameter.

## Regression coverage and limits

The gate includes the existing 641 codec transfer-failure cases, user-copy
boundaries, all PCM sample values, PCH timeout/interrupt/STOP cases, and six
complete command comparisons against the pinned R52 Linux C implementation.
It additionally verifies every 16-bit command and payload-length value in the
eight-byte DSP header, starting from poisoned storage. Python tests cover
malformed firmware containers and compare all three parsers on the shipped
firmware. The compiled C++ firmware probe receives valid/truncated/oversized
fixtures. VNC helpers are tested through extracted function definitions, without
executing the capture script: network byte order, short reads, and a DES response
vector independently generated by OpenSSL.

The gate does not prove native driver linking, module ABI compatibility, interrupt
timing, suspend/resume behavior or audible output. R88 is an offline candidate.
The speaker issue remains unresolved until this candidate is built and tested
on Haiku. No target installation or reboot was performed during this lint pass.

## Verified source bundle

The refreshed audio source bundle is
`out/haiku-lpe-owner5/20260909_002928-Pack/source-bundle.tar.gz`.
All 21 members match their current sources after the workflow's LF normalization.
Its SHA-256 is
`5507752a4cbd4354f94a601368034c96e90109b1f9040a2fdfabcaa195e35a8c`.
The separate PCH and Bluetooth overlays are not part of this audio bundle.
`out/release-lint-20260908/artifact-verification.json` records the member checks
and the unchanged valid-firmware reports compared with the pre-lint backup.

<!-- end of release_lint_20260909.md -->
