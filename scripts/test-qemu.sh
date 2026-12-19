#!/bin/sh
set -eu

image=$1
log=$2
expected=$3
qemu=${QEMU:-qemu-system-x86_64}
status=0
rm -f "$log"
timeout 8s "$qemu" \
    -cdrom "$image" -m 128M -display none \
    -serial "file:$log" -no-reboot >/dev/null 2>&1 || status=$?
if [ "$status" -ne 0 ] && [ "$status" -ne 124 ]; then
    cat "$log" >&2
    exit "$status"
fi
grep -F 'int3 returned' "$log"
grep -F 'Scheduler: preemptive switch OK' "$log"
grep -F 'RAMFS: self-test OK' "$log"
grep -F 'lumos> ' "$log"
grep -F "$expected" "$log"
