/*
    Project: Haiku Terra Sound
    File: speaker_sequence_review_20260911.md
    Purpose: Record the normal speaker startup and shutdown source correction.
    Responsibilities: Preserve independent Linux sequence evidence, implementation
        changes, regression results and the limits of the causal conclusion.
    This file intentionally does NOT claim audible playback or a hardware diagnosis.
*/

# Normal speaker sequence review, September 11, 2026

## Result

R90 corrects two normal-playback differences from the Terra R52 Linux stack:
speaker gain was programmed before standby bias, and the shared DAC1 input
mutes were omitted from shutdown and deferred startup. The source candidate is
`2026-09-11-r90-speaker-sequence-1`.

The new comparison executes original Linux code and fails three sequence
assertions against R89. Those assertions pass against R90. These are verified
source differences, not proof of the cause of total speaker silence. No native
Haiku build, installation or acoustic test was performed in this pass. R85
remains the last recorded native speaker test; this is not a fresh target-state
observation.

This follows the [R89 speaker review](speaker_source_review_20260911.md), which
corrected mono ASRC dependencies in diagnostics. Those corrections remain in
place. This pass changes the normal playback power sequence.

## Speaker gain was written in the wrong bias phase

The original `rt5645_probe()` forces bias OFF and requests the JD Power and
LDO2 DAPM supplies. During card initialization, `snd_soc_dapm_new_widgets()`
runs the power walk. Active supply widgets require STANDBY; they do not require
the PREPARE digital gate. `dapm_pre_sequence_async()` invokes the codec bias
callback before the supply writes.

Consequently, Linux's ordinary userspace speaker-volume update follows:

1. Enable the reference/bias bits in PWR_ANLG1 and wait 10 ms.
2. Enable fast references, write DEPOP_M2 `0x1140`, and wait 40 ms.
3. Enable the forced JD and LDO2 supplies to complete the idle DAPM state.
4. Run `rt5645_spk_put_volsw()`, which enables the 25 MHz RC clock, calls the
   original volume control, then schedules clock release after 200 ms.

R89 combined STANDBY and PREPARE inside the later PCM supply routine. Its gain
write therefore occurred with the bias bits off and DEPOP_M2 still `0x1100`.
It also selected the unpowered PLL before that control write. The old register
model verified the RC-clock bit but did not check this bias history.

The independent comparison observes:

| State at the actual gain write | Linux R52 | R89 | R90 |
| --- | --- | --- | --- |
| PWR_ANLG1, masked with `0xe818` | `0xe818` | `0x0000` | `0xe818` |
| DEPOP_M2 | `0x1140` | `0x1100` | `0x1140` |
| Time since standby depop programming | 40 ms | Not yet programmed | 40 ms |
| Forced JD/LDO2 supply bits | Both on | Both off | Both on |
| RC clock held after the changed gain write | 200 ms | 200 ms | 200 ms |

R90 separates `rt5650_enter_standby()` from PREPARE and calls it before output
controls and DAI/PLL configuration. The JD/LDO2 supply writes move into that
idle phase too. The existing 10 ms and 40 ms waits move
with that phase; no settling interval or speaker gain is increased. The new
failure stage is appended to preserve existing numeric diagnostic values.

Realtek's [original RC-clock fix](https://github.com/torvalds/linux/commit/7099ee85e6af56828c46255f43adb15ed47e67df)
establishes the need for clocked volume adjustment. It does not document that
an earlier bias phase necessarily prevents latching or produces silence.
The earlier review overstated the commit's explanation of register readback.
The accurate conclusion is that readback and these source tests do not measure
analog gain. The chip's gain-latching behavior remains an inference requiring
hardware evidence.

## DAC1 controls also use automatic power muting

`DAC1 MIXL DAC1 Switch` and `DAC1 MIXR DAC1 Switch` use
`SOC_DAPM_SINGLE_AUTODISABLE`. They occupy AD_DA_MIXER bits 14 and 6, mask
`0x4040`. The earlier physical-output mute correction covered SPKVOL but left
these common inputs open during preparation and shutdown.

The original Linux allocator creates a separate control widget. Its desired
value is deferred until DAPM powers that widget. The original sequencer sorts
power-up by class, subsequence and register: DACs in class 7, speaker amplifier
in class 9, then automatic controls in class 12. In that last class the
physical speaker mute register `0x01` precedes DAC1's `0x29`. Shutdown reverses
the relevant class order: automatic mutes precede amplifier power removal.

R90 keeps DAC1 muted through amplifier initialization and opens it after the
physical output controls. Full shutdown first mutes the physical outputs,
then DAC1, then powers down the amplifier. Ordinary live headphone/speaker
switches retain the running common DAC path.

Cold reset needs a qualification. RT5650's AD_DA_MIXER default is `0x8080`,
with DAC1 inputs already open. The newly allocated automatic widget initially
has an off-valued `on_val`. Linux can leave the register unchanged during the
first power walk and skip the later unchanged write. A late DAPM control
operation does not necessarily mean a physical cold-start mute transition.

| DAC1 mute mask at the class-D power edge | Linux R52 | R89 | R90 |
| --- | --- | --- | --- |
| Cold start | `0x0000` | `0x0000` | `0x4040` |
| Shutdown | `0x4040` | `0x0000` | `0x4040` |
| Restart | `0x4040` | `0x0000` | `0x4040` |

The cold-start mute in R90 deliberately establishes the same controlled
starting state as restart. It must not be described as a write Linux always
performs at boot. Early open inputs alone are not proof of persistent silence.

