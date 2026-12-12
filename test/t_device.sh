# Copyright (C) 2026 Ivan Gaydardzhiev
# SPDX-License-Identifier: GPL-3.0-only

set -eu
. "$here/lib.sh"
emu() { rm -f "$1"; l=$1; shift; "$R" emu -l "$l" "$@" 2>> emu.err & ep=$!; waitfor "$l"; }
off() { kill $ep 2>/dev/null || :; wait $ep 2>/dev/null || :; }

emu t1 -b 6000 -H 2
"$R" src gc03 -T 20 t1 0.1 > a
"$R" src gc03 -d t1 > d
off
"$R" derive < a > a2; same 'derive reproduces the acquisition' a a2
"$R" derive < d > d2; same 'derive reproduces the data log' d d2
eq 'mode is sim for a simulator' "$(awk -F'\t' '$3 == "session" { print $5 }' a)" sim
eq 'all data log sessions' "$(awk -F'\t' '$3 == "dlogend" { print $4, $6 }' d)" 'ok 3'
cat a d > run; "$R" char run > c || :
ok 'char: jitter and loss pass' sh -c 'grep -q "^PASS.jitter\|^PASS.*jitter" c && grep -q "^PASS.*loss" c'
ok 'char: host record agrees with device log' grep -q '^PASS.*datalog' c
awk -F'\t' -v OFS='\t' '$3 == "dlog" { $6 += 400 } { print }' run > shifted; "$R" char shifted > c2 || :
ok 'char: a wrong device log fails' grep -q '^FAIL.*datalog' c2
n0=$(awk -F'\t' '$3 == "count" { print $5; exit }' a); n1=$(awk -F'\t' '$3 == "count" { n = $5 } END { print n }' a)
eq 'increments add up to the counter' "$(awk -F'\t' '$3 == "dpc" { s += $4 } END { print s }' a)" $((n1 - n0))

emu t2 -b 3000 -c 4294967000 -f frag@20 -f stale@30 -f drop@40 -f late@50:400 -f corrupt@60 -f gone@80:700 -f reset@120 -f double@130 -f nul@140 -f delay@150:150 -u tubeTime -u deviceTimeZone
rc 'acquisition survives every fault' 0 sh -c '"$R" src gc03 -w 200 -T 10 t2 0.1 > f'
off
"$R" derive < f > f2; same 'derive reproduces the faulty run' f f2
for s in timeout corrupt stale closed open error; do ok "raw record with status $s" grep -q "	raw	.*	$s\$" f; done
ok 'wraparound seen' grep -q '	dpc	.*	wrap	' f
eq 'one reset' "$(grep -c '	reset	' f)" 1
ok 'disconnect gap' grep -q '	gap	.*	disconnect' f
ok 'unsupported property is not fatal' grep -q '	cfg	tubeTime	-	unsupported' f
eq 'no increment is absurd' "$(awk -F'\t' '$3 == "dpc" && $4 > 1000' f | wc -l | tr -d ' ')" 0
eq 'the stream is sorted' "$(cut -f1 f | sort -n -c 2>&1)" ''
eq 'no settings were changed' "$(grep -c changes emu.err || :)" 0

emu t3 -f 'trunc%1' -H 4
rc 'interrupted download' 1 sh -c '"$R" src gc03 -d t3 > x'
off
ok 'is recorded as interrupted' grep -q '	dlogend	interrupted	' x
emu t4 -u tubePulseCount
rc 'a missing pulse counter is fatal' 1 "$R" src gc03 -w 200 -T 5 t4 0.05
off
emu t5 -f 'drop%7' -b 600
"$R" src gc03 -w 50 -T 8 t5 0.1 > lossy
off
"$R" char lossy > c3 || :
ok 'char: lost polls fail' grep -q '^FAIL.*loss' c3
rc 'a missing port' 1 "$R" src gc03 nosuch
rc 'a file is not a port' 1 "$R" src gc03 a

emu t6 -P -b 12000
"$R" src gc03 -p -T 12 t6 > p
off
"$R" derive < p > p2; same 'derive reproduces pulse mode' p p2
n0=$(awk -F'\t' '$3 == "count" { print $5; exit }' p); n1=$(awk -F'\t' '$3 == "count" { n = $5 } END { print n }' p)
near 'one timestamp per counted pulse' "$(grep -c '	pulse	' p)" $((n1 - n0)) 80
eq 'none dropped' "$(grep -c '	pdrop	' p || :)" 0
"$R" char p > c4 || :
ok 'char: emulated pulses are exponential' grep -q '^PASS.*interarrival' c4
ok 'char: dead time bound is respected' grep -q '^PASS.*deadtime' c4
emu t7 -P -b 600000
"$R" src gc03 -p -T 4 t7 0.5 > q
off
s=$(awk -F'\t' '$3 == "pdrop" { n += $4 } $3 == "pulse" { n++ } END { print n }' q)
ok 'ring overflow is reported' grep -q '	pdrop	' q
between 'stored plus lost pulses account for the counter' "$(awk -F'\t' -v s="$s" '$3 == "count" { if (!a) a = $5; b = $5 } END { print s / (b - a) }' q)" 0.9 1.1
emu t8 -b 600
rc 'original firmware has no pulse mode' 1 "$R" src gc03 -p -T 3 t8
off
done_
