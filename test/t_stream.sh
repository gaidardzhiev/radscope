# Copyright (C) 2026 Ivan Gaydardzhiev
# SPDX-License-Identifier: GPL-3.0-only

set -eu
. "$here/lib.sh"
"$R" keys > keys
awk -F"|" '/^## Keys/ { on = 1 } /^### / { on = 0 } on && /^\| [a-z]+ \| [a-z0-9_ ]+ \|$/ && $2 !~ /key/ { gsub(/^ | $/, "", $2); gsub(/^ | $/, "", $3); print $2 "\t" $3 }' "$here/../doc/records.md" > dkeys
same 'compiled key table equals doc/records.md' keys dkeys
"$R" src fake -T 300 > a; "$R" src fake -T 300 > b
same 'simulator is deterministic' a b
"$R" src fake -T 300 -S 2 > b
rc 'and depends on the seed' 1 cmp -s a b

"$R" src fake -T 600 -c 4294967290 > w
eq 'wraparound starts at 4294967290' "$(awk -F'\t' '$3 == "count" { print $5; exit }' w)" 4294967290
eq 'wraparound is one dpc with st wrap' "$(awk -F'\t' '$3 == "dpc" && $6 == "wrap"' w | wc -l | tr -d ' ')" 1
eq 'increments across the wrap equal those without' "$(awk -F'\t' '$3 == "dpc" { print $4 }' w | cksum)" "$("$R" src fake -T 600 | awk -F'\t' '$3 == "dpc" { print $4 }' | cksum)"
"$R" src fake -T 600 -g 100:50 -g 300:50:r > g
eq 'a link failure keeps the increment' "$(awk -F'\t' '$3 == "dpc" && $5 > 2000000 { print $5 }' g)" 51000000
eq 'gaps name interval and reason' "$(awk -F'\t' '$3 == "gap" { print $4, $5, $6 }' g | head -1)" '1700000100.000 1700000151.000 disconnect'
eq 'a restarted counter gives no increment' "$(awk -F'\t' '$3 == "reset"' g | wc -l | tr -d ' ')" 1
eq 'no increment is invented over the reset' "$(awk -F'\t' '$3 == "dpc" { s += $5 } END { print s / 1e6 }' g)" 549

