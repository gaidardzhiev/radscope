# Copyright (C) 2026 Ivan Gaydardzhiev
# SPDX-License-Identifier: GPL-3.0-only

set -eu
. "$here/lib.sh"
c() { "$R" calc "$@"; }
psum() { printf 'scale=90\nl=%s\nt=e(-l)\ns=t\nfor(k=1;k<=%s;k++){t=t*l/k\ns+=t}\ns\n' "$2" "$1" | bc -l | tr -d "\\\\\n" | cut -c1-18; }

near 'zero counts, one-sided 95 % limit' "$(c gaminv 0.95 1)" 2.995732273554 1e-10
near 'the same as chi-square(0.95; 2)/2' "$(c chi2q 0.95 2)" 5.991464547108 1e-10
near 'ten counts, lower 95 %' "$(c plo 10 0.95)" 4.80 0.005
near 'ten counts, upper 95 %' "$(c phi 10 0.95)" 18.39 0.005
near 'chi-square relation, lower' "$(c plo 10 0.95)" "$(c chi2q 0.025 20 | awk '{ printf "%.12f", $1 / 2 }')" 1e-9
near 'chi-square relation, upper' "$(c phi 10 0.95)" "$(c chi2q 0.975 22 | awk '{ printf "%.12f", $1 / 2 }')" 1e-9
near 'bc: P(X<=10 | upper) is 0.025' "$(psum 10 "$(c phi 10 0.95)")" 0.025 1e-9
near 'bc: P(X<=9 | lower) is 0.975' "$(psum 9 "$(c plo 10 0.95)")" 0.975 1e-9
near 'bc: P(X<=0 | 2.9957) is 0.05' "$(psum 0 "$(c gaminv 0.95 1)")" 0.05 1e-10
for k in 0 1 3 7 25 120; do
	near "bc: upper limit for $k counts" "$(psum "$k" "$(c phi "$k" 0.95)")" 0.025 1e-8
done
for a in '0 0.5' '4 2.5' '30 25' '99 120'; do
	set -- $a
	near "bc: Poisson cdf $a" "$(c pcdf "$1" "$2")" "0$(psum "$1" "$2" | sed 's/^0//')" 1e-10
done
eq 'zero counts have a lower limit of zero' "$(c plo 0 0.95)" 0
near 'normal quantile 0.975' "$(c normq 0.975)" 1.959963984540 1e-10
near 'normal quantile 0.95' "$(c normq 0.95)" 1.644853626951 1e-10
near 'bc: median of chi-square(2) is 2 ln 2' "$(c chi2q 0.5 2)" "$(printf 'scale=20\n2*l(2)\n' | bc -l | cut -c1-16)" 1e-10
near 'beta(2,3) at 0.4, polynomial' "$(c betai 2 3 0.4)" 0.5248 1e-12
near 'exact ratio test against a binomial sum in bc' "$(c pratio 8 1 5 1)" "$(printf 'scale=20\nc=1\ns=0\nfor(k=0;k<=13;k++){if(k>=8)s+=c\nc=c*(13-k)/(k+1)}\ns/2^13\n' | bc -l | cut -c1-14)" 1e-10
eq 'ratio test, nothing observed' "$(c pratio 0 1 5 1)" 1

near 'Currie paired blanks, critical level 2.33 sqrt(B), B=100' "$(c crit 100 1 1 0.05)" 23.3 0.05
near 'Currie paired blanks, detection limit 2.71+4.65 sqrt(B)' "$(c dlim 100 1 1 0.05 0.05)" 49.21 0.03
near 'Currie well-known blank, critical level 1.64 sqrt(B)' "$(c crit 100000000 1000000 1 0.05)" 16.4 0.06
near 'Currie well-known blank, detection limit 2.71+3.29 sqrt(B)' "$(c dlim 100000000 1000000 1 0.05 0.05)" 35.61 0.03
net() { awk -v x="$1" 'BEGIN { print x * 3000 }'; }
near 'MARLAP example 20.1, critical net count' "$(net "$(c crit 108 6000 3000 0.05)")" 14.8 0.05
near 'MARLAP example 20.5, detectable net count' "$(net "$(c dlim 108 6000 3000 0.05 0.05)")" 32.3 0.05
near 'with beta 0.10' "$(net "$(c dlim 108 6000 3000 0.05 0.1)")" 28.2 0.05
for a in '11 60000 4 60000' '70 3000 108 6000'; do
	set -- $a
	between "MARLAP examples 20.10 and 20.11, exact test: $1 counts are not significant" "$(c pratio "$1" "$2" "$3" "$4")" 0.0500001 0.2
	between 'one more is' "$(c pratio $(($1 + 1)) "$2" "$3" "$4")" 0.001 0.05
