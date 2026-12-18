/*
    Project: Haiku Terra Sound
    File: driver_install_test_20260905_r85.md

    Purpose: Preserve R85 build, installation, and bounded playback evidence.
    Responsibilities: Separate source checks, activation, and acoustic results.
    This file intentionally does NOT declare hardware success from a model test.
*/

# R85 installation and test, 2026-09-05

## Scope and preflight

The user explicitly requested correcting the source findings, then testing
on Haiku. The [sequence audit](speaker_sequence_audit_20260905.md) records
the source changes and their limitations.

Telnet at `192.168.250.3` confirmed hostname `haiku64-fbc`, kernel hrev59869,
active USB BFS `/boot` on `/dev/disk/usb/0/0/1`, 2.1 GiB free disk, about
1.94 GB free RAM, no needed memory, and all 748195840 bytes of swap free.
Uptime at 08:43 target time was 9 hours 29 minutes. Media Kit remained alive
on the silent R84 stream. The bounded 64 KiB syslog check showed no new panic
or page-fault entry. This does not classify every historical hard lock.

No eMMC mount, package, firmware-image, browser, network configuration, or
drive cleanup change was made. The target reports GMT but differs by four
hours from workstation UTC; target wall times are retained as printed.

## Build and installation

Tag: `2026-09-05-r85-playback-sequence-1`.

Remote stage: `/boot/home/terra_sound_stage_20260905_r85`.

Local archive/native evidence:
`out/haiku-lpe-owner5/20260905_084248-Pack`.

Source archive SHA-256:
`4f23b3d37a657ca39cd9aa9418993758b8ffdc6af2ad6518770cab824259ae41`.

The archive hash was verified before extraction. All 19 staged source/script
hashes and all five native artifact hashes were independently verified against
the local normalized sources and downloaded files. Native GCC 13.3.0 passed
strict warnings, all 508 individual transfer failures, transport-boundary and
user-copy checks, kernel dependency checks, and the no-red-zone disassembly
gate. `TERRA_BUILD_STATUS=0` and `TERRA_BUILD_COMPLETE` were returned.

Native evidence archive SHA-256:
`5c67246c158b6835e0521e831d576c2896e4d101c78ff77ddeb27df1e5aaf185`.

Installed codec SHA-256:
`58ad58435cebd589d25cf3643d82f881c2c8dcd4e04913416010c24d7a77d4b5`.

The owner and all three helpers are byte-identical to R84. The installer
returned `TERRA_INSTALL_STATUS=0` at approximately 08:46. Backups have suffix
`.pre_lpe_owner5.20260905_084604` under the stage's `backups` directory. The
old codec backup hash matches the pre-install R84 hash:
`d8f039d4a3f3e4b73f24d66abb358ca3400fb866fbdb0203cee3a81c9617c744`.

Obsolete legacy driver/probe links and staging `.next` files were absent
before installation. No material file was deleted; installed files were
replaced with verified backups retained.

`shutdown -rq` was sent at 08:46:47 target time. The authenticated connection
closed, and ICMP timed out at 08:46:55 workstation wall time.

## Activation and playback

Activation was verified at 08:49:10 target time: uptime about one minute,
same USB `/boot`, live R85 tag, matching installed codec/owner hashes, and
the unchanged known firmware hash. Both output amplifiers were stopped and
runtime was zero before the test. The bounded syslog scan showed no panic,
assertion, or page-fault match.

One guarded whole-image `safe-load` succeeded, flags `0xc0300007`, firmware
size 701694 bytes, reaching runtime four. No experimental firmware mode or
codec-local self-test was used.

One normal Media Kit tone ran for three seconds at 440 Hz, quiet amplitude
6144 and player volume 0.35, under a 12-second process timeout. It returned
zero with 600 callbacks, 144000 frames, no format error, and
`TERRA_BOUNDED_TONE_COMPLETE`.

The in-tone report showed:

| Field | Result |
| --- | --- |
| Output | Jack absent, speakers selected, headphones stopped |
| Codec | Initialized/playing, no setup failure, no reset recovery or JD mismatch |
| Speaker checks | All checked configuration fields passed; acoustic output unverified |
| SST | Runtime 5, successful setup in 447103 us, allocated/running, IRQ 29 |
| Exchanges | 216 hardware, one startup software, zero fallback |
| Interrupts | 216 periods, zero underruns, zero unknown messages |
| PCM | 213 nonzero periods; inspected period 960 nonzero bytes, checksum `033d6974` |
| Firmware position | Ring 207360 bytes, hardware 205440 bytes |
| Codec-local diagnostic | Not run, count zero |

After the producer stopped, exchanges reached 735, the current period was all
zero, and its checksum was zero. Media Kit retained its silent stream; there
was no tone helper left running. The final health check at 08:54:09 returned
uptime six minutes, 1937612800 free memory bytes, zero needed memory, all
747683840 swap bytes free, and both media servers present. No crash or new
error appeared in the captured log tails. Their only complete new entries were
the expected SHIM reset/start, firmware-copy totals, and IRQ installation.

## Acoustic result

The same Realtek room-microphone endpoint was re-enumerated and captured for
13.987 seconds at 48 kHz stereo PCM16, covering the single tone request and
subsequent silence. Recording finished normally and neither channel clipped.
No sustained 440 Hz fundamental or accompanying 1320/2200 Hz pattern appeared.

Channel RMS was -64.28/-64.91 dBFS and peak was -51.42/-51.52 dBFS. The
strongest individual half-second 440 Hz bin anywhere in the recording was
-96.42/-96.01 dBFS, not a bounded three-second tone. These are digital
microphone levels, not calibrated SPL measurements.

Speaker output is still not demonstrated. Successful runtime counters and
matching register fields must not be reported as audible success. The user's
answer to the separate listening question was not yet received when this
record was written. No repeated tone, volume increase, haptic mode, or mixer
override followed this result.

Evidence directory:
`out/playback-evidence/20260905_r85_speaker_pass1`.

It contains the room recording/capture logs, installer log, before/load/during/
after driver reports, tone output/status, and syslog tails. Remote evidence
is under `/boot/home/terra_sound_stage_20260905_r85/speaker_pass1`.

Evidence archive SHA-256:
`5187a6d8173289d2a601d3a97fc89d789e6837060e89a6d6fdaceb94c537a49a`.

Room recording SHA-256:
`5720aaf7947cc005a81f9403d7753ef82116e78131ef533e3743a2e099ce49ec`.

The analysis is reproducible with `scripts/analyze_haiku_tone.py` against that
recording. R85 remains installed on USB, with the verified R84 backup retained.
eMMC remains unchanged.

/* end of driver_install_test_20260905_r85.md */
