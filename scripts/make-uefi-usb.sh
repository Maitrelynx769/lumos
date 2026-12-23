#!/bin/sh
set -eu

kernel=$1
config=$2
output=$3
offset=1048576

if [ -e "$output" ] && [ ! -f "$output" ]; then
    echo "UEFI USB target is not a regular file: $output" >&2
    exit 1
fi
rm -f "$output"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT HUP INT TERM

truncate -s 64M "$output"
python3 - "$output" "$offset" <<'PY'
import os
import struct
import sys

path = sys.argv[1]
offset = int(sys.argv[2])
sector_count = os.path.getsize(path) // 512
partition_count = sector_count - offset // 512
entry = struct.pack(
    "<B3sB3sII",
    0,
    b"\x00\x02\x00",
    0x0C,
    b"\xfe\xff\xff",
    offset // 512,
    partition_count,
)
with open(path, "r+b") as stream:
    stream.seek(446)
    stream.write(entry)
    stream.seek(510)
    stream.write(b"\x55\xaa")
PY

mformat -i "$output@@$offset" -F -v LUMOS ::
mmd -i "$output@@$offset" ::/EFI ::/EFI/BOOT
grub-mkstandalone -O x86_64-efi -o "$work/BOOTX64.EFI" \
    "/boot/grub/grub.cfg=$config" "/lumos.elf=$kernel"
mcopy -i "$output@@$offset" "$work/BOOTX64.EFI" ::/EFI/BOOT/BOOTX64.EFI
printf 'Lumos UEFI USB image created on %s\n' "$output"