done
y=$(c dlim 37 600 60 0.01 0.05)
near 'detection limit solves its defining equation' "$(awk -v y="$y" -v s="$(c crit 37 600 60 0.01)" -v k="$(c normq 0.95)" 'BEGIN { r = 37 / 600; printf "%.10f", s + k * sqrt((y + r) / 60 + r / 600) }')" "$y" 1e-9

for m in 0.3 1 3.3 10 47.7; do
	between "coverage of 95 % intervals at mean $m" "$(c cover "$m" 0.95)" 0.95 1
done
near 'non-paralyzable correction' "$(c dtcorr 1000 0.0001 0)" 1111.1111111 1e-6
near 'paralyzable correction inverts m = n exp(-n tau)' "$(c dtcorr "$(printf 'scale=20\n1000*e(-0.1)\n' | bc -l)" 0.0001 1)" 1000 1e-6
eq 'a saturated rate has no correction' "$(c dtcorr 20000 0.0001 0)" nan

eq 'verdict without background' "$(c verdict 100 60000000 0 0 0.001)" insufficient
eq 'verdict, few counts' "$(c verdict 3 5000000 1800 3600000000 0.001)" insufficient
eq 'verdict, background' "$(c verdict 305 600000000 1800 3600000000 0.001)" background
eq 'verdict, elevated' "$(c verdict 600 600000000 1800 3600000000 0.001)" elevated
eq 'verdict, zero counts in a long time is not elevated' "$(c verdict 0 600000000 1800 3600000000 0.001)" background

"$R" src fake -T 7200 -q -S 5 | "$R" stat -w 600 -L 1200 > s
eq 'stat pools every pulse' "$(awk -F'\t' '$3 == "stat" { s += $4 } END { print s }' s)" "$("$R" src fake -T 7200 -q -S 5 | awk -F'\t' '$3 == "dpc" { s += $4 } END { print s }')"
eq 'stat pools every second' "$(awk -F'\t' '$3 == "stat" { s += $5 } END { print s / 1e6 }' s)" 7200
eq 'no sensitivity, no dose' "$(awk -F'\t' '$3 == "dose" { print $4, $8 }' s | sort -u)" '- unavailable'
eq 'dose is labelled an estimate' "$("$R" src fake -T 120 -k 150 | "$R" stat | awk -F'\t' '$3 == "dose" { print $8 }' | sort -u)" estimate
"$R" src fake -T 60 -q -b 0 | "$R" stat > z
eq 'zero pulses give an interval' "$(awk -F'\t' '$3 == "stat" && $4 == 0 && $8 > 0 { print "yes"; exit }' z)" yes
"$R" src fake -T 120 -b 60000 -d 200 -q | "$R" stat -d 200 > d
near 'dead-time correction recovers the true rate' "$(awk -F'\t' '$3 == "sdt" { n += $6 * $5; t += $5 } END { print n / t }' d)" 60000 700
between 'and the uncorrected rate stays uncorrected' "$(awk -F'\t' '$3 == "stat" { n += $4; t += $5 } END { print n * 6e7 / t }' d)" 49000 51000

"$R" src fake -T 90000 -q -S 7 -s 30000:1.5:50000 | "$R" stat -w 3600 -L 7200 > b
between 'a 14-hour anomaly does not become the baseline' "$(awk -F'\t' '$3 == "base" && $6 != "-" { m = $6 > m ? $6 : m } END { print m }' b)" 28 32
ok 'and the baseline says that it is held or drifting' grep -Eq '	(held|drift)	' b
"$R" src fake -T 200000 -q -S 8 -s 20000:1.15 | "$R" stat -w 3600 -L 7200 -W 20000 > b
between 'a small lasting step is not absorbed either' "$(awk -F'\t' '$3 == "base" && $6 != "-" { l = $6 } END { print l }' b)" 28.5 31.5
eq 'it is reported as drift' "$(awk -F'\t' '$3 == "base" { l = $9 } END { print l }' b)" drift
for a in '0.5 2 4' '0.5 1.5 10' '5 1.3 10'; do
	set -- $a
	"$R" detect -K 2000 -r "$1" -R "$2" -F "$3" -S 301 > o || :
	awk -F'\t' '/^detector/ { d = $2 } /far_computed/ { c = $2 } /far_measured/ { print d, $2 / c }' o > p
	while read -r d x; do near "false alarm rate of $d, rate $1, ratio $2: simulated over computed" "$x" 1 0.08; done < p
done
done_
