#!/bin/sh
#
# Project: Haiku Terra Sound
# --------------------------
#
# File: terra_lpe_owner_install.sh
#
# Purpose:
#
#     Install a previously verified Terra SST/LPE multi_audio build.
#
# Responsibilities:
#
#     - preserve the installed driver, owner, and userland helpers
#     - verify staged hashes before installation
#     - install a small owner in the device-manager module namespace
#     - install one RT5650/SST driver in the device-manager namespace
#     - install the Media Kit test helper outside the staging library path
#     - install the known SST image and its original redistribution license
#     - retire the duplicate legacy driver after preserving a backup
#     - remove obsolete probe links which can load firmware during enumeration
#
# This file intentionally does NOT contain:
#
#     - compilation
#     - driver loading or hardware access
#     - automatic reboot behavior
#

set -eu

stage=${1:-/boot/home/terra_sound_stage_20260727_kernel_abi1}
out="$stage/out"
driver_root=/boot/home/config/non-packaged/add-ons/kernel/drivers
active_owner="$driver_root/audio/terra_sst_lpe"
active_codec="$driver_root/audio/terra_sound"
active_bin="$driver_root/bin/terra_sound"
helper=/boot/home/terra_sst_firmware_copy
user_bin=/boot/home/config/non-packaged/bin
tone_helper="$user_bin/terra_media_tone_test"
self_test_helper="$user_bin/terra_speaker_self_test"
legacy_tone_helper=/boot/home/terra_media_tone_test
link_dir="$driver_root/dev/audio/terra_sound"
link_path="$link_dir/legacy"
obsolete_sound_probe_link="$driver_root/dev/audio/terra_sound_probe/0"
obsolete_lpe_probe_link="$driver_root/dev/audio/terra_lpe_probe/0"
backup_dir="$stage/backups"
firmware_dir=/boot/home/config/non-packaged/data/firmware/intel
firmware="$firmware_dir/fw_sst_22a8.bin"
firmware_license="$firmware_dir/LICENCE.fw_sst_0f28"

if [ ! -f "$out/terra_sound" ] \
    || [ ! -f "$out/terra_sst_lpe" ] \
    || [ ! -f "$out/terra_sst_firmware_copy" ] \
    || [ ! -f "$out/terra_media_tone_test" ] \
    || [ ! -f "$out/terra_speaker_self_test" ] \
    || [ ! -f "$out/SHA256SUMS" ]
then
    echo 'The verified build artifacts are incomplete.' >&2
    exit 1
fi

(cd "$out" && sha256sum -c SHA256SUMS)

# Firmware is shipped byte-for-byte. Check it before changing any installation.
printf '%s  %s\n' \
    '5f79292e95e16f3cd708dbab0317951d17728cdeadaf3317f05003bd115213ee' \
    "$stage/src/fw_sst_22a8.bin" | sha256sum -c -
if [ ! -s "$stage/src/LICENCE.fw_sst_0f28" ]; then
    echo 'The Intel firmware license is missing.' >&2
    exit 1
fi

if ! strings "$out/terra_sound" | grep -q \
	'2026-09-11-r91-beta6-startup-1'
then
	echo 'Refusing to install an unexpected driver build.' >&2
	exit 1
fi

if ! strings "$out/terra_sst_lpe" | grep -q \
    '2026-08-04-lpe-owner-sata-gp0-1'
then
    echo 'Refusing to install an unexpected owner build.' >&2
    exit 1
fi

if ! objdump -p "$out/terra_sound" | grep -q 'NEEDED.*_KERNEL_'
then
    echo 'Refusing to install a driver without the _KERNEL_ dependency.' >&2
    exit 1
fi

if ! objdump -p "$out/terra_sst_lpe" | grep -q 'NEEDED.*_KERNEL_'
then
    echo 'Refusing to install an owner without the _KERNEL_ dependency.' >&2
    exit 1
fi

mkdir -p "$backup_dir" "$link_dir" "$(dirname "$active_owner")" "$user_bin" "$firmware_dir"
stamp=$(date +%Y%m%d_%H%M%S)

if [ -f "$firmware" ]; then
    cp "$firmware" "$backup_dir/fw_sst_22a8.bin.$stamp"
fi
if [ -f "$firmware_license" ]; then
    cp "$firmware_license" "$backup_dir/LICENCE.fw_sst_0f28.$stamp"
fi
cp "$stage/src/LICENCE.fw_sst_0f28" "$firmware_license.next"
chmod 0644 "$firmware_license.next"
mv "$firmware_license.next" "$firmware_license"
cp "$stage/src/fw_sst_22a8.bin" "$firmware.next"
chmod 0644 "$firmware.next"
mv "$firmware.next" "$firmware"

