<!--
    Project: Haiku Terra Sound
    File: driver_install_20260912_r91.md
    Purpose: Record the R91 installation on USB and eMMC.
    Responsibilities: Preserve build, compatibility, backup and readback evidence.
    This record does not establish driver activation or audible speaker output.
-->

# R91 dual-volume installation, September 12, 2026

Installed candidate: `2026-09-11-r91-beta6-startup-1`.
The user requested uploading the latest audio driver to both installations.
No reboot, live firmware command, playback, package update, browser change or
storage-driver change was performed. The maintained driver sources were not
edited during this installation.

The workspace is now `E:\Haiku\terraSound`; the former
`C:\Nextcloud\Haiku_terraSound` path no longer exists. The September 11
[startup review](beta6_startup_review_20260911.md), rather than the older R85
record, identifies the current reviewed source package.

## Target and build

Telnet at `192.168.250.3` confirmed `haiku64-fbc`, booted from USB
`/dev/disk/usb/0/0/1`, kernel hrev59869, with 1.9 GiB free. eMMC
`/dev/disk/mmc/0/2` was initially unmounted. A read-only mount at
`/boot/home/emmc_target` confirmed 7.4 GiB free and the separately updated
Beta 6 package `haiku-r1~beta6_hrev59866_79-1-x86_64.hpkg`.

Source archive SHA-256:
`062934f589e270ba1d1b225dc72f393a9602a03ee1f9026ea377a3389f738cee`.
Remote stage: `/boot/home/terra_sound_r91_beta6`.
All 25 extracted source, script, firmware and license hashes were compared
with the independently retained package manifest and matched.

The staged native build script completed under GCC 13.3.0 with status zero.
Its strict compilation, undefined-symbol link checks, kernel dependency and
no-red-zone checks passed. Native codec tests passed all 675 transfer-failure
cases, alongside the user-copy boundary and PCM-level suites. These are model
and build checks, not hardware playback tests.

The driver-facing headers were compared between the July source revision
`27b634271934d60f1405b4f78e7cf3b65844db93` and the exact Beta 6 release revision
`874f0cea9d07c6091817acf8e2cef61f2b2c453f`. The driver, I2C, kernel API,
directory lookup and syscall interfaces checked were unchanged. Other header
changes, including private lock helpers and CPU bookkeeping, were reviewed;
the changed operations are not used by this audio driver.

All 45 codec-module imports and 15 owner-module imports matched the exact
Beta 6 kernel by symbol name, version and type. The kernel reference SHA-256
is `72dfc506462acc8eae1bcae11a33c49bdd69fc7c8e6ac848deeae522aa80d19f`.
Both volumes received the same native audio artifacts. Unlike the separate
eMMC storage modules, these audio modules do not instantiate the private
IOSchedulerSimple class. No Beta 6 boot or runtime result is claimed here.

## Installed artifacts

Paths are relative to each volume's `home` directory.

| Artifact | Path | SHA-256 |
| --- | --- | --- |
| Codec/front end | `config/non-packaged/add-ons/kernel/drivers/audio/terra_sound` | `664fe313de63c0b6d668bc4a4ffeff20a5ed5db4f03bd1012abe72993759814b` |
| SST owner | `config/non-packaged/add-ons/kernel/drivers/audio/terra_sst_lpe` | `1a8c5d67ac0ad68aee91af1766e95e4fac6e50a978e8a1ed767ad9039c8c5054` |
| Firmware helper | `terra_sst_firmware_copy` | `3fc71efde044871b7e9a8b7d1a638480fd8fc14601c39efd71a588113489acc1` |
| Tone helper | `config/non-packaged/bin/terra_media_tone_test` | `fda14394cafa17c24433384d3a79e3ded30487b5b544545730d223c4200df33e` |
| Speaker helper | `config/non-packaged/bin/terra_speaker_self_test` | `80bf8b36ffebd50675d05d059dcbebe56b4310fea1b0a5072049a4b64207f47b` |
| Firmware | `config/non-packaged/data/firmware/intel/fw_sst_22a8.bin` | `5f79292e95e16f3cd708dbab0317951d17728cdeadaf3317f05003bd115213ee` |
| Intel license | `config/non-packaged/data/firmware/intel/LICENCE.fw_sst_0f28` | `60fbc9cccb455e1a3306c97db942d6f24fa93664be61d54c497637e6d0e2ae83` |

The dedicated audio-only installer passed shell syntax and ShellCheck checks.
It verified both volume identities and all source hashes, rejected symlinks
and stale staging files, and confirmed obsolete legacy/probe links were absent.
It backed up both existing sets before changing either. Changed files were
copied to checked `.next` files and renamed; byte-identical files were retained.
The firmware image was already correct on both volumes and was not rewritten.
No files were deleted.

Backup directory on each volume:
`home/terra_audio_install_backups/r91-20260912_101421`.
USB retains the prior R85 codec; eMMC retains its prior July codec and owner.
The backups are also included in the downloaded evidence archive.

`TERRA_DUAL_INSTALL_STATUS=0` and `TERRA_DUAL_INSTALL_COMPLETE` were observed.
After sync, eMMC was unmounted and remounted read-only. All 14 installed-file
hashes were independently compared on the workstation with the native
artifacts and firmware manifest. All matched. eMMC was then unmounted again.
Haiku remained responsive on the same USB boot, uptime 1:09 at 10:15 target
time. The final bounded syslog tail contained no panic or assertion; its HDA
and PS/2 failures were already present before installation.

## Evidence and remaining activation

Local evidence: `out/driver-install-20260912-r91`.
The native build log, objects and binaries are in `native-r91.tar.gz`, SHA-256
`dfc292df4c7a15585e19c385852f022437eef75bc43a1908346bb37d6fa7419f`.
The installer, logs, source/installed hashes, syslog tail and both original
file sets are in `install-evidence.tar.gz`, SHA-256
`5d98ca2ddf043dfe6bcce7cda4286e82dfb25015cfca8a27b9307feb6c600de5`.

Installation is complete on disk. The running modules were not deliberately
unloaded or restarted. A reboot is required before treating R91 as the active
driver. Speaker output and normal cold-start autoload remain untested on R91.

## Subsequent eMMC boot confirmation

At 12:51:56 target time on September 12, Telnet reconnection confirmed that
the user had booted from `/dev/disk/mmc/0/2`, running Beta 6 hrev59866+79 with
uptime one minute. The installed codec and owner hashes still matched the
table above. The live device report identified R91 and successful automatic
firmware loading from the home firmware directory, runtime four. Media Kit
had buffers, but no playback pipeline or stream had started. No tone or
manual firmware command was issued during this read-only reconnect check.

The system had 1948205056 bytes free memory, zero needed memory and all
2089263104 swap bytes free. The inspected 6000-byte startup log tail showed
successful firmware copy/autoload, Wi-Fi connection and AC power connected,
alongside the existing HDA and PS/2 startup errors. No panic or assertion was
present in that tail. This establishes R91 module loading and firmware
initialization on the actual eMMC Beta 6 boot, not speaker playback success.

<!-- end of driver_install_20260912_r91.md -->
