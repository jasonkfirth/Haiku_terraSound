#!/bin/sh
#
# Project: Haiku Terra Sound
# --------------------------
#
# File: terra_lpe_owner_build.sh
#
# Purpose:
#
#     Build the Intel SST/LPE owner and Terra multi_audio driver on Haiku.
#
# Responsibilities:
#
#     - use the ACPI resource ABI published by Haiku's driver SDK
#     - compile all kernel-driver translation units with strict warnings
#     - link against Haiku's _KERNEL_ export library
#     - run the offline RT5650 register-model test
#     - build the firmware diagnostic helper
#     - verify build tag, kernel dependency, and artifact hashes
#
# This file intentionally does NOT contain:
#
#     - installation into the active driver directory
#     - target reboot commands
#     - MMIO, firmware-copy, or playback tests
#

set -eu

stage=${1:-/boot/home/terra_sound_stage_20260727_kernel_abi1}
src="$stage/src"
out="$stage/out"

if [ ! -d "$src" ]; then
    echo "Missing staged source directory: $src" >&2
    exit 1
fi

for required in \
    TerraSound.cpp \
    TerraFirmwareFile.cpp \
    TerraFirmwareFile.h \
    fw_sst_22a8.bin \
    LICENCE.fw_sst_0f28 \
    TerraRt5650Codec.cpp \
    TerraRt5650Codec.h \
    TerraSoundDiagnostic.h \
    TerraUserCopy.h \
    TerraPcmAnalysis.h \
    TerraSstLpeClient.cpp \
    TerraSstLpe.cpp \
    TerraSstLpeModule.cpp \
    TerraSstLpe.h \
    TerraSstRegisters.h \
    terra_rt5650_codec_test.cpp \
    terra_user_copy_test.cpp \
    terra_pcm_analysis_test.cpp \
    terra_sst_firmware_copy.cpp \
    terra_media_tone_test.cpp \
    terra_speaker_self_test.cpp
do
    if [ ! -f "$src/$required" ]; then
        echo "Missing staged source file: $src/$required" >&2
        exit 1
    fi
done

acpi_header=/boot/system/develop/headers/private/kernel/acpi.h
if [ ! -f "$acpi_header" ]; then
    echo "Missing Haiku kernel ACPI resource header: $acpi_header" >&2
    exit 1
fi

kernel_exports=/boot/system/develop/lib/_KERNEL_
if [ ! -f "$kernel_exports" ]; then
    echo "Missing Haiku kernel export library: $kernel_exports" >&2
    exit 1
fi

# This driver owns a 32-bit DMA aperture from an x86-64 Haiku kernel.
kernel_arch=$(uname -m)
if [ "$kernel_arch" != x86_64 ]; then
    echo 'Terra Sound requires the x86-64 Haiku kernel and SDK.' >&2
    exit 1
fi

mkdir -p "$out"

strict_flags='-std=gnu++17 -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow -Wcast-align=strict -Wold-style-cast -Wzero-as-null-pointer-constant -Wformat=2 -Wformat-overflow=2 -Wformat-truncation=2 -Wduplicated-cond -Wduplicated-branches -Wlogical-op -Wnull-dereference -Wuseless-cast -Werror'
#
# Haiku x86-64 kernel ABI
#
# KernelAddon receives these options through TARGET_KERNEL_C++FLAGS in
# Haiku's KernelRules and ArchitectureRules. The standalone driver build must
# supply them explicitly. In particular, interrupt entry may use memory below
# rsp, so permitting GCC's userspace red zone corrupts leaf-function locals.
#
kernel_flags='-D_KERNEL_MODE=1 -fPIC -ffreestanding -finline -fno-semantic-interposition -fno-tree-vectorize -fno-exceptions -fno-use-cxa-atexit -mno-red-zone -fno-omit-frame-pointer'
# syscalls.h includes arch_config.h and arch_elf.h from system/arch/x86_64.
kernel_includes="-I$src -isystem /boot/system/develop/headers/private/kernel -isystem /boot/system/develop/headers/private/shared -isystem /boot/system/develop/headers/private/drivers -isystem /boot/system/develop/headers/private/i2c -isystem /boot/system/develop/headers/private/bus_managers -isystem /boot/system/develop/headers/private/system -isystem /boot/system/develop/headers/private/system/arch/x86_64 -isystem /boot/system/develop/headers/private/audio"

echo "Haiku ACPI resource header: $acpi_header"
g++ --version | head -n 1

# Word splitting is intentional for the controlled compiler option lists.
# shellcheck disable=SC2086
g++ $strict_flags $kernel_flags $kernel_includes \
    -c "$src/TerraSound.cpp" -o "$out/TerraSound.o"
# shellcheck disable=SC2086
g++ $strict_flags $kernel_flags $kernel_includes \
    -c "$src/TerraFirmwareFile.cpp" -o "$out/TerraFirmwareFile.o"
# shellcheck disable=SC2086
g++ $strict_flags $kernel_flags $kernel_includes \
    -c "$src/TerraRt5650Codec.cpp" -o "$out/TerraRt5650Codec.o"
# shellcheck disable=SC2086
g++ $strict_flags -D_KERNEL_MODE=1 $kernel_includes \
    -c "$src/terra_rt5650_codec_test.cpp" \
    -o "$out/terra_rt5650_codec_test.o"
