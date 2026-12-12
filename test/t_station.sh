# Copyright (C) 2026 Ivan Gaydardzhiev
# SPDX-License-Identifier: GPL-3.0-only

set -eu
. "$here/lib.sh"
D=$(cd "$here/.." && pwd)
CC=${HOSTCC:-gcc}
tab=$(printf '\t')
val() { sed -n "s/^$2$tab//p" "$1"; }
"$R" src fake -S 1 -T 21600 -k 153.8 -s 14400:3:900 -g 18000:120 -w '59.3,18.0;59.31,18.0:1' > s
"$R" stat -A < s | "$R" detect -A > e
"$R" alert -A < e > f; "$R" state st < f > g; same 'state copies the stream' f g
eq 'the six files and nothing else' "$(ls -A st | tr '\n' ' ')" 'alert baseline health position rate verdict '
eq 'rate is the last stat record' "$(val st/rate cpm) $(val st/rate lo) $(val st/rate hi) $(val st/rate pulses) $(val st/rate time)" "$(awk -F'\t' '$3 == "stat" { l = $6 " " $7 " " $8 " " $4 " " $1 } END { print l }' f)"
eq verdict "$(val st/verdict verdict)" "$(awk -F'\t' '$3 == "stat" { l = $10 } END { print l }' f)"
eq 'baseline' "$(val st/baseline cpm) $(val st/baseline state)" "$(awk -F'\t' '$3 == "base" { l = $6 " " $9 } END { print l }' f)"
eq 'position' "$(val st/position lat) $(val st/position lon)" "$(awk -F'\t' '$3 == "fix" { l = $4 " " $5 } END { print l }' f)"
eq 'newest alert first, ten at most' "$(head -1 st/alert | cut -f1-2) $(grep -c . st/alert)" "$(awk -F'\t' '$3 == "alert" { n++; l = $1 "\t" $4 } END { print l, (n > 10 ? 10 : n) }' f)"
eq 'health after the end' "$(val st/health state)" ended
touch run
(while [ -e run ]; do cat st2/rate 2> /dev/null | wc -l; done | sort -u > lines) & rd=$!
"$R" state -q st2 < f; "$R" state -q st2 < f; rm run; wait $rd
eq 'a reader never sees half a file' "$(tr -d ' \n' < lines | sed 's/^0//')" 7

kinds() { "$R" alert "$@" | awk -F'\t' '$3 == "alert" { print $4 }' | sort -u | tr '\n' ' '; }
eq "step and gap; fixes go on, so the source is not lost" "$(kinds < e)" "detect gap "
eq "without fixes it is" "$(grep -v "${tab}fix$tab" e | kinds)" "back detect gap lost "
"$R" src fake -S 2 -T 20000 | "$R" stat -A | "$R" detect -A -F 0.001 > q; eq 'quiet data: no alerts' "$(kinds < q)" ''
printf "1.000\tx\tnote\tz\n" > d0
eq 'heartbeats each hour of data' "$("$R" alert < q | awk -F'\t' '$3 == "hb"' | grep -c .)" 5
eq "a clock that jumps does not release a flood of them" "$({ cat d0; "$R" src fake -T 100; } | "$R" alert | grep -c "${tab}hb$tab")" 1
r() { printf '%s\tx\t%s\n' "$1" "$2"; }
{ r 1.000 "session	1	sim	x	-	1"; r 2.000 "bat	3.9"; r 3.000 "bat	3.4"; r 4.000 "bat	3.45"; r 5.000 "bat	3.9"; r 6.000 "bat	3.3"; } > b
eq 'battery: once per discharge' "$("$R" alert < b | awk -F'\t' '$4 == "battery"' | grep -c .)" 2
{ r 1.000 "cfg	tubeSensitivity	153.8	x"; r 2.000 "cfg	tubeSensitivity	153.8	x"; } > c; eq 'unchanged parameter' "$(kinds -p tubeSensitivity=100:200 < c)" ''
r 3.000 "cfg	tubeSensitivity	300	x" >> c; eq 'changed and out of range' "$(kinds -p tubeSensitivity=100:200 < c)" 'config range '
printf '1.000\tlog\tdisk\tresumed after 12 s\t4096\n' > d; eq 'archive not writable' "$(kinds < d)" 'disk '
{ "$R" src fake -S 3 -T 7200; "$R" src fake -S 3 -T 7200 -b 0.000001 -t 1700007200 -c 5000 | grep dpc; } > z; eq 'a silent tube' "$(kinds < z)" 'nopulse '

