/*
    Project: Haiku Terra Sound
    File: driver_deeper_review_20260908.md
    Purpose: Record the R87 investigation beyond the earlier snapshot checks.
    Responsibilities: Preserve independent comparisons, reproduced failures,
        evidence limits, and a usable source candidate.
    This file intentionally does NOT claim that speaker output is repaired.
*/

# Deeper driver review, 2026-09-08

## Result

The local audio candidate is `2026-09-08-r87-pcm-evidence-1`. It retains R86's
cleanup fixes and adds measured PCM levels. A separate controller candidate
now waits for STOP after reads as well as writes. All local checks pass.
Neither candidate has been built natively or installed during this review.

The speakers are reported working under Linux and Windows. The August 9
correction in `linux_haiku_equivalence_audit.md` already established that
constraint. It must not disappear when reading the older physical-speaker
conclusions. This investigation remains centered on Haiku's software path.
The source fixes below have not yet been shown to restore audible speakers.

This pass revisited the codec, machine driver, UCM, DAPM callbacks, regmap
behavior, SST command construction, coreboot ACPI, transport startup,
controller completion, historical tests, and recording analysis. The
preceding [R86 review](driver_source_review_20260908.md) covers the broader
loader, lifecycle, helper, and driver survey. Neither review claims that
every possible driver or hardware interaction has been exhaustively tested.

## Independent executable comparison

`tests/run_r52_reference_tests.py` compiles the pinned Linux C separately
from the extracted production C++ constructors. It verifies revision
`72862e82e8292ef7a71217fa974779a1289d1391`, rejects modifications to the input
reference files, and records source hashes. The comparison uses complete
payload bytes, message type, and task destination.

| Command | Bytes | Result |
| --- | ---: | --- |
| SSP disable | 26 | Exact match |
| SSP enable | 26 | Exact match |
| SSP slot map | 30 | Exact match |
| codec_out0 unity gain | 20 | Exact match |
| pcm0_in unity gain | 20 | Exact match |
| media1_in unity gain | 20 | Exact match |

The Linux side executes `sst_fill_ssp_defaults()`, `sst_fill_ssp_config()`,
`send_ssp_cmd()`, `sst_send_slot_map()`, and `sst_send_gain_cmd()` from the
reference. Its packed bitfields are compiled as C. Our explicit word
encoding is compiled as C++. The harness supplies Terra's machine-format and
UCM gain inputs and replaces only the surrounding device/send interfaces.

This removes a transcription/packing mismatch in these six payloads from
the leading suspects. It does not exercise mailbox delivery, firmware reply
interpretation, ALLOC_STREAM, all mixer commands, DAPM timing, or the actual
serial waveform. A shared clock/startup failure remains possible.

## The PLL is not an exact R52 copy

The harness also executes the actual R52 `rl6231_pll_calc()` and
`rl6231_get_clk_info()` using the pinned kernel's `abs()` macro.

| Source | M / N / K | PLL registers | Calculated SYSCLK |
| --- | --- | --- | --- |
| Pinned R52 algorithm | 15 / 85 / 2 | `2a82 / f000` | 24.564706 MHz |
| Current Haiku / later Linux preset | 3 / 30 / 3 | `0f03 / 3000` | 24.576 MHz |