## Independent reference execution

Run:

```powershell
python tests/run_r52_codec_sequence_tests.py
./tests/run_host_tests.ps1
```

The reference is kernel revision
`72862e82e8292ef7a71217fa974779a1289d1391`. The runner verifies HEAD and reads
the pinned git blobs directly, including core files absent from the sparse
checkout. It saves hashes of those blobs and the tested production sources.

The C fixture compiles the original:

- RT5650 reset defaults, mixer control arguments and selected speaker widgets;
- speaker volume callback, `snd_soc_put_volsw()` and delayed RC-clock worker;
- bias callback, HWEQ validation/application and speaker/headphone post events;
- automatic-control allocator and deferred-value setter;
- DAPM ordering tables, comparator, insertion, event dispatch, coalesced writes,
  sequence runner and pre/post bias callbacks.

The active speaker graph and its idle JD/LDO supplies are fixture inputs.
Graph discovery, cross-device scheduling, regcache/hardware disagreement,
electrical clocks and analog behavior are not emulated. The selected speaker
HWEQ table is empty, as in the board source. Control initializer adapters retain
the original register/shift/max/invert/autodisable arguments. Delayed work runs
at an explicitly advanced virtual time; its deadline is not a concurrency test.
The fixture keeps Linux in idle STANDBY between plays. Haiku's full shutdown
returns to OFF and repeats standby preparation on restart.

Production observations come from successful writes made by the actual
`TerraRt5650Codec.cpp`, using the existing I2C mock and a new optional trace
observer. The tests compare prerequisite states and relative power/mute
ordering, not whole register arrays copied from production expectations.

Original Linux extracts retain the existing reference-test warning exceptions
for callback parameters, debug-only variables and signed loop bounds. One
additional suppression is confined to the original `dapm_seq_compare()`:
Windows uses 32-bit `unsigned long` with 64-bit pointers. Its cross-context
pointer-order branch is unreachable here; the fixture asserts one codec
context for every widget. Production and test C++ use strict GCC/Clang checks
without that exception.

Source anchors in the pinned tree:

| Source | Relevant definitions |
| --- | --- |
| `sound/soc/codecs/rt5645.c` | `rt5650_reg`, `rt5645_spk_put_volsw`, `rt5645_dac_l_mix`, `rt5645_dac_r_mix`, `rt5645_spk_event`, `rt5645_set_bias_level`, `rt5645_probe` |
| `sound/soc/soc-dapm.c` | `dapm_kcontrol_data_alloc`, `dapm_kcontrol_set_value`, `dapm_seq_compare`, `dapm_seq_run`, `dapm_pre_sequence_async`, `dapm_power_widgets`, `snd_soc_dapm_new_widgets` |
| `sound/soc/soc-ops.c` | `snd_soc_put_volsw` |
| `include/sound/soc-dapm.h` | widget classes and initializer declarations |
| Terra board UCM `chtrt5650/HiFi.conf` | normal speaker routes and controls |

The board's coreboot codec ACPI declaration and GPIO table were also checked.
The machine driver has no external speaker-amplifier enable callback. The
matching Depthcharge codec file provides initialization evidence, but its
direct I2S setup targets a different transport and is not a substitute for
Terra's SST serial configuration. No public programming manual for the exact
RT5650 was located; related RT5640/ALC5651 documents were not treated as an
exact-chip register authority.

## Validation and remaining evidence

- All three new regression failures against R89 pass against R90, alongside
  the reference cold-reset, RC timing and physical-output mute checks.
- The codec tests pass 675 individual transfer-failure cases: 203 headphone
  preparation, 179 speaker preparation, 82 normal and 64 bypass diagnostics,
  79 headphone shutdown and 68 speaker shutdown. A separate early-bias fault
  verifies its stage, cleanup and that gain/amplifier programming is skipped.
- User-copy and PCM level tests pass. The existing independent R52 wire tests
  still pass all 16 payload comparisons, exhaustive header fields and ASRC
  dependency checks.
- Thirteen focused lint jobs pass: strict GCC and Clang for the codec, audio
  frontend and sequence test; clang-tidy and Cppcheck for both production
  sources; Ruff, ShellCheck and PSScriptAnalyzer. No production suppression was
  added. The sequence runner is part of the offline release gate.

Evidence is under `out/speaker-sequence-review-20260911`: the pre-edit source
archive and hashes, failing sequence log, final sequence and host-test logs,
R52 wire-test log, lint commands/results, final source archive and a diff
against the preserved R89 baseline. The generated Linux fixture and its hashes
are retained separately from maintained sources.

The root cause of normal speaker silence remains unproven. A volume write in
a different bias state is a plausible analog-state discrepancy; neither the
source nor this fixture establishes that it causes zero output. The DAC mute
correction establishes orderly stop/restart behavior, not a demonstrated cure.
The user's working Linux/Windows speakers remain counterevidence to a physical
speaker-fault claim.

The next discriminating observation is a normal PCM headphone/speaker comparison
on the same verified build and boot. If headphones pass and speakers fail, the
common DSP/serial/DAC1 path has a current positive control and the remaining
investigation is downstream of the DAC split. If both fail, the common path
must be revisited despite the old headphone success. A codec-local follow-up
must use the corrected ASRC setup and include a current audible positive
control. Final register values and negative haptic tests alone do not settle
that question.

/* end of speaker_sequence_review_20260911.md */