if [ -f "$active_codec" ]; then
    cp "$active_codec" \
        "$backup_dir/terra_sound.codec.pre_lpe_owner5.$stamp"
fi
if [ -f "$active_owner" ]; then
    cp "$active_owner" \
        "$backup_dir/terra_sst_lpe.pre_lpe_owner5.$stamp"
fi
if [ -f "$active_bin" ]; then
    cp "$active_bin" "$backup_dir/terra_sound.bin.pre_lpe_owner5.$stamp"
fi
if [ -f "$helper" ]; then
    cp "$helper" "$backup_dir/terra_sst_firmware_copy.pre_lpe_owner5.$stamp"
fi
if [ -f "$tone_helper" ]; then
    cp "$tone_helper" \
        "$backup_dir/terra_media_tone_test.pre_lpe_owner5.$stamp"
fi
if [ -f "$self_test_helper" ]; then
    cp "$self_test_helper" \
        "$backup_dir/terra_speaker_self_test.pre_lpe_owner5.$stamp"
fi
if [ -f "$legacy_tone_helper" ]; then
    cp "$legacy_tone_helper" \
        "$backup_dir/terra_media_tone_test.home_staging.$stamp"
fi
cp "$out/terra_sst_lpe" "$active_owner.next"
chmod 0755 "$active_owner.next"
mv "$active_owner.next" "$active_owner"

cp "$out/terra_sound" "$active_codec.next"
chmod 0755 "$active_codec.next"
mv "$active_codec.next" "$active_codec"

#
# The legacy and device-manager loaders map separate copies of a module.
# Installing the same SST implementation in both namespaces creates two
# independent sets of locks, firmware state, and stream ownership. Keep only
# the device-manager instance used by /dev/audio/hmulti/terra_sound/0.
#
rm -f "$active_bin"
rm -f "$active_bin.next"

cp "$out/terra_sst_firmware_copy" "$helper.next"
chmod 0755 "$helper.next"
mv "$helper.next" "$helper"

cp "$out/terra_media_tone_test" "$tone_helper.next"
chmod 0755 "$tone_helper.next"
mv "$tone_helper.next" "$tone_helper"

cp "$out/terra_speaker_self_test" "$self_test_helper.next"
chmod 0755 "$self_test_helper.next"
mv "$self_test_helper.next" "$self_test_helper"

#
# LIBRARY_PATH starts with %A/lib, where %A is the executable directory.
# A historical /boot/home/lib tree contains pre-hrev59869 system libraries,
# including the old thread-creation syscall layout. A binary installed
# directly in /boot/home would load those libraries and fail spawn_thread().
#
rm -f "$legacy_tone_helper"

rm -f "$link_dir/0"
rm -f "$link_path"

#
# Haiku loads legacy driver links while /dev is enumerated. These two early
# diagnostic probes both own SST/LPE resources and one of them starts firmware
# from its module initialization path. Leaving either link installed permits
# Media Kit, a shell directory scan, or an unrelated diagnostic to load a
# second SST owner beside the production device-manager modules.
#
rm -f "$obsolete_sound_probe_link"
rm -f "$obsolete_lpe_probe_link"
rmdir "$(dirname "$obsolete_sound_probe_link")" 2>/dev/null || true
rmdir "$(dirname "$obsolete_lpe_probe_link")" 2>/dev/null || true
sync

if [ -e "$active_bin" ] || [ -L "$active_bin" ]; then
    echo 'Duplicate legacy SST driver is still installed.' >&2
    exit 1
fi
if [ -e "$link_path" ] || [ -L "$link_path" ]; then
    echo 'Duplicate legacy device link is still installed.' >&2
    exit 1
fi
if [ -e "$obsolete_sound_probe_link" ] \
    || [ -L "$obsolete_sound_probe_link" ] \
    || [ -e "$obsolete_lpe_probe_link" ] \
    || [ -L "$obsolete_lpe_probe_link" ]
then
    echo 'An obsolete SST/LPE probe link is still installed.' >&2
    exit 1
fi
if [ ! -f "$active_codec" ] || [ -L "$active_codec" ]; then
    echo 'RT5650 device-manager module must be a regular file.' >&2
    exit 1
fi

ls -l "$active_owner" "$active_codec" "$helper" "$tone_helper" \
    "$self_test_helper"
sha256sum "$active_owner" "$active_codec" "$helper" "$tone_helper" \
    "$self_test_helper"
echo "Backup directory: $backup_dir"
echo 'TERRA_INSTALL_COMPLETE'

# end of terra_lpe_owner_install.sh
