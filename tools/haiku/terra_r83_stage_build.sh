#!/bin/sh
#
# Project: Haiku Terra Sound
# --------------------------
#
# File: terra_r83_stage_build.sh
#
# Purpose:
#
#     Receive the current source set from the development workstation and
#     run the existing offline Haiku build and register-model tests.
#
# Responsibilities:
#
#     - receive the known source files over one-shot TCP connections
#     - place each file in the established owner-driver staging tree
#     - invoke the non-installing owner-driver build script
#
# This file intentionally does NOT contain:
#
#     - credentials or sshd use
#     - driver installation or reboot commands
#     - codec, firmware, MMIO, or playback operations
#

set -eu

host=192.168.250.6
port=18783
stage=/boot/home/terra_sound_stage_20260727_kernel_abi1
source_dir="$stage/src"
script_dir="$stage/scripts"

mkdir -p "$source_dir" "$script_dir" "$stage/out" "$stage/backups"

receive_file()
{
    destination=$1

    nc "$host" "$port" > "$destination"
    test -s "$destination"
    printf 'TERRA_RECEIVED %s\n' "$destination"
}

receive_file "$source_dir/TerraSound.cpp"
receive_file "$source_dir/TerraRt5650Codec.cpp"
receive_file "$source_dir/TerraRt5650Codec.h"
receive_file "$source_dir/TerraSoundDiagnostic.h"
receive_file "$source_dir/TerraUserCopy.h"
receive_file "$source_dir/TerraSstLpeClient.cpp"
receive_file "$source_dir/TerraSstLpe.cpp"
receive_file "$source_dir/TerraSstLpeModule.cpp"
receive_file "$source_dir/TerraSstLpe.h"
receive_file "$source_dir/TerraSstRegisters.h"
receive_file "$source_dir/terra_rt5650_codec_test.cpp"
receive_file "$source_dir/terra_user_copy_test.cpp"
receive_file "$source_dir/terra_sst_firmware_copy.cpp"
receive_file "$source_dir/terra_media_tone_test.cpp"
receive_file "$source_dir/terra_speaker_self_test.cpp"
receive_file "$source_dir/terra_rt5650_haptic_headphone.cpp"
receive_file "$script_dir/terra_lpe_owner_build.sh"
receive_file "$script_dir/terra_lpe_owner_install.sh"
receive_file "$script_dir/terra_lpe_owner_verify.sh"

echo TERRA_STAGE_COMPLETE
/bin/sh "$script_dir/terra_lpe_owner_build.sh" "$stage"

# end of terra_r83_stage_build.sh
