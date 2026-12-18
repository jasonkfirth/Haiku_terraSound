#!/bin/sh
#
# Project: Haiku Terra Sound
# --------------------------
#
# File: terra_lpe_owner_capture.sh
#
# Purpose:
#
#     Capture read-only boot and kernel-debugger evidence before replacing the
#     installed Terra sound driver.
#
# Responsibilities:
#
#     - identify the current Haiku boot and root filesystem
#     - locate current and previous syslog files
#     - print the latest panic, KDL, page-fault, and terra_sound context
#
# This file intentionally does NOT contain:
#
#     - target filesystem writes
#     - driver loading or installation
#     - hardware access or reboot commands
#

set -u

echo '=== system ==='
uname -a
uptime
df -h /boot

echo '=== installed driver ==='
ls -l \
    /boot/home/config/non-packaged/add-ons/kernel/drivers/audio/terra_sst_lpe \
    /boot/home/config/non-packaged/add-ons/kernel/drivers/audio/terra_sound \
    /boot/home/config/non-packaged/add-ons/kernel/drivers/bin/terra_sound \
    /boot/home/config/non-packaged/add-ons/kernel/drivers/dev/audio/terra_sound/0 \
    /boot/home/config/non-packaged/add-ons/kernel/drivers/dev/audio/terra_sound/legacy \
    /dev/audio/hmulti/terra_sound/0 \
    2>&1

echo '=== available logs ==='
for log in \
    /boot/system/var/log/previous_syslog \
    /var/log/previous_syslog \
    /boot/system/var/log/syslog \
    /var/log/syslog
do
    if [ -f "$log" ]; then
        ls -l "$log"
    fi
done

echo '=== previous boot fault context ==='
previous_log=''
for candidate in \
    /boot/system/var/log/previous_syslog \
    /var/log/previous_syslog
do
    if [ -f "$candidate" ]; then
        previous_log="$candidate"
        break
    fi
done

if [ -n "$previous_log" ]; then
    grep -n -i -E \
        'panic|kdl|page fault|general protection|map_physical|terra_sound|TerraSst' \
        "$previous_log" | tail -n 160
    echo '=== previous boot tail ==='
    tail -n 320 "$previous_log"
else
    echo 'No previous_syslog file was found.'
fi

echo '=== current boot driver context ==='
current_log=''
for candidate in /boot/system/var/log/syslog /var/log/syslog
do
    if [ -f "$candidate" ]; then
        current_log="$candidate"
        break
    fi
done

if [ -n "$current_log" ]; then
    grep -n -i -E 'terra_sound|808622A8|10EC5650' "$current_log" | tail -n 120
fi

echo 'TERRA_CAPTURE_COMPLETE'

# end of terra_lpe_owner_capture.sh
