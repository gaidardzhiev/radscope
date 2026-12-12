#!/bin/sh
# Copyright (C) 2026 Ivan Gaydardzhiev
# SPDX-License-Identifier: GPL-3.0-only

set -eu
use() {
	printf 'usage: station.sh [start | check]\nsettings are environment variables, see doc/station.md\n' >&2
	exit 2
}
case ${1:-start} in start | check) ;; *) use ;; esac
RS=${RS:-radscope}
RS_DIR=${RS_DIR:-/var/lib/radscope}
RS_RUN=${RS_RUN:-/run/radscope}
RS_SRC=${RS_SRC:-"$RS src gc03 /dev/ttyACM0"}
RS_STAT=${RS_STAT:-}
RS_DETECT=${RS_DETECT:-}
RS_ALERT=${RS_ALERT:-}
RS_HOOK=${RS_HOOK:-}
RS_WATCHDOG=${RS_WATCHDOG:-}
RS_STALE=${RS_STALE:-60}
RS_REBOOT=${RS_REBOOT:-600}
RS_WAIT=${RS_WAIT:-60}
export RS RS_DIR RS_RUN RS_SRC RS_STAT RS_DETECT RS_ALERT RS_HOOK

say() { printf 'station: %s\n' "$*" >&2; }

age() {
	w=$(sed -n 's/^written	\([0-9]*\).*/\1/p' "$RS_RUN/state/health" 2> /dev/null) || w=
	n=$(date +%s)
	printf '%s\n' $((n - ${w:-$1}))
}

case ${1:-start} in
check)
	a=$(age 0)
	s=$(sed -n 's/^state	//p' "$RS_RUN/state/health" 2> /dev/null) || s=
	printf '%s, written %s s ago\n' "${s:-none}" "$a"
	[ "$s" = ok ] && [ "$a" -le "$RS_STALE" ] && exit 0
	exit 1
	;;
esac

command -v setsid > /dev/null || { say 'setsid not found'; exit 1; }
mkdir -p "$RS_DIR" "$RS_RUN/state"
acq='' eval_=''
wd=0

acquire() {
	setsid sh -c 'eval "$RS_SRC" | "$RS" log "$RS_DIR" | { "$RS" serve "$RS_RUN/sock"; kill 0; }' &
	acq=$!
	acq0=$(date +%s)
}

evaluate() {
	setsid sh -c '"$RS" sub -w "$RS_RUN/sock" | "$RS" stat -A $RS_STAT | "$RS" detect -A $RS_DETECT |
		eval "\"\$RS\" alert -A $RS_ALERT ${RS_HOOK:+-- $RS_HOOK}" | "$RS" state -q "$RS_RUN/state"' &
	eval_=$!
	eval0=$(date +%s)
}

end() {
	kill -TERM "-$1" 2> /dev/null || :
	i=0
	while kill -0 "-$1" 2> /dev/null && [ $i -lt 5 ]; do
		sleep 1
		i=$((i + 1))
	done
	kill -KILL "-$1" 2> /dev/null || :
	wait "$1" 2> /dev/null || :
}

stop() {
	trap '' INT TERM HUP
	say stopping
	end "$acq"
	end "$eval_"
	[ $wd = 0 ] || printf V >&3
	exit 0
}

case $RS_WATCHDOG in
'') ;;
*)
	exec 3> "$RS_WATCHDOG"
	wd=1
	;;
esac
born=$(date +%s)
da=1 de=1 na=0 ne=0
acquire
evaluate
trap stop INT TERM HUP
say "started, archive $RS_DIR"
while :; do
	sleep 1 &
	wait $! || :
	now=$(date +%s)
	[ $((now - acq0)) -le 300 ] || da=1
	[ $((now - eval0)) -le 300 ] || de=1
	case $na in
	0)
		kill -0 "$acq" 2> /dev/null || {
			end "$acq"
			say "acquisition ended, again in $da s"
			na=$((now + da))
			da=$((da * 2 > RS_WAIT ? RS_WAIT : da * 2))
		}
		;;
	*) [ "$now" -lt "$na" ] || { acquire; na=0; } ;;
	esac
	a=$(age "$born")
	case $ne in
	0)
		kill -0 "$eval_" 2> /dev/null && { [ "$a" -le "$RS_STALE" ] || [ $((now - eval0)) -le "$RS_STALE" ]; } || {
			end "$eval_"
			say "evaluation ended or stuck, again in $de s"
			ne=$((now + de))
			de=$((de * 2 > RS_WAIT ? RS_WAIT : de * 2))
		}
		;;
	*) [ "$now" -lt "$ne" ] || { evaluate; ne=0; } ;;
	esac
	[ $wd = 0 ] || [ "$a" -gt "$RS_REBOOT" ] || printf . >&3
done
