# Copyright (C) 2026 Ivan Gaydardzhiev
# SPDX-License-Identifier: GPL-3.0-only

set -eu
. "$here/lib.sh"
F=$here/../firmware
[ -n "${RADPRO:-}" ] || { skipped 'firmware patch: set RADPRO to a Rad Pro git tree'; done_; exit 0; }
git clone -q "$RADPRO" rp; git -C rp checkout -q 6aada779c235f75c181651506a5ec5ef2dedb467
ok 'the patch applies to the pinned commit' git -C rp apply "$F/pulselog.patch"
q=rp/platform.io/src
${HOSTCC:-gcc} -Wall -g -fsanitize=address,undefined -DPULSE_LOG -DSIMULATOR -DTUBE_HV_PWM -DFLASH_BASE_=0 -DFLASH_SIZE_=0x10000 -DFLASH_PAGE_SIZE=0x400 -DFLASH_WORD_SIZE=2 \
	-DFIRMWARE_BASE=0 -DFIRMWARE_SIZE=0 -DDISPLAY_128X64 -DDISPLAY_MONOCHROME -DKEYBOARD_5_KEYS '-DLANGUAGE="en"' '-DSTRINGS="strings/en.h"' \
	-I$q -Irp/platform.io/lib/mcu-renderer -Irp/platform.io/lib/mcu-max "$F/host.c" $q/peripherals/comm.c $q/measurements/pulselog.c $q/system/cstring.c $q/system/cmath.c -lm -o host
run() { rm -f tt; ./host tt "$1" truth $2 2> host.err & hp=$!; waitfor tt; "$R" src gc03 -p -T "$3" tt > o 2>err; kill $hp; wait $hp || bad "harness: $(head -3 host.err)"; awk -F'\t' '$3 == "pulse" { print $5 }' o > got; }
run 50 '' 6
n=$(wc -l < got); between 'firmware code answers the production driver' "$n" 150 450
head -n "$n" truth > want; same 'every tick arrives once, in order, across the 2^32 wrap' want got
awk '$1 < l { w++ } { l = $1 } END { exit w != 1 }' got && good 'the run contains the wrap' || bad 'no wrap'
eq 'nothing lost' "$(grep -c '	pdrop	' o || :)" 0
run 1000 '' 5
n=$(wc -l < got); head -n "$n" truth > want; same "1000 per second: exact ($n pulses)" want got
run 1000 2500 8
n=$(wc -l < got); d=$(awk -F'\t' '$3 == "pdrop" { s += $4 } END { print s + 0 }' o)
between 'a host silent for 2.5 s overflows the ring: losses reported' "$d" 1500 2600
awk 'NR == FNR { t[$1] = 1; next } !($1 in t) { x++ } END { exit x > 0 }' truth got && good 'no tick is invented' || bad 'invented ticks'
l=$(tail -1 got); eq 'ticks received and losses reported add up to the pulses that happened' $((n + d)) "$(awk -v l="$l" '{ n++ } $1 == l { print n; exit }' truth)"
[ -n "${CMSISDEV:-}" ] && command -v arm-none-eabi-gcc > /dev/null && {
	git clone -q "$RADPRO" orig; git -C orig checkout -q 6aada779c235f75c181651506a5ec5ef2dedb467
	ok 'ARM: unmodified firmware links' "$F/build.sh" orig "$CMSISDEV" "$CMSISCORE" a
	ok 'ARM: patched, without PULSE_LOG' "$F/build.sh" rp "$CMSISDEV" "$CMSISCORE" b
	same 'ARM: which changes no byte' a.bin b.bin
	ok 'ARM: with PULSE_LOG, inside the flash limit' "$F/build.sh" rp "$CMSISDEV" "$CMSISCORE" c -DPULSE_LOG
} || skipped 'ARM build: needs arm-none-eabi-gcc, CMSISDEV and CMSISCORE'
done_
