#!/bin/sh
set -eu

usage() {
    echo "usage: install-uefi-usb.sh IMAGE TARGET_IMAGE" >&2
    echo "       install-uefi-usb.sh --device DEVICE --yes-I-UNDERSTAND-DESTRUCTIVE IMAGE" >&2
    exit 2
}

mode=image
if [ "${1:-}" = "--device" ]; then
    [ "$#" -eq 4 ] || usage
    mode=device
    device=$2
    confirmation=$3
    source_image=$4
    [ "$confirmation" = "--yes-I-UNDERSTAND-DESTRUCTIVE" ] || {
        echo "refusing device installation without the explicit destructive confirmation" >&2
        exit 2
    }
else
    [ "$#" -eq 2 ] || usage
    source_image=$1
    target=$2
fi

[ -f "$source_image" ] && [ -r "$source_image" ] || {
    echo "source image is not a readable regular file: $source_image" >&2
    exit 1
}
source_size=$(wc -c < "$source_image")
[ "$source_size" -gt 0 ] || {
    echo "source image is empty" >&2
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
    dd if="$source_image" of="$device" bs=4M conv=fsync
    if command -v blockdev >/dev/null 2>&1; then
        blockdev --flushbufs "$device"
    fi
    printf 'Lumos UEFI USB image installed on %s\n' "$device"
    exit 0
fi

if [ -e "$target" ] && [ ! -f "$target" ]; then
    echo "image target is not a regular file: $target" >&2
    exit 1
fi
if [ -e "$target" ] && [ "$source_image" -ef "$target" ]; then
    echo "source and target must be different files" >&2
    exit 1
fi
if command -v findmnt >/dev/null 2>&1 && findmnt -S "$target" >/dev/null 2>&1; then
    echo "refusing a mounted image target: $target" >&2
    exit 1
fi
dd if="$source_image" of="$target" bs=1M conv=fsync
truncate -s "$source_size" "$target"
printf 'Lumos UEFI USB image installed on %s\n' "$target"
