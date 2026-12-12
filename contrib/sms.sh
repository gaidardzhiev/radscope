#!/bin/sh
# Copyright (C) 2026 Ivan Gaydardzhiev
# SPDX-License-Identifier: GPL-3.0-only

set -eu
[ $# -ge 6 ] || {
	printf 'usage: sms.sh <modem tty> <number> <kind> <severity> <time> <text>\n' >&2
	exit 2
}
tty=$1 to=$2 kind=$3 sev=$4 text=$6
case $to in
*[!0-9+]* | '')
	printf 'sms.sh: bad number\n' >&2
	exit 2
	;;
esac
at=$(date -u +%H:%MZ)
msg=$(printf 'radscope %s %s %s: %s' "$at" "$sev" "$kind" "$text" | LC_ALL=C tr -c ' -Z_a-z' ' ' | cut -c1-160)
dir=$(mktemp -d)
pid=
clean() {
	[ -z "$pid" ] || kill "$pid" 2> /dev/null || :
	rm -rf "$dir"
}
trap clean EXIT
trap 'exit 1' INT TERM HUP
exec 3<> "$tty"
stty raw -echo -ixon -ixoff 115200 <&3 2> /dev/null || stty raw -echo <&3
cat <&3 >> "$dir/in" &
pid=$!

expect() {
	i=0
	while [ $i -le "$2" ]; do
		grep -q "$1" "$dir/in" && return 0
		grep -q 'ERROR' "$dir/in" && break
		sleep 1
		i=$((i + 1))
	done
	printf 'sms.sh: no %s from the modem: ' "$1" >&2
	tr -d '\r' < "$dir/in" | tr '\n' ' ' >&2
	printf '\n' >&2
	return 1
}

ask() {
	: > "$dir/in"
	printf '%s\r' "$1" >&3
	expect "$2" "$3"
}

printf '\033' >&3
ask AT OK 3 2> /dev/null || ask AT OK 3 || exit 1
ask 'AT+CMGF=1' OK 5 || exit 1
ask "AT+CMGS=\"$to\"" '>' 10 || { printf '\033' >&3; exit 1; }
: > "$dir/in"
printf '%s\032' "$msg" >&3
expect '+CMGS:' 45 || exit 1
