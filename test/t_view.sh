# Copyright (C) 2026 Ivan Gaydardzhiev
# SPDX-License-Identifier: GPL-3.0-only

set -eu
. "$here/lib.sh"
G=$here/gold
V="$R view"
gold() {
	n=$1; shift
	"$R" view "$@" --dump > "$n.out" 2>"$n.err" || { bad "$n: $(cat "$n.err")"; return 0; }
	case ${GOLD:-} in 1) cp "$n.out" "$G/$n.txt" ;; esac
	same "golden $n" "$G/$n.txt" "$n.out"
}
"$R" src fake -T 14400 -S 5 -b 60 -s 9000:3:1200 -g 5000:600 > c
"$R" src fake -T 600 -S 5 -b 600 -P > p
awk 'BEGIN { for (i = 0; i < 400; i++) { printf "%d.000\tx\tload\t%d\t%.4f\t%s\t%d\n", 1700000000 + i * 10, i % 50, 10 + 5 * sin(i / 8), i % 3 ? "alpha" : "beta", (i * 7919) % 101 } }' > x
cat > d.rad <<'E'
begin { draw("range", 0, 0, 10, 10); draw("line", 0, 0, 10, 10, "#ff0000"); draw("circle", 5, 5, 3, 0.5); draw("disc", 8, 2, 1, 0.9); draw("rect", 1, 6, 3, 9); draw("fill", 6, 8, 9, 9); draw("text", 1, 5, "hello"); draw("show"); draw("clear"); draw("text", 1, 1, "unfinished"); }
E
"$R" run d.rad < /dev/null > dr
gold strip strip c; gold strip_ascii strip -m ascii -s 100x16 c; gold strip_log strip -L y -p 300 -m quad c
gold area area -p 300 -m half c; gold bar bar -p 600 c; gold num num -m half -s 60x14 c; gold hist hist c; gold heat heat c
gold calendar calendar -p 900 -s 80x8 c; gold polar polar -P 3600 c; gold spectrum spectrum c; gold waterfall waterfall c
gold recur recur -p 120 c; gold corr corr c; gold disp disp -L y c; gold table table -s 100x12 c; gold raw raw -s 100x10 c
gold log log -s 100x8 c; gold health health -s 120x8 c; gold health80 health -s 80x8 c; gold rain rain p; gold raster raster -p 5 p
gold interval hist -k pulse -f ticks -d -D exp p; gold rain_refuses rain c; gold raster_refuses raster c
gold lines strip -k load -f 4,5 x; gold groups strip -k load -f 5 -g @6 x; gold gbar bar -k load -f 4 -g @6 x; gold gheat heat -k load -f 5 -g @6 -p 100 x
gold graster raster -k load -g @6 x; gold scatter scatter -k load -f 4,7 x; gold density density -k load -f 4,7 x
gold parallel parallel -k load -f '4,5,6,7' x; gold treemap treemap -k load -f 7 -g 4 x; gold canvas canvas dr; gold empty strip x

"$R" view hist -p 10 --dump c | sed -n 2p > h
w=$(awk -F'\t' '$3 == "dpc" { k = int($1 / 10); n[k] += $4; u[k] += $5 } END { for (k in n) if (u[k] >= 9.5e6 && u[k] <= 10.5e6) { c++; s += n[k]; q += n[k] * n[k] } m = s / c; printf "%d %.4g %.4g", c, m, (q - c * m * m) / (c - 1) }' c)
eq 'hist: number, mean and variance equal an awk computation' "$(sed 's/.*number *//; s/ of 10 s mean / /; s/ var / /; s/ [0-9]* incomplete.*//' h)" "$w"
for s in 40x10 80x24 200x60 317x90; do "$R" view hist -s $s -m ascii --dump c | sed -n 2p | grep -o 'mean [0-9.]*' ; done | sort -u | wc -l > h
eq 'the same statistics at four terminal sizes' "$(tr -d ' ' < h)" 1
w=$(awk -F'\t' '$3 == "dpc" { n[NR] = $4; u[NR] = $5; t[NR] = $1; l = $1 } $1 > l { l = $1 } END { for (i in n) if (t[i] > l - 60) { s += n[i]; d += u[i] } printf "%d in %.1f s", s, d / 1e6 }' c)
"$R" view num --dump c | grep -q "$w" && good "num pools the last minute ($w)" || bad "num pools: expected $w"
eq 'interval mean equals awk' "$("$R" view hist -k pulse -f ticks -d -D exp --dump p | grep -o 'n [0-9]* mean [0-9.e+]*')" "$(awk -F'\t' '$3 == "pulse" { if (n++) s += $7 - l; l = $7 } END { printf "n %d mean %.4g", n - 1, s / (n - 1) }' p)"

