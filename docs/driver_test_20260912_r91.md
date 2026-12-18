<!--
    Project: Haiku Terra Sound
    File: driver_test_20260912_r91.md
    Purpose: Record R91 activation and the first bounded speaker test.
    Responsibilities: Separate initialization, transport and acoustic results.
    This file does not claim that register readback proves analog sound output.
-->

# R91 reboot and speaker test, September 12, 2026

Result: automatic firmware loading works on this USB boot, but the speakers
remain silent. The user heard no sound, and the room recording did not show
a sustained 440 Hz test tone. No crash occurred during this bounded pass.

The user explicitly requested a reboot and test after the
[dual-volume installation](driver_install_20260912_r91.md).
The installed codec and owner hashes were rechecked before reboot. Telnet
confirmed `haiku64-fbc`, USB `/dev/disk/usb/0/0/1`, uptime 3:39. A low-battery
entry was reported to the user. No disk or driver file was changed.

`shutdown -rq` was sent at 12:45:10 target time. The session closed; the
workstation observed ICMP timeouts from 12:45:24 through 12:45:50 and a reply
at 12:45:54. Reconnection at 12:46:19 showed uptime zero minutes, the same
USB root, and hrev59869. This was not an eMMC Beta 6 boot.

## Cold-start result

The read-only device report returned the live tag
`2026-09-11-r91-beta6-startup-1`. Media Kit had already requested buffers:

- Autoload attempted once, status zero, from
  `/boot/home/config/non-packaged/data/firmware/intel/fw_sst_22a8.bin`.
- Firmware runtime four, copy status zero, flags `0xc0300007`.
- Buffer setup stage seven, status zero, cloned to media_addon_server team 179.
- No DSP stream allocated or running yet; no exchanges or interrupts yet.
- Codec confirmed, playback not initialized, both amplifiers stopped.

No manual firmware helper was run before or after this test. The former
manual cold-start dependency is therefore removed for this observation.

## One normal Media Kit tone

The installed, hash-verified tone helper ran once with `--seconds 3`, under
a twelve-second timeout. It used its quiet setting, amplitude 6144 and player
volume 0.35. It exited zero with 600 callbacks, 144000 stereo frames,
`format_error=no` and `TERRA_BOUNDED_TONE_COMPLETE`.

The in-tone report, requested after 1.5 seconds, recorded:

| Check | Result |
| --- | --- |
| Jack | Absent, detect value `0x0222` |
| Route | Speakers active, headphones stopped |
| Codec | Initialized and playing, setup status zero, reset recoveries zero |
| Speaker register checks | Passed; acoustic output explicitly unverified |
| SST pipeline | Runtime five, setup status zero, 447939 us |
| IRQ | 29, 216 periods, zero underruns and unknown messages |
| Exchanges | 216 hardware, one startup software, zero fallback |
| Nonzero data | 213 periods, 960 nonzero bytes in the inspected period |
| PCM levels | Both channel peaks 3447, all 240 frames nonzero, no full-scale samples |
| Firmware positions | Ring 207360 bytes, hardware 205440 bytes |

After producer shutdown, hardware exchanges reached 542, with zero fallback
and underruns. The current period was all zero, including both channel peaks
and its checksum. Media Kit retained its silent stream; the tone helper was
no longer running. This does not test driver-owner close/reopen or force-stop.

The captured log tails contain no panic, assertion or page-fault report. The
normal IRQ-install message appeared during playback. Existing USB SCSI
operation `0x35` rejection and HDA/PS2 startup errors predate this tone and
were not changed or attributed to it. At the final check, uptime was over two
minutes, both media servers remained present, free memory was 1938366464
bytes, needed memory zero, and all 689684480 bytes of swap were free.

## Acoustic result and evidence

The user confirmed a room microphone connected to this PC's Realtek input.
The previously used DirectShow endpoint was re-enumerated before recording.
Capture covered 15.984979 seconds at 48 kHz stereo PCM16, including the single
tone request. It completed normally with no clipped samples. Neither channel
showed a sustained 440 Hz fundamental or matching 1320/2200 Hz pattern.

Overall microphone RMS was -51.25/-51.79 dBFS and peak -28.32/-29.43 dBFS.
These include room transients and are not calibrated sound-pressure levels.
The user independently confirmed: "No sound heard."

Local evidence: `out/playback-evidence/20260912_r91_speaker_pass1`.
Remote reports: `/boot/home/terra_sound_r91_beta6/speaker_pass1`.

- `evidence.tar.gz`, reports and log tails, SHA-256
  `47699e715f8158eb59a6d8309c41312a347b6c9c63f9f980ea8acb21144adf04`.
- `room-microphone.wav`, SHA-256
  `8271ed50b42c16fca56e9878956bbcbf3574e259b26a8be9ca7f545d3f51cdb5`.
- `capture.stdout.log` and `capture.stderr.log`, recorder evidence.
- Spectral measurements are reproducible with `scripts/analyze_haiku_tone.py`.

The machine remains running R91 from USB. The eMMC installation remains
unchanged from the prior dual-volume upload and was not mounted in this pass.
Headphones were not tested on R91. Advancing DMA positions and matching codec
registers do not establish correct serial samples, clocks or analog output;
the precise remaining speaker fault is still unresolved.

<!-- end of driver_test_20260912_r91.md -->
