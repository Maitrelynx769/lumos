#!/bin/sh
set -eu

image=$1
log=$2
expected=$3
qemu=${QEMU:-qemu-system-x86_64}
memory=${5:-128M}
status=0
rm -f "$log"
if [ "${4:-cdrom}" = "disk" ]; then
    timeout 8s "$qemu" \
        -drive "file=$image,format=raw,if=ide" -m "$memory" -display none \
        -serial "file:$log" -no-reboot >/dev/null 2>&1 || status=$?
elif [ "${4:-cdrom}" = "cdrom" ]; then
    timeout 8s "$qemu" \
        -cdrom "$image" -m "$memory" -display none \
        -serial "file:$log" -no-reboot >/dev/null 2>&1 || status=$?
else
    echo "usage: test-qemu.sh IMAGE LOG EXPECTED [cdrom|disk]" >&2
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
