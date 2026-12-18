/*
    Project: Haiku Terra Sound
    File: speaker_source_review_20260911.md

    Purpose: Record the focused source investigation of silent speakers.
    Responsibilities: Identify proven configuration differences, preserve
        counterevidence, and distinguish source checks from audible results.
    This file intentionally does NOT claim a normal-playback root cause,
        a native Haiku build, or a new hardware observation.
*/

# Speaker source review, September 11, 2026

## Finding

The source review found and corrected an incomplete clock-supply configuration
in the speaker self-tests. It did not establish why normal PCM playback is
silent. The source candidate is `2026-09-11-r89-speaker-asrc-1`.

The subsequent [R90 sequence review](speaker_sequence_review_20260911.md)
corrects normal-playback bias/control ordering and executes the original Linux
DAPM sequencing code. It supersedes this report's deferred bias-ordering work
and corrects the attribution to Realtek's RC-clock commit below. This R89
record retains the separate diagnostic findings and their counterevidence.

The normal PCM speaker route already enables its selected stereo ASRC supply.
The missing supplies belong to the mono paths introduced by the haptic
diagnostics. Fixing those diagnostics must not be described as fixing normal
speaker playback. No target was contacted, installed, rebooted or played
through during this review.

The user's report that these speakers work in Linux and Windows remains part
of the evidence. The older audit's conclusion that silent codec-local tests
established a physical speaker fault was not justified. The historical test
results are retained; that conclusion is superseded.

## Concrete source mismatch in the speaker diagnostics

The board clock configuration sets `ASRC2` (`0x84`) to `0x1111`. In the pinned
R52 codec source, `is_using_asrc()` therefore connects each enabled DAC filter
to its corresponding ASRC supply. Filter power in `PWR_DIG2` is a separate
dependency from ASRC power in `ASRC1` (`0x83`).

| Route | Filter power in PWR_DIG2 | Additional ASRC1 power | ASRC1 with the usual PCM baseline |
| --- | --- | --- | --- |
| Normal PCM, stereo DAC1 | `0x0800` | None; stereo and I2S1 are already on | `0x0c00` |
| Haptic through Mono DAC MIXL, DAC L2 and SPKVOL L | `0x0600` | Mono left and right: `0x0300` | `0x0f00` |
| Haptic through Stereo DAC MIXR, DAC R1 and direct SPOL | `0x0200` | Mono right: `0x0100` | `0x0d00` |

The bypass still traverses `DAC R2 Volume`, whose Linux route requires the
right mono filter. The ordinary diagnostic also traverses `Mono DAC MIXL`,
which adds the left mono filter. Neither diagnostic previously powered its
selected mono ASRC supplies.

The correction in `TerraRt5650Codec.cpp` saves ASRC1, powers the required mono
supplies before the diagnostic filters and DACs, then restores the exact saved
value after disconnecting the temporary path and restoring DAC/filter power.
If restoration fails, bounded shutdown also removes the diagnostic ASRC
supplies. Existing unrelated and already enabled mono supplies are preserved
during a successful diagnostic and restored afterwards.

The legacy raw helper `terra_rt5650_haptic_headphone.cpp` had the same omission
in its speaker routes. Its shared setup/restoration now handles ASRC1 too, and
its active/restored reports include that register. No gain, hold duration,
haptic command, normal PCM mixer selection or normal startup sequence changed.

Source anchors in the pinned R52 `sound/soc/codecs/rt5645.c`:

- `is_using_asrc()`, line 867: interpret the filter's ASRC source selection.
- DAC ASRC widgets, lines 1951, 1953 and 1955: supply bits 10, 9 and 8.
- Conditional filter-to-ASRC routes, lines 2274 through 2276.
- `DAC R2 Volume` and `Mono DAC MIXL` filter dependencies, lines 2435 and 2449.

The R52 reference revision is
`72862e82e8292ef7a71217fa974779a1289d1391`. The test runner verifies the revision
and absence of local changes in the extracted reference files, and records
their hashes. It compiles the original predicate and widget declarations,
rather than deriving the expected ASRC masks from the Haiku implementation.

### Counterevidence that limits the conclusion