awk 'BEGIN { for (i = 0; i < 100; i++) printf "%d.000\tx\tv\t%s\n", 1700000000 + i, (i >= 40 && i < 60) ? "-" : "5" }' > miss
"$R" view strip -k v -f 4 -p 1 -y 0:10 -s 104x12 -m ascii --dump miss > o
eq 'missing values leave the line interrupted' "$(awk 'NR > 2 && NR < 12 && substr($0, 50, 10) ~ /[.:'"'"']/ { n++ } END { print n + 0 }' o)" 0
[ "$(awk 'NR > 2 && NR < 12 && substr($0, 10, 20) ~ /[.:'"'"']/ { n++ } END { print n + 0 }' o)" -ge 1 ] && good 'and present values are drawn' || bad 'no line'
"$R" view num -k v -f 4 -U 1700000050 -w 5 --dump miss | grep -q 'not a zero reading' && good 'num: a missing value is not zero' || bad 'num shows missing data'

awk 'BEGIN { srand(1); for (i = 0; i < 4096; i++) printf "%d.000\tx\tv\t%.5f\n", 1700000000 + i, sin(6.283185307 * i / 16) + rand() - 0.5 }' > sn
"$R" view spectrum -k v -f 4 -p 1 -n 64 -m ascii -s 110x20 --dump sn > o
k=$(awk 'NR > 2 { a = match($0, /[|+]/); i = match(substr($0, a + 1), /[.:'"'"']/); if (i) { print i / (110 - a); exit } }' o)
between 'spectrum: a period of 16 s peaks at 1/16 Hz, an eighth of the axis' "$k" 0.11 0.14
"$R" view corr -k v -f 4 -p 1 --dump sn > o; grep -q '4096 bins' o && good 'corr uses every bin' || bad 'corr bins'

