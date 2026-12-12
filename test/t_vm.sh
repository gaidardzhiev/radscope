# Copyright (C) 2026 Ivan Gaydardzhiev
# SPDX-License-Identifier: GPL-3.0-only

set -eu
. "$here/lib.sh"
P=$here/../prog
one=$(printf '1700000000.000\tx\tnote\t42\thello')
e() { printf '%s\n' "$one" | "$R" run -e "begin { print($1); }"; }
f() { printf '%s\n' "$one" | "$R" run -e "{ print($1); }"; }
eq 'precedence' "$(e '1 + 2 * 3 ^ 2 - -4 / 2')" 21
eq 'logic' "$(e '(1 < 2 && 2 < 1) || !(3 >= 4) ? 7 : 8')" 7
eq 'nan is false and contagious' "$(e 'nan() == nan(), nan() < 1, isnan(nan() + 1), nan()')" '0	0	1	-'
eq 'fields by number and name' "$(f '$4, @5, $text, key, src, nf, $9')" '42	hello	42	note	x	5	-'
eq 'substring' "$(f '@5 ~ "ell", @5 ~ "x"')" '1	0'
eq 'formatting' "$(e 'fmt("%5.2f|%-4d|%s|%03d|%%|%c", 3.14159, 7, "a", 5, 65)')" ' 3.14|7   |a|005|%|A'
eq 'recursion' "$(printf '' | "$R" run -e 'fn f(n) { if (n < 2) return n; return f(n - 1) + f(n - 2); } begin { print(f(17)); }')" 1597
eq 'sieve with arrays, for, while, break, continue' "$(printf '' | "$R" run -e 'arr s[200]; begin { var i = 0; var j = 0; var c = 0; for (i = 2; i < 200; i += 1) { if (s[i]) continue; c += 1; j = i * i; while (1) { if (j >= 200) break; s[j] = 1; j += i; } } print(c); }')" 46
eq 'block scope' "$(printf '' | "$R" run -e 'var x = 1; begin { var x = 2; { var x = 3; } print(x); x = 5; } end { print(x); }' | tr '\n' ' ')" '2 1 '
eq 'a rule 110 automaton' "$(printf '' | "$R" run -e 'budget 1000000; arr a[64]; arr b[64]; begin { var t = 0; var i = 0; var p = 0; var s = 0; a[62] = 1; for (t = 0; t < 30; t += 1) { for (i = 1; i < 63; i += 1) { p = a[i-1] * 4 + a[i] * 2 + a[i+1]; b[i] = p == 1 || p == 2 || p == 3 || p == 5 || p == 6; } for (i = 1; i < 63; i += 1) a[i] = b[i]; } for (i = 0; i < 64; i += 1) s += a[i]; print(s); }')" "$(awk 'BEGIN { a[62] = 1; for (t = 0; t < 30; t++) { for (i = 1; i < 63; i++) { p = a[i-1] * 4 + a[i] * 2 + a[i+1]; b[i] = (p == 1 || p == 2 || p == 3 || p == 5 || p == 6) } for (i = 1; i < 63; i++) a[i] = b[i] } for (i = 0; i < 64; i++) s += a[i]; print s }')"

printf '1700000000.000\tx\tnote\t1\n1700000001.000\tx\tnote\t2\n' > two
c=0; "$R" run -e 'note ~ 1 { }' < two > /dev/null 2>&1 || c=$?; eq 'compile errors exit 1' $c 1
"$R" run -e '$4 == 1 { while (1) { } } { print($4); }' < two > o 2>/dev/null || c=$?
eq 'an infinite loop exhausts its budget' "$(awk -F'\t' '$3 == "diag" { print $5 }' o)" 'budget of 100000 instructions exceeded'
eq 'execution continues after it' "$(grep -c '^[12]$' o)" 2
eq 'and the exit status tells' $c 1
"$R" run -b 50 -e 'budget 1000000; { var i = 0; while (i < 100) i += 1; print(i); }' < two 2>/dev/null > o || :
eq 'the command line overrides the budget' "$(grep -c 'budget of 50 ' o)" 2
for p in 'fn f(n) { return f(n); } { f(1); }' 'arr a[3]; { a[3] = 1; }' 'arr a[3]; { print(a[-1]); }' '{ print(key + 1); }' '{ print(plo("a", 1)); }' '{ var i = 0; while (1) emit("k", 1); }' '{ ssum(16, 1, 1); }' '{ print(fmt("%d")); }' '{ print(fmt("%n", 1)); }' '{ emit("a b", 1); }'; do
	"$R" run -e "$p" < two > o 2>/dev/null || :
	[ "$(awk -F'\t' '$3 == "diag"' o | wc -l)" -ge 2 ] && good "run-time error contained: $p" || bad "run-time error: $p"
done
for p in '{' '{ x = 1; }' '{ f(1); }' 'fn f(a) { } { f(1, 2); }' '{ break; }' 'var key;' '{ "abc }' '{ 1 +; }' 'arr a[0];' '{ 1e999; }' 'every 0 { }' '@' 'var a; var a;'; do
	rc "rejected: $p" 1 sh -c '"$R" run -e "$1" < /dev/null' x "$p"
done
i=0; s=; while [ $i -lt 400 ]; do s="$s("; i=$((i + 1)); done
rc 'deep nesting is refused' 1 sh -c '"$R" run -e "{ $1 1; }" < /dev/null' x "$s"

