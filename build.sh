#!/bin/sh
# Copyright (C) 2026 Ivan Gaydardzhiev
# SPDX-License-Identifier: GPL-3.0-only

set -eu
cd "$(dirname "$0")"
mode=${1:-release}
mkdir -p out
warn='-Wall -Wextra'
std='-std=c99 -D_GNU_SOURCE'
awk -F'|' '
	BEGIN { printf "static const struct { const char *id; double v; const char *unit; } accept[] = {\n" }
	NF >= 5 && $2 ~ /^ [a-z0-9_]+ $/ && $3 ~ /^ [0-9.]+ $/ {
		gsub(/ /, "", $2); gsub(/ /, "", $3); gsub(/^ | $/, "", $4)
		printf "\t{\"%s\", %s, \"%s\"},\n", $2, $3, $4
	}
	END { printf "\t{0, 0, 0}\n};\n" }
' doc/accept.md > out/accept.h
case $mode in
release)
	cc=${CC:-}
	[ -n "$cc" ] || { command -v musl-gcc >/dev/null 2>&1 && cc=musl-gcc || cc=gcc; }
	bin=${OUT:-radscope}
	$cc $std $warn -O2 ${CFLAGS:-} -static -Wl,--no-dynamic-linker -Iout -o "$bin" src/*.c -lm
	;;
diag)
	cc=${CC:-gcc}
	bin=${OUT:-out/radscope-diag}
	$cc $std $warn -Wpedantic -Wshadow -Wpointer-arith -Wstrict-prototypes -Wwrite-strings -Wno-discarded-qualifiers \
		-g -O1 -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=undefined \
		${CFLAGS:-} -Iout -o "$bin" src/*.c -lm
	;;
*)
	printf 'usage: build.sh [release | diag]\n' >&2
	exit 2
	;;
esac
printf '%s: %s, %s bytes\n' "$bin" "$cc" "$(wc -c < "$bin" | tr -d ' ')" >&2
