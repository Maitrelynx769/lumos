#!/bin/sh
set -eu

usage() {
    echo "usage: install-bios.sh ISO TARGET_IMAGE" >&2
    echo "       install-bios.sh --device DEVICE --yes-I-UNDERSTAND-DESTRUCTIVE ISO" >&2
    exit 2
}

mode=image
if [ "${1:-}" = "--device" ]; then
    [ "$#" -eq 4 ] || usage
    mode=device
    device=$2
    confirmation=$3
    iso=$4
    [ "$confirmation" = "--yes-I-UNDERSTAND-DESTRUCTIVE" ] || {
        echo "refusing device installation without the explicit destructive confirmation" >&2
        exit 2
    }
else
    [ "$#" -eq 2 ] || usage
    iso=$1
    target=$2
fi

[ -f "$iso" ] && [ -r "$iso" ] || {
    echo "ISO source is not a readable regular file: $iso" >&2
    exit 1
}
iso_size=$(wc -c < "$iso")
[ "$iso_size" -gt 0 ] || {
    echo "ISO source is empty" >&2
    exit 1
}

if [ "$mode" = device ]; then
    [ -b "$device" ] || {
        echo "installation target is not a block device: $device" >&2
        exit 1
    }
    if command -v lsblk >/dev/null 2>&1; then
        target_type=$(lsblk -dn -o TYPE "$device" 2>/dev/null)
        [ "$target_type" = "disk" ] || {
            echo "refusing a partition or non-disk device: $device" >&2
            exit 1
        }
        if lsblk -ln -o MOUNTPOINT "$device" 2>/dev/null | grep -q '[^[:space:]]'; then
            echo "refusing a device with mounted filesystems: $device" >&2
            exit 1
        fi
    elif command -v findmnt >/dev/null 2>&1 && findmnt -S "$device" >/dev/null 2>&1; then
        echo "refusing a mounted device: $device" >&2
        exit 1
    fi
    dd if="$iso" of="$device" bs=4M conv=fsync
    if command -v blockdev >/dev/null 2>&1; then
        blockdev --flushbufs "$device"
    fi
    printf 'Lumos BIOS installed on %s\n' "$device"
    exit 0
fi

target=$2
if [ -e "$target" ] && [ ! -f "$target" ]; then
    echo "image target is not a regular file: $target" >&2
    exit 1
fi
if [ -e "$target" ] && [ "$iso" -ef "$target" ]; then
    echo "source and target must be different files" >&2
    exit 1
fi
if command -v findmnt >/dev/null 2>&1 && findmnt -S "$target" >/dev/null 2>&1; then
    echo "refusing a mounted image target: $target" >&2
    exit 1
fi
dd if="$iso" of="$target" bs=1M conv=fsync
truncate -s "$iso_size" "$target"
printf 'Lumos BIOS image installed on %s\n' "$target"
