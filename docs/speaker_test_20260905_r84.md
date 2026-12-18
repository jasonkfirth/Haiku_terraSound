# R84 bounded speaker test, 2026-09-05

Purpose: Record one user-authorized speaker playback attempt and identify any
new failure reported by the driver. This record does not claim a speaker fix.

## Result

The speakers remained silent. The user was beside the Chromebook and confirmed
no audible output. The synchronized room recording contains no sustained
three-second 440 Hz fundamental or corresponding 1320/2200 Hz pattern.

The machine remained responsive. No new kernel or Media Kit failure was found.
R84's speaker-path checks did not identify a configuration mismatch, so this
pass does not establish the root cause of speaker silence.

## Scope and prerequisites

- Same active USB installation, kernel hrev59869, R84 driver hash verified.
- Driver, firmware loader, tone helper, and firmware hashes matched the
  retained installation manifest and known 701,694-byte firmware image.
- Preflight: uptime 8:21, about 1.8 GiB RAM free, zero needed memory.
- Runtime was zero before testing. One guarded whole-image `safe-load`
  succeeded with flags `0xc0300007` and reached runtime four.
- One normal Media Kit request: 440 Hz square wave, three seconds, quiet
  amplitude 6144 and player volume 0.35. The producer had a 12-second timeout.
- No haptic/self-test operation, mixer override, raw register experiment,
  driver replacement, package update, or reboot was performed.

## Runtime evidence

The producer returned zero with 599 callbacks and 143,760 frames, no format
error, and `TERRA_BOUNDED_TONE_COMPLETE`.

The in-tone report showed:

| Check | Observed result |
| --- | --- |
| Jack and route | Jack absent, speaker route selected, headphone amplifier stopped |
| Codec | Initialized, playback enabled, speaker amplifier reported active |
| New speaker check | All 21 masked register checks passed |
| Failure tracking | Playback failure stage/status zero, no reset recovery |
| SST startup | Runtime 5, SSP and route configured, setup status zero |
| Stream | Allocated and running, IRQ 29 installed |
| Exchanges | 213 hardware, 1 startup software exchange, 0 fallback exchanges |
| Firmware faults | 0 underruns, 0 unknown messages |
| PCM | All 960 inspected period bytes nonzero, checksum `0xebe073fc` |
| Firmware position | Ring 204,480 bytes, hardware 202,560 bytes |
| Serial activity | TXD changes observed; this is not a decoded sample-word trace |

After the producer stopped, hardware exchanges had advanced to 534 and the
current period contained zero nonzero bytes with checksum zero. Media Kit
retained its silent stream. This is not a tone left playing. Speaker self-test
count remained zero. The final health check returned at uptime 8:28 with both
media servers present, no tone helper remaining, zero needed memory, and free
swap unchanged.

The only complete new lines between the bounded before/after syslog tails were
the expected SHIM reset/start, firmware-copy totals, and IRQ installation.
The differing partial first line is a consequence of taking fixed-size tails.
Pre-existing USB, touchpad, and other boot errors were not introduced by this
playback. No panic, assertion failure, or page fault appeared in these tails.

## Interpreting the checks

The speaker checker compares fields owned by the driver: serial format,
PLL/ASRC selection, DAC and speaker mixer routing, mute bits, and digital,
analog, volume, and class-D power controls. Passing proves those readable
fields matched the expected values at the snapshot. It does not prove valid
PCM words at the codec input, PLL lock, analog power-up completion, or an
electrical waveform at SPOL/SPOR.

The report's `prepare=pending` refers to combo-headset classification, not
speaker preparation. `present=no`, the successful speaker route, and the
zero playback failure status must be interpreted together. The owner's
`lpe_acpi_power_status=0x8000702b` is the existing explicit `B_NOT_SUPPORTED`
result for an unimplemented power-resource transition, not a newly observed
failure from this tone.

The route, power, serial, and analog snapshots match the retained August 9
R82 speaker pass. Private register `0x23` is `0x0004` in this pass versus
`0x0084` in that earlier silent pass. The pinned R52 Linux probe initializes
it to `0x0004`; this difference is recorded, not assigned a causal meaning
or used to justify a write. Both recorded states were silent.

The remaining discriminating evidence is a working Linux speaker-startup
trace and live codec state on this same machine, including sequence and
timing, or a decoded serial/output waveform. Known Linux/Windows speaker
success remains relevant; these Haiku measurements do not establish broken
speaker hardware.

## Acoustic evidence

The user confirmed a room microphone was connected to the Realtek input.
DirectShow recorded that endpoint for 13.987 seconds into 48 kHz stereo
16-bit PCM. It captured background activity without clipping. There was no
three-second tone signature in the spectrogram or half-second spectral bins.
The strongest exact 440 Hz half-second estimate was -91.56 dBFS, but it did
not persist over the playback interval. Nearby-bin levels varied similarly.
These are uncalibrated microphone measurements, not sound-pressure readings
or proof that an arbitrarily faint signal could not exist.

The dependency-free analyzer uses Hann-windowed Goertzel bins, reports
sinusoidal peak dBFS, and keeps channels separate. A synthetic 440 Hz signal
verified amplitude normalization, adjacent-bin rejection, and silence handling.

Evidence directory:
`out/playback-evidence/20260905_r84_speaker_pass1`.

- [In-tone report](../out/playback-evidence/20260905_r84_speaker_pass1/during.log)
- [Producer log](../out/playback-evidence/20260905_r84_speaker_pass1/tone.log)
- [Room recording](../out/playback-evidence/20260905_r84_speaker_pass1/room-microphone.wav)
- [Spectrogram](../out/playback-evidence/20260905_r84_speaker_pass1/room-spectrum.png)
- [Numerical analysis](../out/playback-evidence/20260905_r84_speaker_pass1/room-analysis.json)

Recording SHA-256:
`cf447b748a9a8d441135f17b1da7ca5fd5e9121a0d7cb6fd6e765b337efd41e1`.

Downloaded remote evidence archive SHA-256:
`fdcc276d1e87c37775dac59f9a105b43319168e3961c431d2d71972bf1e74469`.

## Follow-up mixer question

The user asked whether speaker and headphone mixers are independent. The
[separate mixer audit](separate_mixer_audit_20260905.md) confirms they are and
decodes the captured controls against the pinned Linux definitions. Speaker
mutes were open, speaker volume was -6 dB, Class-D gain and DAC1 gain were
0 dB, and headphone mutes were closed. No further live test or mixer write
was made on the basis of this audit.

/* end of speaker_test_20260905_r84.md */
