#!/bin/sh
set -eu

kernel=$1
config=$2
output=$3
root="${output%.iso}-root"

rm -rf "$root"
mkdir -p "$root/boot/grub" "$(dirname "$output")"
cp "$kernel" "$root/$(basename "$kernel")"
cp "$config" "$root/boot/grub/grub.cfg"
grub_dir=${4:-}
if [ -n "$grub_dir" ]; then
    grub-mkrescue -d "$grub_dir" -o "$output" "$root"
else
    grub-mkrescue -o "$output" "$root"
fi
