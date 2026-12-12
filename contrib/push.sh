#!/bin/sh
# Copyright (C) 2026 Ivan Gaydardzhiev
# SPDX-License-Identifier: GPL-3.0-only

set -eu
use() {
	printf 'usage: push.sh ssh <host> <kind> <severity> <time> <text>\n       push.sh http <url> <kind> <severity> <time> <text>\n' >&2
	exit 2
}
[ $# -ge 6 ] || use
how=$1 to=$2 kind=$3 sev=$4 time=$5 text=$6
case $to in -* | '') use ;; esac
line() { printf '%s\t%s\t%s\t%s\n' "$time" "$kind" "$sev" "$text"; }
case $how in
ssh) line | ssh -o BatchMode=yes -o ConnectTimeout=20 "$to" 'cat >> radscope-alerts' ;;
http)
	command -v curl > /dev/null && {
		line | curl -fsS -m 40 -H 'Content-Type: text/plain' --data-binary @- -o /dev/null "$to"
		exit
	}
	wget -q -T 40 -O /dev/null --header='Content-Type: text/plain' --post-data="$(line)" "$to"
	;;
*) use ;;
esac