The later preset is present in [Linux v4.9 rl6231.c](https://raw.githubusercontent.com/torvalds/linux/v4.9/sound/soc/codecs/rl6231.c).
R52 has no preset table. Both request the same nominal SYSCLK and divider of
two; the R52 arithmetic yields an approximation about 460 ppm lower.

The production comment now identifies this difference. No PLL values were
changed: the audible R75 headphone recording used the current coefficients.
The existing July 28 PLL experiment really did write `2a82/f000` for 1.4
seconds and restore `0f03/3000`; its transcript is in
`out/playback-evidence/20260728_r52_pll_reference_pass1`. That experiment is
not a same-build comparison of R87's full startup with a working driver.

## Remaining differences that a register snapshot cannot settle

Linux regmap can construct a write from cached defaults while Haiku reads
and modifies the live register. Equal masks and final selected fields do not
establish equal full-register transactions. For example, R52's cached
ADDA_CLK1 default is `7770`; changing its first predivider predicts `1770`
if the other fields retain their defaults. Both the R75 and R85 physical
snapshots read `1110`. The lower divider fields are not the selected I2S1
predivider, so this discrepancy alone does not explain the failure.

The live MICBIAS and IL_CMD3 values also differ from the R52 default table.
Some default-table entries even belong to shared codec definitions rather
than a complete silicon reset description. Copying the whole table to the
chip would be an unjustified change. A cached Linux debugfs snapshot also
cannot be treated as a wire trace; the existing Linux collector already
warns about that distinction.

Linux's speaker-volume setter keeps the RC clock on through delayed work.
Haiku performs a synchronous 200 ms interval before playback supply setup.
The code has the required clocked volume write, but the interval's placement
relative to bias and amplifier power has not been proven identical. This is
a sequencing question, not evidence for another arbitrary delay. The older
normal haptic self-test changed speaker gain to `0808` while the path was
powered; it was also silent. Its subsequent jack-mode disturbance limits
what can be concluded, and it is not a clean current-build control.

Another source comment had asserted that Linux always clears all three
class-D power bits before output selection. R52's SPK widget uses NOPM and
its event manages those bits; that declaration alone does not establish an
identical first write after reset. The comment now describes Haiku's own
explicit muted startup policy. Its behavior was not changed speculatively.

The snapshot header no longer claims to cover every programmable boundary.
It explicitly excludes proof of PLL lock, analog gain latching, rail state,
and a valid serial waveform.

## ACPI and board source

The matching coreboot RTEK node describes address `0x1a` and jack detection;
it has no separate speaker `_PS0` or `_PR0`. The LPE node does have `_PR0`,
referencing PLPE. Its `_ON` clears the two power-state bits at BAR1 offset
`0x84`; this is LPE device power, not a discovered speaker-enable GPIO.

`TerraSstLpe.cpp` deliberately leaves PLPE unchanged and reports
`B_NOT_SUPPORTED` for a managed ACPI power transition. The earlier progress
description that this was "accounted for" must be read as a documented
limitation, not as an implemented resource transition. A new mapping does
not itself power the device. Historical running firmware and audible
headphones show that the boot state has sufficed in at least one session,
not that resume or every firmware boot state is covered.

The R52 coreboot source is a board reference, not a dump of the current UEFI
tables. No actual AML/ASL dump was found in the inspected evidence. This
distinction matters before attributing current firmware behavior to that
source. No matched public Windows Terra driver source was found; unrelated
Intel or Realtek implementations are not independent Terra confirmation.

## Reproduced controller defect

The earlier controller candidate waited for STOP only on writes. A read
could receive two bytes, return success, and let the next transfer disable
the controller and clear completion status without ever observing STOP.

The expanded model first reproduced this error: `READ_NO_STOP` returned
success with zero waits. The candidate now requires STOP for reads too,
observes an abort at that boundary, and uses one absolute deadline for
receiving data and completing STOP. Missing STOP fails instead of looking
successful. Early completion still avoids an unnecessary wait.

Tests cover ten timing/failure scenarios plus argument and cleanup checks.
The retained pre-fix failure is `out/source-review-20260908-deeper/pch-before.log`.
This is a controller correctness fix, not a demonstrated cause of silence.

The patch remains separate from audio packaging. It still needs native
attachment, IRQ/scheduler, and electrical tests. General long FIFO transfers,
SMBus block semantics, and ACPI child-enumeration edge cases retain limitations
from the original controller and are not covered by these short-transfer tests.
This candidate must not be described as a complete generic I2C repair.

## Better PCM evidence in R87

`sst_buffer_data` previously reported a checksum and nonzero byte count.
Those values cannot distinguish a healthy signal from one-bit noise, DC,
wrong amplitude, or a silent channel.

The new `sst_pcm_levels` line reports the last inspected period's frame count
and each channel's peak, integer mean square, signed mean, nonzero sample
count, and full-scale sample count. `TerraPcmAnalysis.h` decodes little-endian
bytes explicitly, accepts unaligned addresses, bounds work, and uses integer
arithmetic. Existing operation-lock ownership protects the buffer lifetime;
the existing playback spinlock protects publication of the completed metrics.
It does not print from the exchange loop.

Off-target RMS conversion is `10 * log10(mean_square / 1073741824.0)` dBFS
when mean square is nonzero. A substantial signed mean suggests DC; peaks
near one with many nonzero bytes show why byte counts alone were inadequate.
The measurement observes the user-filled period, not the samples after DSP
processing or at the speaker terminals.

Tests cover silence, unequal channels, unaligned PCM, both signed endpoints,
all 65,536 sample encodings, accumulator results, and invalid bounds. The
test and header are included in the source bundle and native build gate.

## Recording and historical-control check

A saved standard-library FFT analysis examines 80 Hz through 10 kHz in
8,192-frame Hann windows. Its FFT first passes a known-bin sinusoid check.

The R75 headphone recording has a clear peak at the 439.453 Hz bin, about
-27.94 dBFS, with odd harmonics near 1,318 and 2,197 Hz. The strongest R85
speaker-recording bin in the inspected band was near 82 Hz at -71.12 dBFS;
the other reported peaks were weaker. There was no comparably strong tone
shifted away from 440 Hz. These are recording levels, not calibrated SPL,
and the two capture arrangements must not be compared as output efficiency.
Low-level sound hidden by room noise remains unresolvable from these files.

Artifacts: `out/source-review-20260908-deeper/spectrum_check.py` and
`spectrum-results.json`. The R75 and R85 serial register groups agree on
I2S1 `8123`, ADDA `1110`, TDM1 `85a0`, TDM4 `0123`, global clock `4000`,
PLL `0f03/3000`, and ASRC `0c00/1111/0120`. This is useful historical evidence,
but R75 predates subsequent shared transport/startup changes. It cannot
serve as the positive headphone control for R85 or R87.

## Validation and next discriminating result

`out/source-review-20260908-deeper/verify.ps1` preserves the exact local
verification commands. Host codec tests still pass all 641 transfer-failure
cases; user-copy, PCM, PCH, and R52 comparisons pass. The main driver passes
strict syntax/format checking with the documented Haiku stubs. The changed
PowerShell workflow parses, and the build/install/verify scripts pass shell
syntax checks. The separate PCH patch passes `git apply --check` against the
recorded Haiku checkout; it was not applied there.

R87's offline source bundle is
`out/haiku-lpe-owner5/20260908_233310-Pack/source-bundle.tar.gz`, SHA-256
`07330471597718CE819C560232110F19CFB69BFD95D80A471BE69E2BF777C727`.
It contains audio sources and tests, not native binaries or the PCH candidate.
All 21 archived source files were compared with the current files after CRLF
normalization; all match. The saved hashes are in
`out/source-review-20260908-deeper/bundle-source-sha256.json`.

Fresh TCP probes again failed on ports 22 and 23 at both `192.168.250.3` and
`192.168.250.182`. Target validation remains outstanding. The next useful
result is a bounded headphone and speaker comparison on the same natively
built candidate, with these PCM levels and matching in-tone reports. If
headphones fail too, investigate the shared path before drawing conclusions
from the speaker registers. If headphones pass, compare actual speaker
initialization and power transitions with the working Linux implementation.
Neither branch justifies another unverified private-register patch or a
physical-failure conclusion from a matching snapshot.

/* end of driver_deeper_review_20260908.md */
