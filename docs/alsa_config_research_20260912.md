<!--
    Project: Haiku Terra Sound
    File: alsa_config_research_20260912.md
    Purpose: Compare Linux distro audio fixes with R91's silent speaker route.
    Responsibilities: Preserve source provenance, differences and uncertainty.
    This file does not authorize or document a live driver/configuration change.
-->

# ALSA configuration comparison, September 12, 2026

The user's ALSA-config lead is relevant. The Braswell workaround restores
hardware mixer controls, not just the default audio device. It exposes two
differences from R91: an additional analog DAC2 route and a hardware EQ table.
Neither is established as the cause of Terra's silence. The existing checks
validate our selected ChromeOS-derived route, not every working Linux profile.

No Haiku connection, playback, build, deployment, mixer change or reboot took
place during this research. Only source downloads and this research record
were added locally.

## Which Linux fixes apply?

- Restoring `asound.state` reapplies named mixer controls. The
  [Braswell EDGAR fix](https://github.com/rgvxsthi/Braswell-EDGAR-Linux-Fixes/tree/aebf0a23c3f5ef9cb1ee2df9d52013daa0a98d45)
  explicitly distinguishes enabling speakers from subsequently unmuting
  headphones. Its state file contains a second, unrelated PCH card; never
  restore the whole file blindly or assume its numeric control IDs are stable.
- UCM selects a use case and output endpoint, then programs controls. ALSA's
  [speaker sequence](https://github.com/alsa-project/alsa-ucm-conf/blob/00175aa645c482111d096c3d8230f182a875d286/ucm2/codecs/rt5645/SpeakerEnableSeq.conf)
  handles the headphone and speaker switches separately. The device name is
  `Speaker`, singular, in the profiles inspected here.
- Some historical fixes address profile loading rather than hardware. The
  [2020 UCM correction](https://github.com/alsa-project/alsa-ucm-conf/commit/0c025ab9ddb2099b3ee18d5d11cdd3fd318b5609)
  fixes endpoint PCM declarations and priorities. Copying old UCM1 syntax into
  UCM2 is not a portable fix.
- GalliumOS's
  [module configuration](https://github.com/GalliumOS/galliumos-braswell/blob/22bdfcca7f0b7c8826d2ddd567e41f22f02993c9/etc/modprobe.d/alsa-chtrt5650.conf)
  orders SST ahead of HDA. The current Chromebook audio helper also offers
  SST versus SOF and installs the corresponding driver-selection setting.
  These choose Linux drivers, not an extra speaker amplifier switch.

Working R91 headphone loopback already argues against a completely missing
firmware image, wrong default PCM device or globally muted shared playback
chain. It does not rule out a speaker-only route or power-transition error.
See [the same-boot eMMC tests](driver_emmc_tests_20260912_r91.md).

## Compare controls with the actual silent snapshot

The EDGAR state contains 291 controls for `chtrt5650`; these were parsed
separately from PCH. The playback subset was checked against GalliumOS UCM,
current ALSA's shared RT5645 controls, the pinned R52 codec definitions and
`out/playback-evidence/20260912_r91_emmc/terra_audio_tests_20260912_r91/speaker-during.txt`.

| Control/path | Distro configuration | R91 silent speaker snapshot |
| --- | --- | --- |
| Speaker ordinary channel switches | Both on | Both on |
| SPKVOL automatic mutes | Both logically enabled | Physical mute bits both clear |
| Speaker analog volume | Logical 31: 0 dB | Logical 27: -6 dB, register `01=0c0c` |
| DAC1 digital volume | Logical 77: -7.5 dB | Logical 87: 0 dB, register `19=afaf` |
| Class-D gain | Value 4: 0 dB | Value 4: 0 dB |
| Speaker mixer DAC1 inputs | Enabled | Enabled |
| Speaker mixer DAC2 inputs | Enabled | Disabled, `46/47=003c` |
| Analog DAC2 source | Stereo DAC Mixer | Same selection, but DAC2 unpowered |
| Speaker hardware EQ | 15 populated register/value entries | Disabled, `b1=0000` |

The corresponding [GalliumOS profile](https://github.com/GalliumOS/galliumos-braswell/blob/22bdfcca7f0b7c8826d2ddd567e41f22f02993c9/usr/share/alsa/ucm/chtrt5650/HiFi.conf)
and [ALSA codec initialization](https://github.com/alsa-project/alsa-ucm-conf/blob/00175aa645c482111d096c3d8230f182a875d286/ucm2/codecs/rt5645/EnableSeq.conf)
are broader than Terra's R52 UCM. Our separate output attenuation follows
Terra's CRAS limits. Comparing individual slider numbers without their dB
scales or accounting for two simultaneously mixed DAC paths is misleading.
Nothing here justifies increasing live volume.

Use the `codec_register_power` line when decoding physical power. The same
report also has `dig1=0000` under an unperformed reset diagnostic. Its actual
power snapshot is `dig1=9b01`: DAC1 powered, DAC2 power bits `00c0` clear.

## Lead 1: DAC2 is not necessarily an unused IF2 input

The RT5650-specific Linux graph separates the digital `DAC L2/R2 Mux` from
the analog `A DAC2 L/R Mux`. The saved state selects Stereo DAC Mixer for the
latter, and that mixer receives the normal DAC1 stream. Consequently,
enabling the second analog DAC can carry IF1 playback even though the separate
digital DAC2 input mux says IF2. This follows the
[Linux codec graph](https://github.com/torvalds/linux/blob/v4.9/sound/soc/codecs/rt5645.c),
also present in our pinned R52 source.

R91 powers only analog DAC1 and opens only its speaker mixer inputs.
`TerraRt5650Codec.cpp:795` goes further: its path validator requires DAC2's
speaker mixer bits to remain muted. Therefore its successful check cannot
establish equivalence with the distro's dual-DAC route.

This is a testable configuration difference, not proof DAC1-only playback is
invalid. Terra's exact R52 UCM itself enables DAC1 only. Previous haptic tests
selected different sources and supplies; they are not this normal-PCM dual-DAC
configuration. A later experiment must account for the changed power graph,
validator, restoration and possible summed gain, not just clear one mute bit.

## Lead 2: distinguish distro hardware EQ from Terra's software EQ

The [current ALSA card profile](https://github.com/alsa-project/alsa-ucm-conf/blob/00175aa645c482111d096c3d8230f182a875d286/ucm2/Intel/chtrt5650/HiFi.conf)
loads the same EQ bytes as GalliumOS and the saved EDGAR state. Decoding the
big-endian pairs gives fourteen private coefficient writes and a final
`00b1=33e0`; unused entries are zero. Byte equality was verified locally.

The R52 kernel stores this control's table and applies it during the speaker
power-up event. With an empty table that loop performs no coefficient writes;
the class-D enable still runs. R91 explicitly leaves EQ disabled. Thus an
empty table does not omit a class-D power operation in the source.

Important provenance: the identical table is already in the R52 **EDGAR**
overlay but absent from **TERRA** at the same overlay revision. Terra instead
names CRAS software processing `speaker_eq`. These are not interchangeable.
The upstream profile's
[origin commit](https://github.com/alsa-project/alsa-ucm-conf/commit/c467ad7c43890c3f28dfaa24f0203d726902d311)
identifies an EDGAR-derived configuration tested on Samsung Chromebook 3.
These copies are not independent proof of a Terra hardware-EQ requirement.

This remains a secondary comparison candidate, not permission to transplant
another board's speaker tuning or claim EQ will cure total silence.

## What the next evidence should distinguish

1. Extend the offline comparison to the complete distro dual-DAC power graph,
   alongside the existing Terra DAC1-only fixture. Model actual RT5650 muxes;
   do not substitute the different RT5645 analog graph.
2. Keep the EQ comparison separate from routing and gain changes. Preserve
   safe limits and exact restoration if a bounded live experiment follows.
3. Do not repeat the already implemented 25 MHz speaker-volume clock fix as
   though it were new. Actual analog latching and delayed-work overlap remain
   beyond what the register-only fixture proves.
4. If using the planned Linux USB, first obtain audible speakers and record
   which kernel, driver, firmware and UCM actually produced them. Capture idle,
   audible playback and stopped states with the existing
   `tools/linux/terra_speaker_snapshot.sh`, plus the selected UCM files and an
   ALSA state export. A distro which is itself silent is not a golden baseline.

No USB was prepared. Do not automatically run the modern audio installer on a
live image: its [README](https://github.com/WeirdTreeThing/chromebook-linux-audio/blob/cd3c5f5c73cae02738b3b37e887a4b67579ef74c/README.md)
requires a full installation. Its
[configuration dispatcher](https://github.com/WeirdTreeThing/chromebook-linux-audio/blob/cd3c5f5c73cae02738b3b37e887a4b67579ef74c/functions.py)
and downloaded standalone UCM tree were inspected, not executed. The latter
has no `chtrt5650`/`rt5645` profile supplying an additional hidden Terra fix.

The full Haiku report also disrupts playback, as the previous A/B test showed.
Do not poll it during the next acoustic continuity measurement. That observer
effect does not explain silence throughout the speaker test.

## Retained source revisions

Clones are under `out/alsa-config-research-20260912/`:

| Directory | Revision |
| --- | --- |
| `alsa-ucm-conf` | `00175aa645c482111d096c3d8230f182a875d286` |
| `galliumos-braswell` | `22bdfcca7f0b7c8826d2ddd567e41f22f02993c9` |
| `edgar-fix` | `aebf0a23c3f5ef9cb1ee2df9d52013daa0a98d45` |
| `chromebook-linux-audio` | `cd3c5f5c73cae02738b3b37e887a4b67579ef74c` |
| `alsa-ucm-conf-cros` (standalone) | `a46dd193ab81ed71c4465453f5297f21e413769f` |

Existing primary references: ChromiumOS kernel
`72862e82e8292ef7a71217fa974779a1289d1391`, board overlays
`fa240298fbf4b26fbd2824ac1254188b704f56d6`. Their codec control definitions,
speaker event, RT5650-specific routes and Terra/Edgar UCM files were inspected.

<!-- end of alsa_config_research_20260912.md -->
