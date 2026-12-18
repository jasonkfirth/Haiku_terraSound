/*
    Project: Haiku Terra Sound
    File: speaker_sequence_audit_20260905.md

    Purpose: Record the R52 source-level speaker sequencing correction.
    Responsibilities: Distinguish requested controls from physical writes,
        retain failing/passing regression results, and track remaining gaps.
    This file intentionally does NOT claim audible playback or authorize a
        hardware test from matching register-model results.
*/

# Speaker sequence audit, 2026-09-05

## Result and scope

Booting Linux is not a prerequisite for continuing the source audit. The
optional Linux snapshot collector is not a gate. This pass found a concrete
mistake in the earlier R78 sequence argument and in its regression test.

The local codec source now preserves the physical SPKVOL mutes until the
class-D power and detector-clock writes have completed. The build tag is
`2026-09-05-r85-speaker-autodisable-1`. Nothing was connected to, rebuilt on,
installed on, or played through Haiku during this pass. Installed R84 remains
the last verified target state, not a fresh live observation.

At the end of the initial audit this was not yet a release candidate: the shared clock/transport ordering
below still needs implementation review. Build/install/verify shell scripts
deliberately retain their R84 identity gates, so this local tag is not accepted
by the normal deployment workflow at that point. The subsequent correction
and native-build section below supersedes that hold.

## Why the previous audit was wrong

The board-matched authority remains ChromiumOS R52 kernel revision
`72862e82e8292ef7a71217fa974779a1289d1391`, verified from the local git tree.
The BSD audit supplies no second executable Terra RT5650 implementation, and
the Windows artifacts are not driver source.

In `sound/soc/codecs/rt5645.c`, `spk_l_vol_control` and
`spk_r_vol_control` use `SOC_DAPM_SINGLE_AUTODISABLE`. Reading only the UCM
command order and the speaker callback misses what that macro does.

The exact R52 `include/sound/soc-dapm.h` and `sound/soc/soc-dapm.c` establish:

1. The macro sets `soc_mixer_control.autodisable`.
2. `dapm_kcontrol_data_alloc()` creates a `snd_soc_dapm_kcontrol` widget with
   an inverted off value. Its initial on value is also off.
3. `dapm_kcontrol_set_value()` saves the requested value in that widget.
4. `dapm_widget_update()` skips the physical write while the control widget
   is unpowered. A requested route can therefore be connected while the
   hardware remains muted.
5. `dapm_seq_compare()` orders widget types before subsequence and register.
   `dapm_seq_run_coalesced()` runs the amplifier's POST_PMU callback within
   its sequence class, before advancing to the later control class.

The extracted R52 order is:

| Operation | Power-up class | Power-down class |
| --- | --- | --- |
| Supply/filter | 2 | 12 |
| AIF | 4 | 10 |
| DAC | 7 | 6 |
| Speaker mixer and SPKVOL power | 8 | 5 |
| SPK amp PGA callback | 9 | 4 |
| AUTODISABLE physical mute control | 12 | 1 |

`SPK amp` has PGA subsequence 2. That does not move it ahead of supplies or
behind the class-12 kcontrol. The callback sets class-D power, then enables
the detector clock. Only afterwards does the automatic control unmute.

