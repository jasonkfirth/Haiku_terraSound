# R84 driver installation, 2026-09-04

This record covers the user's explicit request to install the latest driver.
It does not authorize package upgrades or resume speaker experiments.

## Target and scope

- Chromebook at `192.168.250.3`, hostname `haiku64-fbc`.
- Kernel `hrev59869`, `R1~beta6+development`.
- Active `/boot`: USB BFS volume `/dev/disk/usb/0/0/1`.
- eMMC was not mounted and was not changed.
- Preflight: 2.1 GiB disk free, about 1.8 GiB RAM free, zero needed memory,
  and all configured swap free. No playback was started in this pass.

The explicit installation request supersedes the earlier deployment pause
for this driver only. The previous hard-lock cause is still not established;
installation is not evidence that it has been fixed.

## Build evidence

Candidate: `2026-09-04-r84-speaker-state-safety-1`.

The source archive hash was verified before extraction, and all 19 staged
source/script hashes matched the locally normalized files. Native compilation
used Haiku GCC 13.3.0, the installed ACPI headers, strict warnings with
`-Werror`, and the existing kernel ABI flags, including `-mno-red-zone`.

Both native tests passed: the codec register-model test, including 499
single-transfer failure cases, and the user-copy range test. Both kernel
modules passed the `_KERNEL_` dependency checks. The build also passed the
`fill_sst_dsp_header()` stack-reservation disassembly gate.

All five native artifacts were downloaded and independently hash-checked.
The [native build log](../out/haiku-lpe-owner5/20260904_231003-Pack/native/build-r84.log)
and [artifact manifest](../out/haiku-lpe-owner5/20260904_231003-Pack/native/SHA256SUMS)
are retained locally.

## Installed files and rollback

The guarded installer returned `TERRA_INSTALL_STATUS=0` and verified the
staged hashes before replacing the installed files. Installed codec hash:

`d8f039d4a3f3e4b73f24d66abb358ca3400fb866fbdb0203cee3a81c9617c744`

The owner module remains byte-identical to the previously installed owner:

`68d7ff64ff6604c3537a7f1863615c89b6174c74e0a2d1e11a7db32115650082`

Remote stage: `/boot/home/terra_sound_stage_20260904_r84`.

Backups are in that stage's `backups` directory, with suffix
`.pre_lpe_owner5.20260904_231248`. The previous codec is
`terra_sound.codec.pre_lpe_owner5.20260904_231248`; its hash was checked against
the pre-installation hash:

`eb0c070737c1e22ad75ff64ab1144f6bef400ec2bcb81040e48862cc8164acbb`

The owner and three installed helpers were also preserved. The obsolete
legacy driver/probe paths and `.next` files were absent before installation;
no unrelated files were removed. The firmware image was not replaced.

## Activation

After installation and `sync`, `shutdown -rq` was requested at approximately
23:13 target time. The Telnet connection closed and the address went offline.

On September 5 the user reported that the outage was a Wi-Fi issue. A standard
Plink Telnet session at `.3` confirmed activation at 07:27-07:28 target time:

- Uptime was 8 hours 13 minutes initially, then 8 hours 14 minutes. This is
  consistent with the requested reboot at about 23:13, not a fresh recovery
  immediately before the check.
- `/boot` remains `/dev/disk/usb/0/0/1`; eMMC is still not mounted.
- Installed codec and owner hashes match the manifest above.
- `/dev/audio/hmulti/terra_sound/0` exists, and its live report returns
  `driver_build_tag: 2026-09-04-r84-speaker-state-safety-1` successfully.
- Device-manager output shows both Terra modules attached. The codec identity
  is confirmed as `0x10ec/0x6419`, and the LPE resource mappings report success.
- Media Kit buffer setup reached stage 7 with status zero, including the
  user/kernel area mappings. This checks the real buffer setup path, not
  playback or the exchange loop.
- Codec preparation has not run, both amplifiers are stopped, firmware copy
  progress is zero, and the SST stream is neither allocated nor running.
  Self-test count, interrupt counts, and exchange counts are all zero.
- Free RAM is 1,937,166,336 bytes, needed memory is zero, and all configured
  swap is free. Media server and media add-on server are present.
- The filtered last 65,536 bytes of syslog show audio attachment, Wi-Fi link
  down/up, and successful DHCP assignment of `.3`. No `PANIC:`, `ASSERT FAILED`,
  or `page fault` match appeared in that inspected section. This is a bounded
  log check, not proof concerning every historical crash.

The live report was read once as an ordinary diagnostic request. It includes
codec and mapped-register snapshots; it is not purely a cached-state read.
No firmware validation write, firmware loading, playback, speaker self-test,
package change, driver replacement, or additional reboot was performed during
this check. The full `terra_lpe_owner_verify.sh` was not run because its parser
validation step writes a diagnostic request to the device. Installation and
activation are verified; audible speaker output remains unverified.

## Transfer notes

The .NET FTP client rejected a control reply, and individual curl uploads
later encountered a connection timeout. A single compressed source archive
uploaded successfully. The scripted Telnet client intermittently failed to
obtain a login prompt; standard Plink Telnet authenticated and its session
was retained through native build, installation, backup checks, and reboot.
These failures did not show memory pressure or a kernel panic in the live
checks. Do not equate a login timeout with proof of a hard lock.

The local workflow now supports offline `Pack`, archive/source hash checks,
bounded curl transfers with credentials on stdin, and explicit completion
markers for long single-command phases. It avoids an extra unauthenticated
Telnet probe except when waiting for post-reboot verification. The modified
end-to-end scripted `Stage` path has not been proven; this installation used
`Pack` and the retained standard Telnet session.

## Subsequently authorized speaker test

The user separately authorized one speaker playback test on September 5.
The guarded firmware load and three-second Media Kit request succeeded, but
the speakers remained silent by both the user's observation and the room
recording. The new speaker checks found no mismatch; no crash occurred.
See [the full test record](speaker_test_20260905_r84.md). No second tone or
experimental codec write followed the silent result.

/* end of driver_install_20260904_r84.md */
