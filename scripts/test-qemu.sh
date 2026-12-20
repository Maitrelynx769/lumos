#!/bin/sh
set -eu

image=$1
log=$2
expected=$3
qemu=${QEMU:-qemu-system-x86_64}
memory=${5:-128M}
firmware=${6:-}
firmware_vars=${7:-}
status=0
vars_tmp=
cleanup() {
    if [ -n "$vars_tmp" ]; then
        rm -f "$vars_tmp"
    fi
}
trap cleanup EXIT HUP INT TERM
if [ -n "$firmware_vars" ]; then
    vars_tmp=$(mktemp)
    cp "$firmware_vars" "$vars_tmp"
    firmware_vars=$vars_tmp
fi
rm -f "$log"
if [ -n "$firmware_vars" ]; then
    if [ "${4:-cdrom}" = "disk" ]; then
        timeout 20s "$qemu" \
            -drive if=pflash,format=raw,unit=0,file="$firmware",readonly=on \
            -drive if=pflash,format=raw,unit=1,file="$firmware_vars" \
            -drive "file=$image,format=raw,if=ide" -m "$memory" -display none \
            -serial "file:$log" -no-reboot >/dev/null 2>&1 || status=$?
    else
        timeout 20s "$qemu" \
            -drive if=pflash,format=raw,unit=0,file="$firmware",readonly=on \
            -drive if=pflash,format=raw,unit=1,file="$firmware_vars" \
            -cdrom "$image" -m "$memory" -display none \
            -serial "file:$log" -no-reboot >/dev/null 2>&1 || status=$?
    fi
elif [ -n "$firmware" ]; then
    if [ "${4:-cdrom}" = "disk" ]; then
        timeout 20s "$qemu" \
            -bios "$firmware" -drive "file=$image,format=raw,if=ide" -m "$memory" -display none \
            -serial "file:$log" -no-reboot >/dev/null 2>&1 || status=$?
    else
        timeout 20s "$qemu" \
            -bios "$firmware" -cdrom "$image" -m "$memory" -display none \
            -serial "file:$log" -no-reboot >/dev/null 2>&1 || status=$?
    fi
elif [ "${4:-cdrom}" = "disk" ]; then
    timeout 8s "$qemu" \
        -drive "file=$image,format=raw,if=ide" -m "$memory" -display none \
        -serial "file:$log" -no-reboot >/dev/null 2>&1 || status=$?
elif [ "${4:-cdrom}" = "cdrom" ]; then
    timeout 8s "$qemu" \
        -cdrom "$image" -m "$memory" -display none \
        -serial "file:$log" -no-reboot >/dev/null 2>&1 || status=$?
else
    echo "usage: test-qemu.sh IMAGE LOG EXPECTED [cdrom|disk] [memory] [firmware] [firmware_vars]" >&2
    exit 2
fi
if [ "$status" -ne 0 ] && [ "$status" -ne 124 ]; then
    cat "$log" >&2
    exit "$status"
fi
grep -F 'int3 returned' "$log"
grep -F 'Scheduler: preemptive switch OK' "$log"
grep -F 'RAMFS: self-test OK' "$log"
grep -F 'lumos> ' "$log"
grep -F "$expected" "$log"
