#!/bin/sh
# PIZERO-113: cut the power after every write to a pretend card (macOS only,
# for fsck). Takes about a minute. Needs the library: pio run first.
cd "$(dirname "$0")/../.." || exit 1
L=.pio/libdeps/pizero_stream_60/no-OS-FatFS-SD-SDIO-SPI-RPi-Pico/src; F=$L/ff15/source
D=$(mktemp -d) || exit 1
trap 'rm -rf "$D"' EXIT
cc -O2 -w -I$L/include -I$F tools/powercut/powercut.c $F/ff.c $F/ffunicode.c $F/ffsystem.c -o "$D/powercut" || exit 1
"$D/powercut" "$D/fat.img" fat32 > "$D/fat.txt" 2>&1 &
"$D/powercut" "$D/ex.img" exfat > "$D/ex.txt" 2>&1 &
wait
grep -hv "hdiutil: WARNING" "$D/fat.txt" "$D/ex.txt"