The preserved July 28 headphone haptic test was audible at 800 Hz. Its helper
reads ASRC1 for its precondition but never writes it; the preserved report
shows ASRC1 `0x0c00` and ASRC2 `0x1111`. That successful test also used the
haptic-to-DAC-R2-volume branch while omitting mono ASRC power.

Evidence is in
`out/playback-evidence/20260728_haptic_headphone_jack_prepared_pass8`, including
the actual helper source, `telnet.txt`, and acoustic capture. The relevant
active path was haptic -> DAC R2 Volume -> Stereo DAC MIXR -> DAC R1 ->
headphones, with `PWR_DIG2=0x0a00`.

Consequently, the missing ASRC supplies are a demonstrated Linux dependency
mismatch, not proof that the haptic generator or every route through it was
inoperative. Neither the prior negative speaker test nor this source
correction can establish the normal speaker fault. The historical positive
headphone tests also are not controls for the current build on the same boot.

## Normal PCM path checked against the sources

The normal path is:

```text
Media Kit, 48 kHz stereo signed 16-bit PCM
  -> DMA allocation for media1_in
  -> media0_out software mixer and media path
  -> pcm0_in media path
  -> codec_out0 software mixer, gain and slot map
  -> SSP2, four 24-bit slots
  -> RT5650 AIF1, IF1 DAC0/1, DAC1 L/R muxes
  -> DAC1 MIXL/R and stereo DAC filter
  -> A DAC1 L/R direct selections, DAC L1/R1
  -> SPK MIXL/R, SPKVOL L/R, SPOL/SPOR mixers
  -> internal class-D amplifiers and speaker pins
```

The codec's `A_DAC_SOURCE=0` is valid for RT5650. Its DAC1 muxes select
`DAC1 MIXL/R` directly. This does not select a disconnected input; the RT5645
and RT5650 DAPM graphs differ here. Opening additional stereo-mixer or DAC2
branches is not justified for the normal Terra route.

The in-tone R85 register capture has both independent speaker mute layers
open, `SPK_VOL=0x0c0c` (-6 dB), DAC1 volume `0xafaf` (0 dB), and class-D ratio
4 (0 dB). The speaker mixers select DAC1, the output mixers select SPKVOL,
and the expected stereo filter, I2S, PLL, bias, mixer, volume and class-D
power fields are present. There is no unapplied Media Kit hardware mixer
control in this driver; it advertises zero such controls and programs the
fixed route itself.

The speaker-specific dependency review also checked:

- R52's ordinary channel switches, DAPM AUTODISABLE physical mutes and class-D
  event. The R85 mute/order correction is already present.
- Codec-wide DAPM POST processing. `rt5650_hp_event()` adds a headphone-only
  settling interval; it contains no omitted speaker register operation.
- The board machine driver. `Ext Spk` connects to the codec SPOL/SPOR pins and
  platform clock; it has no external speaker-amplifier GPIO callback.
- HWEQ and protection. Terra's UCM supplies no codec HWEQ parameter block;
  its `speaker_eq` name is CRAS processing, not an unprogrammed codec enable.
- Bias, jack-related supplies, initialization/private patches and clock
  source selection. A final register match cannot establish identical power
  history, clock lock, analog latching or physical clock frequency.

The earlier [sequence audit](speaker_sequence_audit_20260905.md) and
[mixer audit](separate_mixer_audit_20260905.md) retain the detailed control
decoding and R85 corrections.

### Independent DSP payload comparison

`tests/run_r52_reference_tests.py` now compiles the original R52 software
mixer and media-path constructors, PCM frontend parameter setters and
`sst_alloc_stream_mrfld()`, in addition to the existing SSP, slot-map and gain
constructors. The expanded comparisons all pass:

| Comparison | Cases |
| --- | ---: |
| SSP enable/disable | 2 |
| SSP slot map | 1 |
| Three route gains | 3 |
| Both software mixers, on/off | 4 |
| Both media paths, on/off | 4 |
| Complete 100-byte PCM allocation, two DMA addresses | 2 |
| Total payload comparisons | 16 |

