#!/bin/sh
set -eu

image=$1
log=$2
qemu=${QEMU:-qemu-system-x86_64}
rm -f "$log"
status=0
timeout 5s "$qemu" \
    -cdrom "$image" -m 128M -display none \
    -serial "file:$log" -no-reboot >/dev/null 2>&1 || status=$?
if [ "$status" -ne 0 ] && [ "$status" -ne 124 ]; then
    cat "$log" >&2
    exit "$status"
fi
grep -F 'KERNEL EXCEPTION' "$log"
grep -F 'vector=14' "$log"
grep -F 'CR2=0x0000010000000000' "$log"
grep -F 'RIP=0x' "$log"
grep -F 'System halted' "$log"