"$R" log arch < a > pass
same 'log passes the stream on' a pass
cat arch/*.tsv > back
same 'and archives it unchanged' a back
"$R" src fake -T 200000 -i 10 -t 1700000000 > long
"$R" log -q multi < long
eq 'daily rotation by record time' "$(ls multi | tr '\n' ' ')" '2023-11-14.tsv 2023-11-15.tsv 2023-11-16.tsv 2023-11-17.tsv '
"$R" replay -s 0 multi > back
same 'a directory replays as one stream' long back
cksum multi/* > ck0
printf '1700000000.000\tx\tnote\tcut sho' > cut.tsv
mkdir rec; cp cut.tsv rec/2023-11-14.tsv
printf '1700000001.000\tx\tnote\tnext\n' | "$R" log -q rec 2>/dev/null
eq 'recovery after an interrupted write' "$(awk -F'\t' '{ print $3, $4 }' rec/2023-11-14.tsv | tr '\n' ';')" 'note cut sho;recover 29;note next;'
"$R" src fake -T 20000 > big
{ "$R" log -f -1 slow < big; } | { sleep 1; cat > slowout; }
same 'a slow reader loses nothing' big slowout
"$R" log slow2 < big 2>/dev/null | head -1 > /dev/null
cat slow2/*.tsv > slow2.all; same 'a reader that goes away does not stop the archive' big slow2.all
case $(unshare -rm sh -c 'printf yes' 2>/dev/null || :) in
yes)
	cat > full.sh <<-'XX'
	mkdir -p m; mount -t tmpfs -o size=3m none m
	dd if=/dev/zero of=m/fill bs=1k count=2000 2>/dev/null
	( sleep 2; rm m/fill ) &
	"$R" log -q m/a < big 2>err
	cat m/a/*.tsv | grep -v '	log	disk	' > full.out
	cat m/a/*.tsv | grep -c '	log	disk	' > full.n
	XX
	unshare -rm sh full.sh
	same 'a full disk delays and loses nothing' big full.out
	eq 'and is recorded' "$(cat full.n)" 1
	;;
*) skipped 'full disk: no user namespaces' ;;
esac

printf '%s\n' '1700000001.000	a	note	1' '1700000004.000	a	note	4' > m1
printf '%s\n' '1700000002.000	b	note	2' '1700000004.000	b	note	4b' > m2
printf '%s\n' '1700000000.500	c	note	0' '1700000003.000	c	note	3' > m3
"$R" merge m1 m2 m3 | cut -f4 | tr '\n' ' ' > o
eq 'merge orders by time, then by position' "$(cat o)" '0 1 2 3 4 4b '
"$R" merge '!sleep 0.3; cat m1' '!cat m2' '!head -1 m3; sleep 0.5; tail -1 m3' | cut -f4 | tr '\n' ' ' > o
eq 'merge waits for slow sources' "$(cat o)" '0 1 2 3 4 4b '
"$R" merge -t 0.2 '!cat m1; sleep 0.8; echo "1700000009.000	a	note	9"' '!head -1 m2; sleep 0.6; tail -1 m2' > o
eq 'a late source gives gap and late records' "$(awk -F'\t' '{ print $3 }' o | tr '\n' ' ')" 'note note gap note gap gap note gap note '
eq 'the stream stays sorted' "$(cut -f1 o)" "$(cut -f1 o | sort -n)"
"$R" merge -t 0.2 '!cat m1; sleep 1' '!head -1 m2; sleep 0.6; echo "1700000002.500	b	note	x"' > o
eq 'a record too old to order is kept inside late' "$(awk -F'\t' '$3 == "late" { print $4 }' o)" '1700000002.500\tb\tnote\tx'

"$R" replay -s 100 a > r1 & p=$!
"$R" replay -s 0 a > r2; wait $p
same 'replay at 100x is bit-identical' a r1
same 'replay at full speed too' a r2
"$R" src fake -r 100 -t 1700000000 -T 300 | "$R" log live | "$R" stat -w 30 -L 100 > l1
"$R" replay -s 100 live | "$R" stat -w 30 -L 100 > l2
same 'live statistics equal those of a 100x replay' l1 l2
printf 'nnn q' | "$R" replay -p -k a > st 2>/dev/null
eq 'single steps while paused' "$(wc -l < st | tr -d ' ')" 4
sed -n 1,3p a | cmp -s - st || :
"$R" tee t1 t2 < a > t3
same 'tee' a t1; same 'tee output' a t3

"$R" src fake -r 200 -t 1700000000 -T 400 | "$R" serve s.sock & sv=$!
waitfor s.sock
"$R" sub s.sock > c1 & c1=$!
"$R" sub s.sock > c2; wait $c1; wait $sv
"$R" src fake -T 400 > full
same 'subscribers see one shared stream' c1 c2
same 'from its beginning' full c1
{ sleep 0.5; "$R" src fake -T 40000; sleep 1.5; } | "$R" serve -b 64 s2.sock & sv=$!
waitfor s2.sock
{ "$R" sub s2.sock; } | { sleep 0.7; cat; } > c1; wait $sv
n=$(awk -F'\t' '$3 == "lost" { n += $4; next } { n++ } END { print n }' c1)
eq 'a slow subscriber is told exactly how much it missed' "$n" "$("$R" src fake -T 40000 | wc -l | tr -d ' ')"
for f in a w g; do "$R" stat < $f > /dev/null; "$R" detect < $f > /dev/null; "$R" char $f > /dev/null || :; done
mkdir grow; "$R" src fake -T 300 > g0
head -n 200 g0 > grow/2023-11-14.tsv
"$R" replay -F grow > gf 2> /dev/null & fp=$!
sleep 1; sed -n "201,399p" g0 >> grow/2023-11-14.tsv; sed -n 400p g0 | head -c 9 >> grow/2023-11-14.tsv
sleep 1; l=$(grep -c . gf); sed -n 400p g0 | tail -c +10 >> grow/2023-11-14.tsv
sed -n "401,\$p" g0 > grow/.t; mv grow/.t grow/2023-11-15.tsv; sleep 2; kill $fp; wait $fp || :
same "replay -F follows a growing archive into the next file" gf g0
eq "and holds back a half written line" "$l" 399
cksum multi/* > ck1
same 'archives are not modified by any stage' ck0 ck1

head -c 20000 /dev/urandom > junk
{ head -5 a; cat junk; printf '\n'; tail -5 a; head -c 9000 /dev/zero | tr '\0' x; printf '\n1700000300.000\tx\tnote\tz\n17000'; } > dirty
for c in stat detect 'log q' 'merge -' derive char; do
	set -- $c
	k=0; "$R" $c < dirty > /dev/null 2>&1 || k=$?
	[ $k -le 3 ] && good "garbage into $c" || bad "garbage into $c: exit $k"
done
eq 'records after garbage survive' "$("$R" merge - < dirty 2>/dev/null | grep -c '	fake	')" 10
done_