n=0
chk() {
	a=$("$R" calc "$@"); g=$1; shift; b=$(e "fmt(\"%.12g\", $g($(printf '%s' "$*" | tr ' ' ',')))")
	[ "$a" = "$b" ] || { [ "$a" = nan ] && [ "$b" = - ]; } || { bad "built-in $g $*: $b, native $a"; n=1; }
}
chk ppmf 4 3.5; chk pcdf 4 3.5; chk pquant 0.9 3.5; chk plo 10 0.95; chk phi 10 0.95; chk gamp 3 2.5; chk gamq 3 2.5; chk gaminv 0.3 4
chk chi2q 0.9 7; chk normq 0.2; chk betai 2 3 0.3; chk pratio 9 1 20 4; chk crit 100 60 30 0.05; chk dlim 100 60 30 0.05 0.05
chk dtcorr 1000 0.0001 0; chk cusumh 0.5 2 1 0.1; chk sprth 0.5 2 1 0.1 0.05; chk gdist 48 11 48.5 11.7; chk cellrow 48.1 50; chk cellcol 48.1 11.5 50; chk celllat 1000 50; chk celllon 1000 2000 50
[ $n = 0 ] && good '22 built-ins equal their native counterparts' || :
eq 'verdict equals native' "$(e 'verdict(600, 6e8, 1800, 3.6e9, 0.001)')" "$("$R" calc verdict 600 600000000 1800 3600000000 0.001)"

"$R" src fake -T 900 -S 3 -b 120 > s
"$R" run -e 'key == "dpc" { var a = ssum(0, $n, 60); var b = tsum(1, $n, 60); print($n, a, scnt(0), b, tcnt(1), tprev(1)); }' < s > o
awk -F'\t' '$3 == "dpc" { t = $1 + 0; k = int(t / 60); m++; T[m] = t; N[m] = $4; s = c = 0; for (i = m; i > 0 && T[i] > t - 60; i--) { s += N[i]; c++ }
	if (k != pk) { pv = pk == k - 1 ? b : "-"; b = 0; d = 0; pk = k } b += $4; d++; print $4 "\t" s "\t" c "\t" b "\t" d "\t" pv }' s | sed '1,$ { s/	$/	-/; }' > w
same 'sliding and tumbling windows equal an awk computation' w o

for seed in 1 2 3; do
	"$R" src fake -T 30000 -S $seed -k 150 -s 20000:3:2000 > s
	"$R" stat < s | sed 's/	[^	]*$//' > n; "$R" run -n stat "$P/stat.rad" < s | sed 's/	[^	]*$//' > p
	same "prog/stat equals native stat, seed $seed" n p
	"$R" detect < s | sed 's/	[^	]*$//' > n; "$R" run -n detect "$P/detect.rad" < s | sed 's/	[^	]*$//' > p
	same "prog/detect equals native detect, seed $seed" n p
	[ -s p ] && grep -q alarm p && good "with alarms, seed $seed" || bad "no alarms, seed $seed"
done
"$R" run "$P/stat.rad" < s > a; "$R" run "$P/stat.rad" < s > b; same 'deterministic' a b
"$R" src fake -P -S 4 -T 3000 -b 60 > pu
"$R" run "$P/bin.rad" < pu | awk -F'\t' '$3 == "dpc" { print $4, $5 }' > b
awk -F'\t' '$3 == "pulse" { if (m++) c[k = int(($5 - t0) / 1000000)]++; else t0 = $5 }
END { for (i = p = 0; i <= k; i++) if (i && c[i]) { printf "%d %d\n", c[p], (i - p) * 1000000; p = i } }' pu > a
same 'bin.rad: counts from pulse timestamps, computed another way' a b
between 'with empty bins among them' "$(awk '$2 > 1000000' b | grep -c .)" 100 2000
for p in stat detect rate grid health bin; do
	rc "prog/$p runs" 0 sh -c '"$R" run "$1" < s' x "$P/$p.rad"
	"$R" c -o $p.rvm "$P/$p.rad"; "$R" run $p.rvm < s > b; "$R" run "$P/$p.rad" < s > a
	same "bytecode of $p gives the same output" a b
	"$R" c -d $p.rvm | sed 's/; [a-z_0-9]*$//; s/^fn [0-9]* [a-z_0-9]*/fn/; s/^array.*//' > da; "$R" c -d "$P/$p.rad" | sed 's/; [a-z_0-9]*$//; s/^fn [0-9]* [a-z_0-9]*/fn/; s/^array.*//' > db
	same "disassembly of $p" da db
done
sz=$(wc -c < stat.rvm); k=0; bad_=0
while [ $k -lt 300 ]; do
	o=$(( (k * 7919 + 13) % sz )); v=$(printf '\\%03o' $(( (k * 31 + 7) % 256 )))
	{ head -c $o stat.rvm; printf "$v"; tail -c +$((o + 2)) stat.rvm; } > m.rvm
	c=0; head -200 s | timeout 20 "$R" run m.rvm > /dev/null 2>&1 || c=$?
	[ $c -le 2 ] || { bad_=$((bad_ + 1)); }
	k=$((k + 1))
done
eq '300 corrupted bytecode files: no crash, no hang' $bad_ 0
bad_=0; for k in 4 10 40 100 500 1000; do head -c $k stat.rvm > m.rvm; c=0; "$R" run m.rvm < two > /dev/null 2>&1 || c=$?; [ $c = 1 ] || bad_=1; done
eq 'truncated bytecode is rejected' $bad_ 0
printf '1700000000.000\tc\tlabel\tps\tuser,cpu\n1700000000.000\tc\tps\troot\t3.5\n' | "$R" run -e 'key == "ps" { print(@user, $cpu); }' > o
eq 'labels name fields at run time' "$(cat o)" 'root	3.5'
"$R" replay -s 0 s | "$R" run "$P/rate.rad" > a; "$R" run "$P/rate.rad" < s > b; same 'independent of delivery' a b
done_