Message and task destinations are checked for the 14 command cases. The
allocation comparison covers the complete payload, including PCM parameters,
channel map, ring/fragment sizes, address and timestamp fields. The original
Linux allocation call's command and pipe are checked by its capture stub.
All 65,536 values of the DSP header command and length fields still pass.

The fixture substitutes Linux runtime accessors and driver bookkeeping;
module-parameter dispatch is stubbed, with gain payloads checked separately.
It is not a DAPM scheduler, firmware execution test or electrical model.
Matching constructor output excludes those particular encoding differences;
it does not establish live IPC delivery, route execution or serial samples.

## What remains unresolved

One speaker-specific ordering difference remains a hypothesis: Haiku updates
speaker volume under the 25 MHz RC clock and releases it after 200 ms during
muted configuration, before its playback bias and digital gate are enabled.
Linux's codec probe first establishes its JD/LDO DAPM state, and its volume
callback schedules RC-clock release asynchronously. Realtek's RC-clock fix
requires that clock for proper volume adjustment; it does not explicitly
describe successful readback without analog adjustment. Readback alone cannot
measure gain. The source does not prove that Haiku's earlier update
fails to latch, or that such a failure would produce total silence. No
speculative startup reorder was applied in this pass.

The production PLL coefficients also differ from the R52 helper's arithmetic
result. That difference remains explicit in the comparison output. The
production coefficients were present in audible headphone evidence, and a
previous R52-coefficient speaker experiment remained silent. Changing the PLL
again without distinguishing evidence is not a demonstrated fix.

The last native speaker observation is the
[September 5 R85 test](driver_install_test_20260905_r85.md). Its report recorded
213 nonzero PCM periods, advancing firmware positions and no reported
underruns, but the microphone capture contained no sustained test tone.
GPIO samples show transitions; they do not decode SSP slots or establish
clock rates. Software polling can miss the narrow frame-sync pulse, so the
reported intervals cannot be treated as a measured sample frequency.

A controlled comparison of normal PCM headphones and speakers using one
verified build and boot would first determine whether the common DSP/serial/
DAC1 path works in that state. The older headphone success cannot answer
that. A future codec-local comparison must account for the corrected ASRC
dependencies and the previously observed jack-state side effect, and must
include a positive control. This review did not repeat either experiment or
infer physical damage from their absence.

## Verification and retained evidence

Before changing the production codec, the new route assertions failed both
speaker self-tests on R88. After the correction:

- The codec suite passes all 653 individual transfer-failure cases: 199
  headphone preparation, 175 speaker preparation, 82 normal self-test, 64
  bypass self-test, 72 headphone shutdown and 61 speaker shutdown cases.
- Additional cases preserve and restore four prior ASRC states in both
  diagnostic modes. Every injected restoration failure checks that shutdown
  removes the temporary ASRC supplies. Route restoration, ownership and
  first-error preservation checks also pass.
- Host user-copy boundary and PCM-level tests pass.
- All 16 independent R52 payload comparisons, exhaustive header checks, and
  original Linux ASRC predicate/widget checks pass.
- Thirteen focused lint jobs pass with no unsuppressed diagnostics: strict
  GCC and Clang, clang-tidy and Cppcheck for the codec and audio frontend;
  strict GCC and Cppcheck for the modified raw helper; strict GCC for the
  expanded reference test; Ruff and ShellCheck. The lint source hashes remain
  unchanged across that run. The existing release exceptions remain explicit;
  none were added for this change.

This is focused offline verification, not a rerun of the unrelated I2C,
Bluetooth and deployment suites, and not a native Haiku ABI or acoustic test.

Evidence directory: `out/speaker-source-review-20260911`.

- `before-sources.zip`, `before-sha256.json`: pre-edit source baseline.
- `asrc-before.log`: the two failing new assertions on R88.
- `host-tests-final.log`, `r52-reference-final.log`: final regression results.
- `lint-final/results.json`: exact lint commands, versions, source hashes and
  pass/fail results; per-tool stdout/stderr are alongside it.
- `source-review.diff`: this review's changes against the saved baseline,
  independent of the pre-existing dirty repository state.

/* end of speaker_source_review_20260911.md */