cat > hook.sh <<'E'
#!/bin/sh
printf '%s|' "$@" >> hook.log
printf '\n' >> hook.log
E
chmod +x hook.sh
"$R" alert -- ./hook.sh A 'b c' < e > /dev/null; [ ! -e hook.log ] && good 'simulated alerts do not reach the command' || bad 'hook ran for simulation'
"$R" alert -f -- ./hook.sh A 'b c' < e > h1
eq 'arguments in order, text as one' "$(head -1 hook.log | cut -d'|' -f1-4,6)" "A|b c|detect|alarm|$(awk -F'\t' '$3 == "alert" { print $6; exit }' h1)"
n=$(awk -F'\t' '$3 == "alert" && $4 == "detect"' h1 | grep -c .); m=$(grep -c '|detect|' hook.log)
[ "$m" -ge 1 ] && [ "$m" -lt "$n" ] && good "repetitions are held back ($m of $n)" || bad "rate limit: $m of $n"
printf '#!/bin/sh\nprintf x >> tries\nexit 1\n' > no.sh; printf '#!/bin/sh\nsleep 100\n' > slow.sh; chmod +x no.sh slow.sh
"$R" alert -f -- ./no.sh < d > o 2> /dev/null; eq 'three attempts, then a record' "$(cat tries) $(grep -c 'given up after 3 attempts' o)" 'xxx 1'
t0=$(date +%s); { cat d; "$R" src fake -T 100; } | "$R" alert -A -f -t 2 -- ./slow.sh 2> /dev/null | { sed -n '$='; } > n &
sleep 1.5; wait; t1=$(date +%s); between 'a hanging command is ended' $((t1 - t0)) 6 40
"$R" src fake -T 100 | grep -c . > n0; between 'and the stream was complete' "$(cat n)" "$(cat n0)" 300

$CC -O1 -o modem "$here/modem.c"
./modem tty > m.log & mo=$!
waitfor tty
rc 'sms.sh' 0 "$D/contrib/sms.sh" ./tty +46700000000 detect alarm 1.000 'rate up; `id` $(id) "x" ü'
eq 'dialogue' "$(sed 3q m.log | tr '\n' ' ')" 'command AT command AT+CMGF=1 command AT+CMGS="+46700000000" '
grep -q '^text radscope [0-9:]*Z alarm detect: rate up;  id  $(id) "x"' m.log && good 'text arrives, unsafe characters replaced' || bad "text: $(tail -1 m.log)"
rc 'sms.sh: no number' 2 "$D/contrib/sms.sh" ./tty 'x;y' a b c d
kill $mo; wait $mo || :
./modem tty2 fail > m.log & mo=$!
waitfor tty2
rc 'sms.sh: refused by the network' 1 "$D/contrib/sms.sh" ./tty2 +46700000000 detect alarm 1.000 x
kill $mo; wait $mo || :
mkdir bin; printf '#!/bin/sh\nprintf "%%s|" "$@" > ssh.args\ncat > ssh.in\n' > bin/ssh; printf '#!/bin/sh\nprintf "%%s|" "$@" > curl.args\ncat > curl.in\n' > bin/curl; chmod +x bin/*
rc 'push.sh ssh' 0 env PATH="$PWD/bin:$PATH" "$D/contrib/push.sh" ssh me@example.invalid gap warn 5.000 "a; b'c"
eq 'the text is data, never a command' "$(cat ssh.in)" "5.000${tab}gap${tab}warn${tab}a; b'c"
rc 'push.sh http' 0 env PATH="$PWD/bin:$PATH" "$D/contrib/push.sh" http http://example.invalid/x gap warn 5.000 "a; b'c"
same 'same line' ssh.in curl.in
rc 'push.sh: usage' 2 "$D/contrib/push.sh" http -x a b c d

RS=$R RS_DIR=$PWD/arc RS_RUN=$PWD/run1 RS_SRC='"$RS" src fake -r 5 -T 0 -S 9 -n st' RS_STALE=30 RS_WATCHDOG=$PWD/wd RS_STAT='-w 10' RS_HOOK=
export RS RS_DIR RS_RUN RS_SRC RS_STALE RS_WATCHDOG RS_STAT RS_HOOK
: > wd
"$D/contrib/station.sh" 2> station.log & sv=$!
waitfor run1/state/rate 20 || :
[ -s run1/state/rate ] && good 'station.sh: state appears' || bad "station: $(cat station.log)"
p=$(pgrep -f "^$R log $RS_DIR"); kill -9 "$p"; sleep 4
q=$(pgrep -f "^$R log $RS_DIR" || :); [ -n "$q" ] && [ "$p" != "$q" ] && good 'acquisition killed: started again' || bad 'acquisition not restarted'
p=$(pgrep -f "^$R serve $RS_RUN"); kill -9 "$p"; sleep 5
q=$(pgrep -f "^$R serve $RS_RUN" || :); [ -n "$q" ] && [ "$p" != "$q" ] && good 'server killed: started again' || bad 'server not restarted'
p=$(pgrep -f "^$R state -q $RS_RUN"); l=$(pgrep -f "^$R log $RS_DIR"); kill -9 "$p"; sleep 5
q=$(pgrep -f "^$R state -q $RS_RUN" || :); [ -n "$q" ] && [ "$p" != "$q" ] && [ "$l" = "$(pgrep -f "^$R log $RS_DIR")" ] && good 'evaluation killed: started again, acquisition untouched' || bad 'evaluation not restarted'
a=$(cat "$RS_DIR"/*.tsv | grep -c .); "$R" sub "$RS_RUN/sock" > /dev/null & c=$!; sleep 1; kill -9 $c; wait $c 2> /dev/null || :
sleep 1; b=$(cat "$RS_DIR"/*.tsv | grep -c .); [ "$b" -gt "$a" ] && good 'a reader comes and goes' || bad 'archive stopped'
kill $sv; wait $sv || :
eq 'stopping leaves no process' "$(pgrep -fc "$RS_RUN|$RS_DIR" || :)" 0
case $(cat wd) in .....*V) good 'the watchdog file was fed and closed with V' ;; *) bad "watchdog: $(cat wd)" ;; esac
done_
