#!/bin/sh
# Copyright (C) 2026 Ivan Gaydardzhiev
# SPDX-License-Identifier: GPL-3.0-only

set -eu
here=$(cd "$(dirname "$0")" && pwd)
R=${R:-$here/../radscope}
N=${N:-1000}
top=$(mktemp -d "${TMPDIR:-/tmp}/radscope-val.XXXXXX")
trap 'rm -rf "$top"' EXIT
trap 'exit 1' INT TERM
code=0
seed=${SEED:-1001}
printf 'detector\trate 1/s\tratio\tinterval s\tseed\talarms\tpulses\tconfigured /day\tcomputed\tmeasured\tlow\thigh\tdelay computed s\tmeasured\tresult\n'
while read -r r q i f; do
	"$R" detect -K "$N" -r "$r" -R "$q" -i "$i" -F "$f" -S "$seed" > "$top/o" || code=3
	awk -F'\t' '
		{ v[$1] = $2; a[$1] = $3; b[$1] = $4 }
		$1 == "result" {
			printf "%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n", v["detector"], v["rate_cps"], v["ratio"], v["interval_s"], v["seed"],
				v["false_alarms"], v["simulated_pulses"], v["far_configured_per_day"], v["far_computed_per_day"], v["far_measured_per_day"],
				a["far_measured_per_day"], b["far_measured_per_day"], v["delay_computed_s"], v["delay_measured_s"], $2
		}' "$top/o"
	seed=$((seed + 1))
done <<'E'
0.5 2 1 0.1
0.5 2 0.25 1
0.5 1.5 1 1
0.5 4 1 0.1
0.5 2 10 0.1
0.05 2 1 1
5 1.3 1 1
5 2 1 0.1
50 1.1 1 1
E
printf '\ntest\tdata\tseed\tpulses\tfailed\texpected\n'
for d in constant drift; do
	for s in 1 2 3 4 5 6 7 8 9 10; do
		x=
		case $d in drift) x='-a 0.1:7200' ;; esac
		"$R" src fake -S $((seed + s)) -b 1200 -T 86400 $x > "$top/s"
		"$R" char "$top/s" > "$top/o" || :
		awk -F'\t' '$3 == "dpc" { n += $4 } END { printf "%d ", n }' "$top/s" >> "$top/$d"
		awk -F'\t' '/disp/ && $1 == "FAIL" { f++ } /disp/ { n++ } END { printf "%d %d\n", f, n }' "$top/o" >> "$top/$d"
	done
	awk -v d=$d -v s=$((seed + 1)) '{ p += $1; r += $2 > 0; n += $3 } END {
		printf "dispersion\t%s\t%d-%d\t%d\t%d of 10 runs, %d tests\t%s\n", d, s, s + 9, p, r, n, d == "drift" ? "all" : "none, about 1 in 1000 tests by chance"
		exit !(n && (d == "drift" ? r == 10 : r <= 1)) }' "$top/$d" || code=3
	seed=$((seed + 10))
done
case $code in 0) printf '\nPASS\n' ;; *) printf '\nFAIL\n' ;; esac
exit $code
