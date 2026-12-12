# Copyright (C) 2026 Ivan Gaydardzhiev
# SPDX-License-Identifier: GPL-3.0-only

pass=0
fail=0
skip=0
say() { printf '%s\n' "$*"; }
good() { pass=$((pass + 1)); printf 'ok\t%s\t%s\n' "$suite" "$1"; }
bad() { fail=$((fail + 1)); printf 'FAIL\t%s\t%s\n' "$suite" "$1"; }
skipped() { skip=$((skip + 1)); printf 'skip\t%s\t%s\n' "$suite" "$1"; }
ok() { n=$1; shift; "$@" >/dev/null 2>&1 && good "$n" || bad "$n"; }
rc() { n=$1; w=$2; shift 2; c=0; "$@" >/dev/null 2>&1 || c=$?; [ "$c" = "$w" ] && good "$n" || bad "$n: exit $c, expected $w"; }
eq() { [ "$2" = "$3" ] && good "$1" || bad "$1: got '$2', expected '$3'"; }
same() { cmp -s "$2" "$3" && good "$1" || bad "$1: $2 and $3 differ"; }
near() {
	awk -v a="$2" -v b="$3" -v t="$4" 'BEGIN { d = a - b; d = d < 0 ? -d : d; exit !(a != "" && a == a + 0 && d <= t) }' &&
		good "$1 ($2)" || bad "$1: got $2, expected $3 within $4"
}
between() {
	awk -v a="$2" -v l="$3" -v h="$4" 'BEGIN { exit !(a != "" && a + 0 >= l + 0 && a + 0 <= h + 0) }' &&
		good "$1 ($2)" || bad "$1: got $2, expected $3..$4"
}
waitfor() {
	i=0
	while [ ! -e "$1" ] && [ "$i" -lt 200 ]; do
		sleep 0.05
		i=$((i + 1))
	done
}
done_() { printf 'total\t%s\t%s passed, %s failed, %s skipped\n' "$suite" "$pass" "$fail" "$skip"; [ "$fail" = 0 ] || exit 3; }
