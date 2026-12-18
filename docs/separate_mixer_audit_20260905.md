# Separate speaker/headphone mixer audit, 2026-09-05

Purpose: Answer whether independent mixer controls could explain the silent
Terra speaker path. This is a source/state comparison, not a live mixer change.

## Finding

The [September 12 distro-configuration comparison](alsa_config_research_20260912.md)
adds two differences not covered by this Terra-only comparison: the distro's
dual-DAC speaker mixer route and EDGAR-derived hardware EQ table. Neither is
yet a demonstrated Terra fix. The R91 validator explicitly requires the
DAC2 mixer inputs to be disabled, so its success does not qualify that broader
Linux configuration.

Subsequent source tracing found a real ordering error that the static mixer
values cannot expose. See [the speaker sequence audit](speaker_sequence_audit_20260905.md).
Its AUTODISABLE correction supersedes the earlier claim below that the speaker
power/mute sequence is equivalent. A working Linux boot is optional evidence,
not a prerequisite for continuing that source audit.

RT5650 has independent speaker and headphone volume, channel-switch, DAPM
mute, routing, and amplifier controls. They share the SST playback chain and
the DAC1 digital volume. Haiku advertises zero hardware mixer controls to
Media Kit, but programs both output paths directly. There is no additional
unapplied Media Kit speaker-slider value in this implementation.

The September 5 silent in-tone snapshot decodes as follows, using the pinned
Linux control definitions rather than the driver's summary flags:

| Linux control | Register/field | Captured state |
| --- | --- | --- |
| Speaker Channel Switch | `01`, bits 14/6, inverted | Left/right on |
| SPKVOL L/R Switch | `01`, bits 15/7, inverted | Left/right on |
| Speaker Playback Volume | `01`, six-bit left/right fields, inverted | `0c0c`: -6 dB both channels |
| Speaker ClassD Playback Volume | `4a`, bits 2:0 | Value 4: 0 dB |
| Headphone Channel Switch | `02`, bits 14/6, inverted | Left/right off |
| HPOVOL L/R Switch | `02`, bits 15/7, inverted | Left/right off |
| Headphone Playback Volume | `02`, six-bit left/right fields, inverted | `d1d1`: -13.5 dB both channels, behind the mutes |
| DAC1 Playback Volume | `19`, seven-bit fields starting at bits 9/1 | `afaf`: 0 dB both channels |

For the output-volume controls, Linux defines logical maximum 39, inversion,
and a -46.5 dB base with 1.5 dB steps. Therefore raw 12 becomes logical 27 and
-6 dB; raw 17 becomes logical 22 and -13.5 dB. The shared DAC scale starts at
-65.25 dB in 0.75 dB steps, so logical 87 is 0 dB. Class-D has its own scale;
its raw value must not be decoded with the output-volume formula.

These levels are not acoustical measurements. They show no obvious software
mute or zero-gain condition in the captured control fields. They do not prove
that the codec's analog gain circuitry latched the value or emitted a waveform.

## Other speaker-specific controls

Terra's UCM enables `Ext Spk Switch`, disables `Ext HP Switch`, and separately
opens the SPK MIXL/R and SPOL/SPOR paths. The machine driver implements the
external-device switches as DAPM pin switches. `Ext Spk` connects to SPOL/SPOR
and the platform-clock supply; it has no external GPIO callback. Haiku's
speaker power/mute sequence implements the corresponding fixed route.

The platform-clock callback changes to the codec RC clock on power-down; it
does not issue an extra speaker-specific enable on power-up. The speaker
event enables class-D power and its detector clock. Those captured fields
match the implementation. This finding must not be generalized to other
Chromebooks with a separate external speaker amplifier.

Linux's Speaker Playback Volume setter has a special 25 MHz RC-clock sequence
and delayed release after 200 ms. Haiku already retains this in
`rt5650_set_speaker_volume()`. A writable speaker slider must use that path,
not a bare register write. Neither a readback match nor a slider alone would
establish correct analog timing.

The three SST gain controls are shared by the headphone and speaker path.
Haiku's IPC command programs left/right unity and the documented ramp. The
last test reached the speaker route with hardware exchanges and nonzero PCM,
so no new gain/mute write was justified by this audit.

## Source anchors

Primary authority is ChromiumOS R52 revision
`72862e82e8292ef7a71217fa974779a1289d1391` and Terra overlay revision
`fa240298fbf4b26fbd2824ac1254188b704f56d6`:

- `third_party/linux_audio/chromeos-r52-kernel/sound/soc/codecs/rt5645.c`:
  TLV scales near 622, speaker-volume callback near 726, ordinary controls
  near 756, output mixers near 1180, DAPM mute controls near 1646, speaker
  event near 1828, and power widgets near 2157.
- The adjacent `rt5645.h`: volume and mute field definitions near 222.
- `sound/soc/intel/boards/cht_bsw_rt5645.c`: platform clock, endpoints,
  routes, and pin switches near 65-150.
- `third_party/chromeos_board_overlays/overlay-terra/chromeos-base/`
  `chromeos-bsp-terra/files/audio-config/ucm-config/chtrt5650/HiFi.conf`.
- The TERRA2 and TERRA3 CRAS configurations cap speakers at -6 dB and
  headphones at -13.5 dB, despite differing intermediate curves.
- `TerraRt5650Codec.cpp`: independent mixer setup, clocked speaker-volume
  setter, and speaker power/mute sequence.
- `TerraSound.cpp`: `terra_multi_list_mix_controls()` returns zero controls.

Upstream [Linux v4.9 codec source](https://raw.githubusercontent.com/torvalds/linux/v4.9/sound/soc/codecs/rt5645.c)
confirms the independent controls; it is supplementary to the exact R52 tree.
The [Linux DAPM documentation](https://docs.kernel.org/sound/soc/dapm.html)
explains the distinction between stream state, mixer paths, and power widgets.

## Changes and next evidence

Only a misleading source comment was corrected: it previously described all
codec gain as unity, omitting the separate board-limited output gains. No
driver behavior, live control, installed binary, or playback state was changed.

Prepared `tools/linux/terra_speaker_snapshot.sh` to collect three separate
snapshots under the working Linux installation: idle, audibly playing through
speakers, and stopped. It records ALSA controls, PCM parameters, codec runtime
power, available regmap/cache state, selected DAPM widgets, and logs. Each
external collector command has a timeout. It refuses an existing output
directory and records failed/missing reads in `status.log`.

The collector does not play audio, change controls, mount debugfs, enable
tracing, bypass the register cache, or reboot. Regmap reads can use cached
values or perform driver-managed I2C/private-bank operations, so its register
dump must not be described as a guaranteed live hardware dump. It is a state
capture, not an initialization write trace.

Example on Linux after checking `/proc/asound/cards` for the correct card:

```sh
sudo sh terra_speaker_snapshot.sh 0 idle /tmp/terra-linux-idle
# Start known-working speaker audio normally, then capture while it is audible.
sudo sh terra_speaker_snapshot.sh 0 speakers-playing /tmp/terra-linux-playing
# Stop playback normally, then capture the resulting idle state.
sudo sh terra_speaker_snapshot.sh 0 stopped /tmp/terra-linux-stopped
```

Shell syntax and help checks passed on the local Git Bash shell. No Linux
hardware capture has run yet. Haiku remains running on USB; no boot setup was
changed. If the snapshots do not expose the difference, capture a scoped Linux
register-write/DAPM transition trace next. Do not infer full sequencing
equivalence from matching final register values.

/* end of separate_mixer_audit_20260905.md */
