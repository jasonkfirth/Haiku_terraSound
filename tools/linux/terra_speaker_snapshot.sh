#!/bin/sh
#
# Project: Haiku Terra Sound
# File: terra_speaker_snapshot.sh
# Purpose: Capture the working Linux card's mixer and power-state evidence.
# Responsibilities: Read ALSA, PCM, codec regmap, and selected DAPM state into
# a new evidence directory, keeping absent or inaccessible evidence explicit.
# This file intentionally does NOT play audio, set mixer controls, force codec
# power, bypass the register cache, mount debugfs, enable tracing, or reboot.
#

set -eu

usage()
{
    printf 'usage: %s CARD_NUMBER LABEL NEW_ABSOLUTE_OUTPUT_DIRECTORY\n' "$0"
    printf 'Capture idle, audibly playing speakers, and stopped as separate runs.\n'
    printf 'Run with sufficient read permissions; debugfs must already be mounted.\n'
}

if [ "$#" -eq 1 ] && [ "$1" = --help ]; then
    usage
    exit 0
fi
if [ "$#" -ne 3 ]; then
    usage >&2
    exit 2
fi

card=$1
label=$2
out=$3
case "$card" in
    ''|*[!0-9]*) echo 'Card must be a number.' >&2; exit 2 ;;
    *) ;;
esac
if [ "$card" -gt 31 ]; then
    echo 'Card number exceeds the supported ALSA range.' >&2
    exit 2
fi
case "$label" in
    ''|*[!A-Za-z0-9._-]*) echo 'Invalid capture label.' >&2; exit 2 ;;
    *) ;;
esac
case "$out" in /*) ;; *) echo 'Output directory must be absolute.' >&2; exit 2 ;; esac
if [ -e "$out" ] || [ -L "$out" ]; then
    echo 'Refusing to overwrite an existing evidence directory.' >&2
    exit 2
fi
system_name=$(uname -s)
if [ "$system_name" != Linux ]; then
    echo 'This collector runs on the Chromebook while it is booted into Linux.' >&2
    exit 2
fi
for tool in amixer aplay timeout find head cat date; do
    if ! command -v "$tool" >/dev/null 2>&1; then
        echo "Missing required tool: $tool" >&2
        exit 2
    fi
done
card_root="/proc/asound/card$card"
if [ ! -r "$card_root/id" ]; then
    echo "ALSA card does not exist or is unreadable: $card_root" >&2
    exit 2
fi
card_id=$(cat "$card_root/id")
case "$card_id" in
    *rt5650*|*rt5645*) ;;
    *) echo "Unexpected card identity: $card_id" >&2; exit 2 ;;
esac

# Each collector has a wall-clock bound. A failure is retained rather than
# mistaken for an empty/successful hardware snapshot. No source path is written.
umask 077
mkdir -- "$out"
capture()
{
    name=$1
    shift
    status=0
    timeout -k 1 8 "$@" > "$out/$name" 2> "$out/$name.stderr" || status=$?
    printf '%s status=%s\n' "$name" "$status" >> "$out/status.log"
}

{
    printf 'label=%s\ncard=%s\ncard_id=%s\n' "$label" "$card" "$card_id"
    date -u '+started_utc=%Y-%m-%dT%H:%M:%SZ'
    printf '%s\n' 'Snapshots are sequential, not atomic.'
    printf '%s\n' 'A register dump may contain cached values, not live bus reads.'
    printf '%s\n' 'This collector does not capture the initialization write sequence.'
} > "$out/metadata.txt"
capture uname.txt uname -a
capture cards.txt cat /proc/asound/cards
capture devices.txt aplay -l
capture mixer-contents.txt amixer -c "$card" contents
capture mixer-simple.txt amixer -c "$card" scontents
capture dmesg.txt dmesg

for pcm in "$card_root"/pcm*p/sub*; do
    [ -d "$pcm" ] || continue
    pcm_name=$(basename "$(dirname "$pcm")")-$(basename "$pcm")
    for field in status hw_params sw_params; do
        [ -e "$pcm/$field" ] || continue
        capture "pcm-$pcm_name-$field.txt" cat "$pcm/$field"
    done
done

for device in /sys/bus/i2c/devices/*10EC5650* /sys/bus/i2c/devices/*rt5650*; do
    [ -d "$device" ] || continue
    device_name=$(basename "$device")
    for field in name power/runtime_status power/control; do
        [ -e "$device/$field" ] || continue
        capture "codec-$device_name-$(basename "$field").txt" cat "$device/$field"
    done
done

# The codec owns the regmap lock and its readable/precious-register policy.
# Reading debugfs can still issue I2C reads (and private-bank index writes).
# Never force cache_bypass or runtime power to make this look more complete.
regmap_found=no
for map in /sys/kernel/debug/regmap/*; do
    [ -d "$map" ] || continue
    case "$map" in *10EC5650*|*rt5650*|*rt5645*) ;; *) continue ;; esac
    regmap_found=yes
    map_name=$(basename "$map")
    for field in name registers cache_only cache_bypass cache_dirty; do
        [ -e "$map/$field" ] || continue
        capture "regmap-$map_name-$field.txt" cat "$map/$field"
    done
done
printf 'codec_regmap_found=%s\n' "$regmap_found" >> "$out/metadata.txt"

# Do not read unrelated cards or debugfs controls with side effects. These
# named DAPM files show widget state; they do not enable or disable widgets.
if [ -d /sys/kernel/debug/asoc ]; then
    capture dapm-directories.txt find /sys/kernel/debug/asoc -maxdepth 4 -type d -name dapm
    while IFS= read -r dapm; do
        case "$dapm" in *rt5650*|*rt5645*|*10EC5650*) ;; *) continue ;; esac
        for widget in 'Ext Spk' 'Ext HP' 'Platform Clock' 'SPK amp' 'HP amp' \
            'SPK MIXL' 'SPK MIXR' 'SPKVOL L' 'SPKVOL R' 'SPOL MIX' \
            'SPOR MIX' 'DAC L1' 'DAC R1' 'PLL1'; do
            [ -f "$dapm/$widget" ] || continue
            printf '\npath=%s\n' "$dapm/$widget" >> "$out/dapm-state.txt"
            status=0
            timeout -k 1 3 head -c 8192 "$dapm/$widget" \
                >> "$out/dapm-state.txt" 2>> "$out/dapm-state.stderr" || status=$?
            printf 'dapm=%s status=%s\n' "$dapm/$widget" "$status" >> "$out/status.log"
        done
    done < "$out/dapm-directories.txt"
else
    printf '%s\n' 'asoc_debugfs=unavailable' >> "$out/metadata.txt"
fi

date -u '+finished_utc=%Y-%m-%dT%H:%M:%SZ' >> "$out/metadata.txt"
printf 'Snapshot saved to %s; inspect status.log for missing evidence.\n' "$out"
printf '%s\n' 'TERRA_LINUX_SNAPSHOT_COMPLETE'

# end of terra_speaker_snapshot.sh
