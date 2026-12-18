#!/bin/sh
#
# Project: Haiku Terra Sound
# --------------------------
#
# File: terra_lpe_owner_verify.sh
#
# Purpose:
#
#     Verify the LPE owner and Terra multi_audio driver after a target reboot.
#
# Responsibilities:
#
#     - verify the installed build identity and kernel dependency
#     - read the stored-state driver report without requesting MMIO
#     - confirm ACPI ownership, stable mappings, and IPC IRQ selection
#     - run only the firmware parser's no-hardware validation mode
#
# This file intentionally does NOT contain:
#
#     - reset, map-only, firmware-copy, DSP-start, or playback commands
#     - target filesystem writes
#     - reboot behavior
#

set -eu

driver_root=/boot/home/config/non-packaged/add-ons/kernel/drivers
active_owner="$driver_root/audio/terra_sst_lpe"
active_codec="$driver_root/audio/terra_sound"
legacy_bin="$driver_root/bin/terra_sound"
helper=/boot/home/terra_sst_firmware_copy
self_test_helper=/boot/home/config/non-packaged/bin/terra_speaker_self_test
multi_device=/dev/audio/hmulti/terra_sound/0
firmware=/boot/home/config/non-packaged/data/firmware/intel/fw_sst_22a8.bin
# Validate the same override that the kernel loader would select.
for candidate in \
    /boot/system/non-packaged/data/firmware/intel/fw_sst_22a8.bin \
    /boot/system/data/firmware/intel/fw_sst_22a8.bin \
    "$firmware"
do
    if [ -e "$candidate" ]; then
        firmware=$candidate
        break
    fi
done

uname -a
uptime

if [ ! -f "$active_owner" ]; then
    echo "Installed owner is missing: $active_owner" >&2
    exit 1
fi
if [ ! -f "$active_codec" ]; then
    echo "Installed RT5650 module is missing: $active_codec" >&2
    exit 1
fi
if [ ! -e "$multi_device" ]; then
    echo "Multi_audio device was not published: $multi_device" >&2
    exit 1
fi

if [ -e "$legacy_bin" ] || [ -L "$legacy_bin" ]; then
    echo 'Duplicate legacy SST driver is installed.' >&2
    exit 1
fi
if [ -L "$active_codec" ]; then
    echo 'RT5650 module must be a regular file.' >&2
    exit 1
fi

strings "$active_owner" \
	| grep '2026-08-04-lpe-owner-sata-gp0-1'
strings "$active_codec" \
	| grep '2026-09-11-r91-beta6-startup-1'
objdump -p "$active_owner" | grep 'NEEDED.*_KERNEL_'
objdump -p "$active_codec" | grep 'NEEDED.*_KERNEL_'

device_tree=$(listdev -d)
printf '%s\n' "$device_tree" \
    | grep 'drivers/audio/terra_sst_lpe/driver_v1'
printf '%s\n' "$device_tree" \
    | grep 'drivers/audio/terra_sound/driver_v1'

report=$(head -n 220 "$multi_device")
printf '%s\n' "$report"

printf '%s\n' "$report" | grep \
	'driver_build_tag: 2026-09-11-r91-beta6-startup-1'
printf '%s\n' "$report" | grep \
    'codec_speaker_self_test: active=no count=0'
printf '%s\n' "$report" | grep 'lpe_acpi_owner: attached'
printf '%s\n' "$report" | grep 'lpe_acpi_mapping_status: 0x00000000'
printf '%s\n' "$report" | grep \
    'lpe_acpi_lpe_resource: base=0x0000000091000000 size=0x0000000000200000'
printf '%s\n' "$report" | grep \
    'lpe_acpi_config_resource: base=0x000000009131e000 size=0x0000000000001000'
printf '%s\n' "$report" | grep \
    'lpe_acpi_firmware_resource: base=0x0000000020000000 size=0x0000000000200000'
printf '%s\n' "$report" | grep -E \
    'lpe_acpi_ssp2_mapping: virt=0xffffff[0-9a-f]{10} size=4096'
printf '%s\n' "$report" | grep -E \
    'lpe_acpi_iram_mapping: virt=0xffffff[0-9a-f]{10} size=81920'
printf '%s\n' "$report" | grep -E \
    'lpe_acpi_dram_mapping: virt=0xffffff[0-9a-f]{10} size=163840'
printf '%s\n' "$report" | grep -E \
    'lpe_acpi_shim_mapping: virt=0xffffff[0-9a-f]{10} size=256'
printf '%s\n' "$report" | grep -E \
    'lpe_acpi_mailbox_mapping: virt=0xffffff[0-9a-f]{10} size=4096'
printf '%s\n' "$report" | grep -E \
    'lpe_acpi_ddr_mapping: virt=0xffffff[0-9a-f]{10} size=2097152'
printf '%s\n' "$report" | grep 'lpe_acpi_ipc_irq: 29'
printf '%s\n' "$report" | grep 'sst_ssp2: status=0x00000000'
printf '%s\n' "$report" | grep \
    'lpe_pmc_clock0: status=0x00000000 base=0x00000000fed03000'
printf '%s\n' "$report" | grep \
    'lpe_ssp2_gpio: status=0x00000000 base=0x00000000fed85000 match=yes'
printf '%s\n' "$report" | grep \
    'lpe_strago_sata_gp0: status=0x00000000 base=0x00000000fed85000 match=yes high=yes'
printf '%s\n' "$report" | grep \
    'lpe_mclk_gpio: status=0x00000000 base=0x00000000fed9c000 match=yes'
printf '%s\n' "$report" | grep \
    'lpe_audio_gpio_activity: status=0x00000000 samples=1024'
printf '%s\n' "$report" | grep \
    'lpe_txd_frame_activity: status=0x00000000 samples=8192'
printf '%s\n' "$report" | grep \
    'lpe_frame_sync_timing: status=0x00000000'

if [ ! -x "$helper" ] || [ ! -f "$firmware" ]; then
    echo 'Firmware validation prerequisites are missing.' >&2
    exit 1
fi
if [ ! -x "$self_test_helper" ]; then
    echo 'The speaker self-test helper is not installed.' >&2
    exit 1
fi

"$helper" "$firmware" "$multi_device" validate-firmware

echo '=== current boot faults ==='
if [ -f /boot/system/var/log/syslog ]; then
    current_boot_log=$(strings /boot/system/var/log/syslog \
        | awk '/LPE owner: init start, build 2026-08-04-lpe-owner-sata-gp0-1/ {
            capture = 1
        }
        capture {
            print
        }')
    printf '%s\n' "$current_boot_log" \
        | grep -n -i -E 'panic|page fault|terra_sound|LPE owner' \
        | tail -n 160 || true
    if printf '%s\n' "$current_boot_log" \
        | grep -q -i -E 'PANIC:|page fault'; then
        echo 'The current owner build entered the kernel debugger.' >&2
        exit 1
    fi
fi

echo 'TERRA_VERIFY_COMPLETE'

# end of terra_lpe_owner_verify.sh