Source: [pinned R52 DAPM core](https://chromium.googlesource.com/chromiumos/third_party/kernel/+/72862e82e8292ef7a71217fa974779a1289d1391/sound/soc/soc-dapm.c),
read directly from the local git object, plus the checked-out R52 codec and
Terra UCM sources. The general
[Linux DAPM documentation](https://docs.kernel.org/sound/soc/dapm.html)
explains graph-controlled power management; the exact ordering above comes
from the pinned implementation, not the current documentation.

## Focused local correction

The ordinary Speaker Channel Switch remains on before powering the output.
The two AUTODISABLE mute bits remain set until the speaker event completes.
No gain, private patch, routing mask, delay, or SST command was changed.

For the normal captured register state, the relevant write order becomes:

```text
SPK_VOL = 8c8c                 ordinary channel on, physical mutes retained
PWR_MIXER speaker bits on
PWR_VOL speaker bits on
PWR_DIG1 class-D bits on       SPK amp POST_PMU, first operation
GEN_CTRL3 detector mode 1      SPK amp POST_PMU, second operation
SPK_VOL = 0c0c                 AUTODISABLE physical unmute
```

R84 performed the last line before the class-D power write. Its final values
were identical, so the existing snapshot checker could not detect this.
Shutdown already mutes before removing class-D power and remains unchanged.

This supersedes the hardware-order argument in the older Linux/Haiku audit's
"Speaker channel and class-D transition order" section. That section remains
as experiment history, not a valid equivalence claim. The old test required
an already-open physical SPKVOL branch at the power edge, which was the
opposite of the R52 AUTODISABLE sequence.

## Offline verification

The mock now observes the amplifier power edge and the physical unmute edge,
not just their final state. It checks mixer/volume power, ordinary channel
state, retained physical mutes at power-up, and class-D/detector state at
unmute. Counters ensure each expected transition actually occurred.

Before changing the codec implementation, the new checks failed at all three
tested lifecycle boundaries:

- cold speaker startup;
- headphone removal to speakers;
- recovery from corroborated codec reset.

After moving the unmute write, `tests/run_host_tests.ps1` passed, including
those three checks, all 499 individual I2C transfer-failure cases, and the
user-address boundary tests. The strict host C++ build passed. No native
Haiku build or electrical behavior is covered by these results.

## Remaining source-level ordering gaps

The broader sequence must not be declared equivalent based on this fix:

- `rt5650_power_common_playback_path()` combines I2S1 and DAC1 power in one
  `PWR_DIG1` write, before enabling the stereo DAC filter. R52 treats I2S1
  and the filter as supply widgets and the DAC as a later class-7 widget.
  The required filter-before-DAC ordering is not represented in our model.
- `terra_multi_ensure_pipeline()` completes codec power and output unmute
  before `post_sst_configure_ssp_ipc()` and playback-route setup. R52 enables
  SSP in backend `hw_params` (`sst_be_hw_params()`), before the stream's
  DAPM power-up in `soc_pcm_prepare()`. Its `codec_out0` AIF callback also
  runs in class 4, ahead of the speaker amplifier's class 9. Haiku's current
  cross-component ordering is therefore not identical.

These are source-visible differences, not proof of which one causes silence.
Resolving the latter requires reviewing the codec prepare/enable split,
partial-failure cleanup, and lock/lifetime boundaries, not simply moving the
entire SSP block ahead of codec initialization. Preserve the one-shot SST
setup latch, firmware ownership, IRQ gates, and no-retry failure behavior.

The demonstrated AUTODISABLE mismatch also cannot by itself explain every
earlier silent release. The historical failures predate R78, and successful
headphone playback does not establish a speaker amplifier waveform. Keep
the source audit open rather than replacing it with another tone attempt.

## Subsequent correction and native build

The user's next request explicitly authorized correction, native build,
deployment, and a bounded Haiku test. The completed source candidate is
`2026-09-05-r85-playback-sequence-1`.

- SYSCLK selection now occurs with the DAI/PLL configuration, before DAPM
  power-up, as in R52 `cht_aif1_hw_params()`.
- I2S1 supply power is separate from DAC1 power. The stereo DAC filter, ASRC,
  PLL, and bias are established before either DAC1 power bit is raised.
- Two synchronous board-owned callbacks establish SSP clocks after muted
  codec configuration, then the digital route after codec supplies and before
  DAC/output power. The codec contains no SST command implementation and
  retains neither callback nor cookie.
- The SST operation lock still precedes the codec lock. Both are held for the
  initial transaction; callbacks acquire neither. Per-transfer I2C bus locks
  are released before callbacks. The codec-only jack/reset path supplies no
  callbacks, since its transport is already running. VB_START cannot be
  replayed by a codec reset recovery.
- HPOVOL also uses AUTODISABLE. Physical headphone unmute now follows the
  bounded depop sequence rather than preceding it. The existing final 100 ms
  settling interval is retained before unmute; R52's generic POST widget runs
  that interval after the kcontrol class. This conservative mute interval is
  intentional, not an assertion of identical write timestamps.
- Callback failures retain a distinct transport stage and no misleading I2C
  register attribution. Codec power-down remains bounded. The SST setup latch,
  partial-route rollback flags, DMA ownership and IRQ startup rules are unchanged.

The fixed board path establishes the complete existing SST route transaction
at the AIF boundary. Thus SST's own mixer/PGA commands also complete before
the codec DACs, instead of interleaving all unrelated component widgets with
a general-purpose DAPM scheduler. This preserves the supply-before-DAC and
route-before-amplifier dependencies without introducing a second partial-IPC
ownership mechanism. It is not a byte-for-byte transcript of the full Linux
graph traversal. No command payload, gain, routing mask, private patch, or
firmware operation changed.

Offline tests verify both callbacks' intermediate register states, reject
incomplete hooks before I2C, check one invocation per boundary, inject a timeout
at each boundary for both outputs, and check power-down and error retention.
The 374 preparation transfer-failure cases now also run through the mocked
transport hooks. Together with 134 diagnostic transfer failures, all 508
single-transfer failures pass. Additional filter/DAC and headphone-mute edge
checks pass. Native Haiku GCC 13.3.0 repeated these tests with real installed
headers and passed the kernel export and no-red-zone checks.

See [the R85 installation and testing record](driver_install_test_20260905_r85.md)
for hashes, target identity, activation, and the separate acoustic result.

/* end of speaker_sequence_audit_20260905.md */