g++ -o "$out/terra_rt5650_codec_test" \
    "$out/terra_rt5650_codec_test.o" "$out/TerraRt5650Codec.o"
"$out/terra_rt5650_codec_test"
echo 'TERRA_RT5650_TEST_COMPLETE'
# The range tests replace user_memcpy and never dereference their test addresses.
# shellcheck disable=SC2086
g++ $strict_flags $kernel_includes "$src/terra_user_copy_test.cpp" \
    -o "$out/terra_user_copy_test"
"$out/terra_user_copy_test"
echo 'TERRA_USER_COPY_TEST_COMPLETE'
# Check PCM measurements with the native compiler before packaging the driver.
# shellcheck disable=SC2086
g++ $strict_flags $kernel_includes "$src/terra_pcm_analysis_test.cpp" \
    -o "$out/terra_pcm_analysis_test"
"$out/terra_pcm_analysis_test"
echo 'TERRA_PCM_ANALYSIS_TEST_COMPLETE'
# shellcheck disable=SC2086
g++ $strict_flags $kernel_flags $kernel_includes \
    -c "$src/TerraSstLpeClient.cpp" -o "$out/TerraSstLpeClient.o"
# shellcheck disable=SC2086
g++ $strict_flags $kernel_flags $kernel_includes \
    -c "$src/TerraSstLpe.cpp" -o "$out/TerraSstLpe.o"
# shellcheck disable=SC2086
g++ $strict_flags $kernel_flags $kernel_includes \
    -c "$src/TerraSstLpeModule.cpp" -o "$out/TerraSstLpeModule.o"

g++ -nostdlib -shared -Wl,--no-undefined,-z,max-page-size=0x1000 \
    -o "$out/terra_sound" \
    "$out/TerraSound.o" "$out/TerraFirmwareFile.o" "$out/TerraRt5650Codec.o" \
    "$out/TerraSstLpeClient.o" "$kernel_exports"
g++ -nostdlib -shared -Wl,--no-undefined,-z,max-page-size=0x1000 \
    -o "$out/terra_sst_lpe" \
    "$out/TerraSstLpe.o" "$out/TerraSstLpeModule.o" "$kernel_exports"

#
# This helper is a small leaf function and necessarily spills four arguments
# in the unoptimized diagnostic build. The R57 artifact put those spills below
# rsp without reserving a frame. Require an explicit stack reservation in the
# new object so a future build-script regression cannot silently re-enable the
# userspace red zone.
#
header_disassembly=$(
    objdump -d -C "$out/TerraSound.o" \
        | awk '
            /<fill_sst_dsp_header\(.*>:/ {
                capture = 1
            }
            capture {
                print
            }
            capture && NF == 0 {
                exit
            }
        '
)
if [ -z "$header_disassembly" ] \
    || ! printf '%s\n' "$header_disassembly" | grep -q 'sub.*%rsp'
then
    echo 'Kernel red-zone verification failed for fill_sst_dsp_header().' >&2
    exit 1
fi

# shellcheck disable=SC2086
g++ $strict_flags "$src/terra_sst_firmware_copy.cpp" \
    -o "$out/terra_sst_firmware_copy"
# shellcheck disable=SC2086
g++ $strict_flags "$src/terra_media_tone_test.cpp" \
    -o "$out/terra_media_tone_test" -lbe -lmedia
# shellcheck disable=SC2086
g++ $strict_flags -I"$src" "$src/terra_speaker_self_test.cpp" \
    -o "$out/terra_speaker_self_test"

if ! strings "$out/terra_sound" | grep -q \
	'2026-09-12-r93-speaker-quarantine-1'
then
    echo 'Built driver does not contain the expected build tag.' >&2
    exit 1
fi

if ! strings "$out/terra_sst_lpe" | grep -q \
    '2026-08-04-lpe-owner-sata-gp0-1'
then
    echo 'Built owner module does not contain the expected build tag.' >&2
    exit 1
fi

if ! objdump -p "$out/terra_sound" | grep -q 'NEEDED.*_KERNEL_'
then
    echo 'Built driver is missing its _KERNEL_ dependency.' >&2
    exit 1
fi

if ! objdump -p "$out/terra_sst_lpe" | grep -q 'NEEDED.*_KERNEL_'
then
    echo 'Built owner module is missing its _KERNEL_ dependency.' >&2
    exit 1
fi

chmod 0755 "$out/terra_sound" "$out/terra_sst_lpe" \
    "$out/terra_sst_firmware_copy" "$out/terra_media_tone_test" \
    "$out/terra_speaker_self_test"
sha256sum "$out/terra_sound" "$out/terra_sst_lpe" \
    "$out/terra_sst_firmware_copy" "$out/terra_media_tone_test" \
    "$out/terra_speaker_self_test" \
    > "$out/SHA256SUMS"

ls -l "$out/terra_sound" "$out/terra_sst_lpe" \
    "$out/terra_sst_firmware_copy" "$out/terra_media_tone_test" \
    "$out/terra_speaker_self_test"
cat "$out/SHA256SUMS"
echo 'TERRA_BUILD_COMPLETE'

# end of terra_lpe_owner_build.sh