apply() { awk -F'\t' '
	$1 == "F" { if (c != $4 || r != $5 || $6 == "full") { c = $4; r = $5; for (i = 0; i < r; i++) for (j = 0; j < c; j++) g[i, j] = " " } }
	$1 == "C" { t = $0; sub(/^C\t[^\t]*\t[^\t]*\t[^\t]*\t[^\t]*\t/, "", t); for (i = 1; i <= length(t); i++) g[$2, $3 + i - 1] = substr(t, i, 1) }
	$1 == "E" { e++ } END { for (i = 0; i < r; i++) { l = ""; for (j = 0; j < c; j++) l = l g[i, j]; sub(/ +$/, "", l); print l } }' "$1"; }
{ printf '!size\t70\t15\n!draw\t1\n'; head -9000 c; printf '!draw\t2\n'; tail -n +9001 c; printf '!cursor\t1700003000.000\n!draw\t3\n!cursor\t-\n!draw\t4\n!bogus\tx\n!size\n!quit\n'; } > ipc
"$R" view strip -m ascii -C true --ipc ipc > fr
sed 's/│/|/g; s/┤/+/g; s/░/\//g' fr > fr2; apply fr2 > a; "$R" view strip -m ascii -C true -s 70x15 --dump c > b
same 'protocol: differential frames add up to the dump' a b
eq 'four frames, one full' "$(grep -c '^F' fr) $(grep -c 'full$' fr)" '4 1'
[ "$(sed -n '/^F	4/,$p' fr | wc -c)" -lt "$("$R" view strip -m ascii -s 70x15 --cdump c | wc -c)" ] && good 'the difference is smaller than a full frame' || bad 'diff size'
{ printf '!size\t70\t15\n'; cat c; printf '!reset\n'; cat c; printf '!draw\t1\n'; } | "$R" view strip -C true -m ascii --ipc > fr; sed 's/│/|/g; s/┤/+/g; s/░/\//g' fr > fr2; apply fr2 > a
same 'after a reset the same data give the same picture' a b
{ printf '!size\t70\t15\n!sel\t1700009000.000\t1700010200.000\n'; cat c; printf '!draw\t1\n'; } | "$R" view hist -C true -m ascii --ipc > fr
m=$(awk -F'\t' '$3 == "dpc" && $1 > 1700009000 && $1 <= 1700010200 { k = int($1 / 10); n[k] += $4; u[k] += $5 } END { for (k in n) if (u[k] >= 9.5e6 && u[k] <= 10.5e6) { c++; s += n[k] } printf "mean %.4g", s / c }' c)
apply fr | grep -q "$m" && good "a linked selection restricts the distribution ($m)" || bad "selection: expected $m"

for v in strip area bar num hist heat calendar polar spectrum waterfall recur corr disp table raw log health rain raster canvas; do
	for s in 1x1 2x3 7x4 20x5; do
		for m in ascii half quad braille; do "$R" view $v -s $s -m $m --dump c > /dev/null 2>e || { bad "$v at $s $m: $(head -1 e)"; break 2; }; done
	done
done
good '20 views survive frames from 1x1 up in four modes'
head -c 200000 /dev/urandom > junk; { head -50 c; cat junk; tail -50 c; } > dirty
k=0; for v in strip hist table raw log health canvas rain; do "$R" view $v --dump dirty > /dev/null 2>&1 || k=1; done; eq 'garbage between records' $k 0
"$R" view raw --dump dirty | LC_ALL=C tr -d '\n' | LC_ALL=C grep -c '[[:cntrl:]]' > o || :; eq 'no control character reaches the output' "$(cat o)" 0
eq 'ascii mode writes ASCII only' "$("$R" view strip -m ascii --dump c | LC_ALL=C tr -d '\000-\177' | wc -c | tr -d ' ')" 0
for a in 'strip -L x' 'hist -L z' 'strip -x 5:1' 'nope' 'scatter' 'strip -r 6e7 -f n' 'strip -f n, -k dpc' 'polar -m nope'; do rc "refused: $a" 2 sh -c '"$R" view $1 --dump c' x "$a"; done

${CC:-cc} -o pty "$here/pty.c" 2>/dev/null || ${CC:-gcc} -o pty "$here/pty.c"
unset COLORTERM NO_COLOR
export TERM=xterm-256color LC_ALL=C.UTF-8
rest='termios same, alternate screen off, cursor shown, wrap on, unknown sequences 0'
./pty 80x24 want:baseline wait:300 screen -- "$R" strip -m braille c > a; "$R" strip -m braille -C 256 --dump c > b
same 'what a terminal shows equals the dump' a b
./pty 80x24 want:baseline size:100x30 wait:500 screen size:61x17 wait:500 screen -- "$R" strip -m braille c > a
{ "$R" strip -m braille -C 256 -s 100x30 --dump c; "$R" strip -m braille -C 256 -s 61x17 --dump c; } > b
same 'and follows the size of the window' a b
for s in 1 2 3 15 11 6 8; do eq "terminal restored after signal $s" "$(./pty 80x24 want:baseline sig:$s exit:3000 state -- "$R" strip c | tail -1)" "$rest"; done
eq 'and after q' "$(./pty 80x24 want:baseline send:q exit:3000 state -- "$R" strip c | tr '\n' ' ')" "exit 0 $rest "
for t in 'linux C' 'vt100 C' 'xterm C' 'xterm-256color C.UTF-8'; do
	set -- $t
	eq "TERM=$1 LC_ALL=$2: only known sequences" "$(TERM=$1 LC_ALL=$2 ./pty 80x24 want:baseline raw:raw.$1 'send:\^l' wait:300 send:q exit:2000 state -- "$R" strip c | tail -1)" "$rest"
done
eq 'vt100 gets no colour' "$(grep -c '\[[0-9;]*3[0-9][;m]' raw.vt100 || :)" 0
grep -q '38;5' raw.xterm-256color && good '256 colours' || bad '256 colours'
COLORTERM=truecolor ./pty 80x24 want:baseline raw:raw.true 'send:\^l' wait:300 send:q exit:1000 -- "$R" strip c > /dev/null; grep -q '38;2;' raw.true && good 'true colour' || bad 'true colour'
done_
