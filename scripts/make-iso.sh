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
grub-mkrescue -o "$output" "$root"
