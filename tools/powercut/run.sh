#!/bin/sh
# PIZERO-113: cut the power after every write to a pretend card (macOS only,
# for fsck). Takes about a minute. Needs the library: pio run first.
cd "$(dirname "$0")/../.." || exit 1
L=.pio/libdeps/pizero_stream_60/no-OS-FatFS-SD-SDIO-SPI-RPi-Pico/src; F=$L/ff15/source
D=$(mktemp -d) || exit 1
trap 'rm -rf "$D"' EXIT
cc -O2 -w -I$L/include -I$F -Isrc tools/powercut/powercut.c $F/ff.c $F/ffunicode.c $F/ffsystem.c -o "$D/powercut" || exit 1
"$D/powercut" "$D/fat.img" fat32 > "$D/fat.txt" 2>&1 &
"$D/powercut" "$D/ex.img" exfat > "$D/ex.txt" 2>&1 &
for p in 1 2 3 4 5 6 7; do                      # names across a sector's edge
    PAD=$p "$D/powercut" "$D/f$p.img" fat32 > "$D/pad-fat$p.txt" 2>&1 &
    PAD=$p "$D/powercut" "$D/e$p.img" exfat > "$D/pad-ex$p.txt" 2>&1 &
done
wait
grep -hv "hdiutil: WARNING" "$D/fat.txt" "$D/ex.txt"
echo; echo "The same with the names moved along, lines with a fault (exFAT: known, PIZERO-419):"
(cd "$D" && grep -E "cuts:" pad-*) | grep -vE "MISSING 0 .*DAMAGED 0, others hurt 0, LOST BY DELETING ITS OTHER NAME 0,.*fails 0, hurt later 0; NOT MENDED 0, after a second cut 0 of"
echo "$(cat "$D"/pad-* | grep -c cuts:) runs"
