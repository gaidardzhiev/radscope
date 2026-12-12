# Copyright (C) 2026 Ivan Gaydardzhiev
# SPDX-License-Identifier: GPL-3.0-only

set -eu
. "$here/lib.sh"
${HOSTCC:-gcc} -O1 -o pty "$here/pty.c"
TERM=xterm-256color LANG=C.UTF-8 LC_ALL=C.UTF-8 HOME=$PWD
export TERM LANG LC_ALL HOME
D=$(cd "$here/.." && pwd)
nl='
'
W=$(printf "\027") S=$(printf "\022") E=$(printf "\033") T=$(printf "\t")
"$R" src fake -S 1 -T 7200 -s 5000:3:300 -k 153.8 > a
body() { sed -e 1d -e '$d' "$1"; }
cat > one <<'E'
source a a
view strip
E
"$R" ui --dump -s 100x31 one > u; "$R" view strip -s 100x30 --dump a > v
body u > u1; sed 1d v > v1; same 'a pane shows what the view shows alone' u1 v1
for t in 1700003000 1700006500 1700000010; do
	"$R" ui --dump -s 100x31 -c "seek $t" one > u; "$R" view strip -s 100x30 --dump -U $t a > v
	body u > u1; sed 1d v > v1; same "seek back to $t equals a view that stopped there" u1 v1
done
"$R" ui --dump -s 100x31 -c 'seek start' -c 'seek 1700005500' -c 'seek +600' -c 'step -5' -c 'step 5' -c 'seek 1700003000' one > u
"$R" view strip -s 100x30 --dump -U 1700003000 a > v; body u > u1; sed 1d v > v1; same 'the way there does not matter' u1 v1
cat > der <<'E'
source a a
source s @a radscope stat -A
source d @s radscope run %{dir}/prog/detect.rad
layout row(1,2)
pane 1 main s raw -k stat
pane 2 main d raw
E
awk -F'\t' '$1 + 0 <= 1700005200' a > a5
"$R" ui --dump -s 161x31 -c 'seek 1700005200' der > u
"$R" stat -A < a5 | awk -F'\t' '$3 == "stat" && $1 + 0 < 1700005200' > s5; "$R" view raw -k stat -s 80x30 --dump s5 > v
body u | cut -c1-80 > u1; sed 1d v > v1
eq 'derived statistics after a seek: those of the shortened input' "$(grep -c . u1)" 29
awk '{ sub(/ +$/, "") } $0 != ""' u1 | grep -v 1700005200 | tail -5 > x; awk '{ sub(/ +$/, "") } $0 != ""' v1 | tail -5 > y; same 'line by line' x y
"$R" ui --dump -s 161x31 der > u; "$R" ui --dump -s 161x31 -c 'seek 1700002000' -c live der > v; same 'VM state after back and forth equals a single pass' u v

cat > many <<'E'
source a a
source a2 a
source b !radscope src fake -S 2 -T 7200 -n b
source s @a radscope stat
group two
workspace first
layout col(2:row(1,3:2),row(3,col(4,5)))
pane 1 main a strip -t "one 'quoted' \"title\""
pane 2 main a2 hist -c #ff0000 -F "$n >= 0"
pane 3 two b strip
pane 4 main s table -k stat -f cpm,lo,hi -g verdict
pane 5 two b num
workspace second
view health
workspace first
E
"$R" ui --dump -s 130x40 -c 'cursor 1700003000' -c 'select 1700001000 1700002000' -c 'focus 3' -c 'resize h +10' -c 'seek 1700004000' -c 'bind F5 live' -c 'unbind G' -c 'write saved' many > u
"$R" ui --dump -s 130x40 saved > v; same 'a saved session comes back' u v
"$R" ui --dump -s 130x40 -c 'write again' saved > /dev/null; same 'and saving it again gives the same file' saved again
grep -q '^unbind G' saved && grep -q '^bind F5 live' saved && good 'bindings are saved' || bad 'bindings'
grep -q '1 PAUSED\|1 SIM' u; h=$(sed -n 1p u); case $h in *'1 SIM main'*'2 SIM main'*) good 'groups are independent: main unmoved' ;; *) bad "groups: $h" ;; esac
grep -q '3 PAUSED two' u && good 'while two is paused' || bad 'group two'
"$R" ui --dump -s 130x40 -c "in two select 1700001000 1700002000" many | sed -n 1p | grep -q SELECTION && bad "a selection leaks into another group" || good "a selection stays in its group"
"$R" ui --dump -s 130x40 -c 'select 1700001000 1700002000' many > u
"$R" ui --dump -s 130x40 many > v
grep -q 'SELECTION' u && ! grep -q SELECTION v && good 'linked selection reaches the histogram' || bad 'selection'
"$R" ui --dump -s 130x40 -c 'cursor 1700001000' many > u; cmp -s u v && bad cursor || good 'linked cursor is drawn'
for f in 1 30; do "$R" ui --dump -s 130x40 -c "set fps $f" many > "f$f"; done; same 'the refresh rate changes nothing' f1 f30
eq 'identical sources share one stream' "$("$R" ui --dump -s 60x10 -c 'source x !sleep 1; printf "1.000\\ta\\tb\\t%s\\n" $$' -c 'source y !sleep 1; printf "1.000\\ta\\tb\\t%s\\n" $$' -c 'use x' -c 'view raw' -c 'split use y' -c 'view raw' -c redraw one | grep -o '  b  [0-9]*' | sort -u | wc -l)" 1

"$R" ui --dump -s 120x40 -c 'sweep 10,60,300,900 hist -p {}' one > u
eq 'sweep: four panes' "$(grep -c '[1-4] RECORDED\|[1-4] SIM' u)" 2
for p in 10 60 300 900; do grep -q "of $p s" u || printf '%s ' $p; done > m; eq 'with their parameters' "$(cat m)" ''
"$R" ui --dump -s 120x40 -c 'source w{} @a radscope stat -w {}' -c 'sweep 60,600 -u w{} raw -k stat' one > u
eq 'sweep over a derived source' "$(grep -c '60000000.*600000000' u)" 11
for c in 'split' 'vsplit' 'close' 'max' 'equal' 'swap 1' 'next' 'move h' 'layout row(' 'layout 1,2' 'pane 9 main a strip' 'nonsense' 'view nothing' 'seek never' 'source a b' 'help nothing' 'set fps 0' 'workspace 7' 'group main follow main' 'use z' 'sweep , hist' 'in x seek 1' 'key' 'resize q 1' 'note x' 'bind' "view strip 'x" 'dump /nonexistent/x' 'write /nonexistent/x'; do
	r=0; "$R" ui --dump -s 60x12 -c "$c" one > /dev/null 2>&1 || r=$?; printf '%s:%s ' "$r" "$c"
done > rc
eq 'commands succeed or fail as they should' "$(tr ' ' '\n' < rc | grep -o '^[0-9]*:' | tr -d '\n')" '0:0:0:0:0:0:0:0:1:1:1:1:1:1:1:1:1:1:1:1:1:1:1:1:1:1:1:1:1:'
printf 'source a !radscope src fake -S 1 -T 7200\nview strip\n' > big
(trap '' XFSZ; ulimit -f 200; "$R" ui --dump -s 120x8 big > big.out 2> /dev/null) || :
grep -q 'source a failed.*spool.*the display is incomplete' big.out && good 'a full spool is reported in the pane' || bad "full spool: $(sed -n 2p big.out)"
: > data.tsv; cp a data.tsv; r=0; "$R" ui --dump -s 60x12 -c 'write data.tsv' one 2>/dev/null > /dev/null || r=$?
eq 'write refuses a file that is no layout' "$r $(cmp a data.tsv && printf same)" '1 same'
r=0; "$R" ui --dump -s 60x12 -c 'set notes a' -c 'cursor 1700000100' -c 'note hello' one > /dev/null 2>&1 || r=$?; eq 'a note never goes into a source' "$r $(cmp a data.tsv && printf same)" '1 same'
"$R" ui --dump -s 60x12 -c 'set notes n' -c 'cursor 1700000100' -c 'note	tab and text' one > /dev/null; eq 'but into its own file' "$(cut -f1-3 n)" '1700000100.000	ui	note'

./pty 100x30 want:'1 SIM strip' send:':' want:'Tab completes' send:"vie$T" want:'view TYPE' send:"hist${nl}" want:'number' \
	send:"$W" send:v want:empty send:":num${nl}" want:'counting interval' size:60x20 wait:500 screen size:120x35 wait:500 want:'2 SIM num' \
	send:"${W}c" wait:500 send:":" wait:100 send:"${E}[A" wait:200 screen send:"$E" wait:200 send:":quit${nl}" exit:3000 state -- "$R" ui one > p.out 2>&1 || :
grep -q '^exit 0' p.out && grep -q 'termios same, alternate screen off, cursor shown' p.out && good 'typing, completion, splits, resizing, closing, quitting' || bad "session: $(grep -v '^ ' p.out | head -5)"
grep -q '^:num' p.out && good 'history' || bad 'history'
./pty 100x30 want:'1 SIM strip' send:":sp hist${nl}" want:'2 SIM' send:":" send:"$S" send:"his" want:'search the history: his' send:"${nl}" wait:500 send:'?' want:'command line' send:'q' wait:200 send:" " want:PAUSED send:"," wait:300 send:"E" want:'SIM' send:":quit${nl}" exit:3000 state -- "$R" ui one > p.out 2>&1 || :
grep -q '^exit 0' p.out && good 'history search, help, pause, step, live' || bad "session 2: $(tail -3 p.out)"
./pty 100x12 want:'workspace-two' send:":quit${nl}" exit:3000 -- "$R" ui -D 'in=!radscope src fake -r 30 -T 0' -c 'workspace workspace-two' monitor > p.out 2>&1 && good 'commands given with -c run with an endless source too' || bad "-c: $(tail -2 p.out)"

./pty 100x30 want:'1 SIM strip' send:":sp hist${nl}" want:'2 SIM' sh:'pkill -9 -f "^radscope [v]iew hist"' want:'killed by signal 9' want:'number' screen send:":quit${nl}" exit:3000 state -- "$R" ui one > p.out 2>&1 || :
grep -q '^exit 0' p.out && grep -q 'number' p.out && good 'a killed view is reported and starts again' || bad "killed view: $(tail -3 p.out)"
./pty 100x30 want:'1 SIM strip' send:":sp view hist -Z${nl}" want:'view failed' send:"${W}k" want:'baseline' send:":quit${nl}" exit:3000 state -- "$R" ui one > p.out 2>&1 || :
grep -q '^exit 0' p.out && good 'a view that cannot start leaves the others alone' || bad "bad view: $(tail -3 p.out)"
./pty 100x30 want:'1 SIM strip' sh:'kill -9 $(pgrep -xf "/[^ ]*/radscope ui one" | tail -1)' exit:3000 state -- "$R" ui one > p.out 2>&1 || :
grep -q 'termios same, alternate screen off, cursor shown' p.out && good 'compositor killed with SIGKILL: terminal restored' || bad "kill -9: $(tail -3 p.out)"
./pty 100x30 want:'1 SIM strip' sh:'kill -9 $(pgrep -xf "/[^ ]*/radscope ui one" | head -1)' wait:1500 state -- "$R" ui one > p.out 2>&1 || :
grep -q 'termios same, alternate screen off, cursor shown' p.out && good 'supervisor killed with SIGKILL: terminal restored' || bad "kill -9 supervisor: $(tail -3 p.out)"
for s in 15 1; do ./pty 100x30 want:'1 SIM strip' sig:$s exit:3000 state -- "$R" ui one > p.out 2>&1 || :; grep -q 'termios same, alternate' p.out && good "signal $s: terminal restored" || bad "signal $s"; done
eq 'nothing is left running' "$(pgrep -fc "^radscope [v]iew" || :)" 0

printf 'source a a\nview strip\nseek start\nplay 2000\n' > fast; printf 'source a a\nview strip\nseek start\nplay 5000\n' > faster
for f in fast faster; do rm -f $f.d; ./pty 100x31 want:'end of the recording' wait:500 send:":dump $f.d${nl}" wait:700 send:":quit${nl}" exit:3000 -- "$R" ui $f > /dev/null 2>&1 || bad "$f"; done
"$R" view strip -s 100x30 --dump -C true a > v; body fast.d > f1; body faster.d > f2; same 'replay at 2000x and 5000x ends in the same picture' f1 f2
sed 1d v > v1; same 'that of the whole file' f1 v1

mkdir arc; rm -f sock
("$R" src fake -S 5 -T 14 -r 1 -i 0.1 | "$R" log -f -1 arc | "$R" serve sock) & st=$!
waitfor sock
printf 'source l sock\nsource h arc\nlayout col(1,2)\npane 1 main l raw -k count\npane 2 main h raw -k count\n' > att
./pty 100x20 want:count wait:1000 send:' ' want:PAUSED wait:1500 screen send:E wait:800 screen sh:'kill -9 $(pgrep -xf "/[^ ]*/radscope ui att")' wait:300 -- "$R" ui att > p.out 2>&1 || :
./pty 100x20 want:count wait:500 screen send:":detach sess${nl}" exit:3000 state -- "$R" ui att > p2.out 2>&1 || :
grep -q '^exit 0' p2.out && good 'attach again after kill -9, then detach' || bad "attach: $(tail -3 p2.out)"
./pty 100x20 want:count wait:300 screen send:":quit${nl}" exit:3000 -- "$R" ui sess > p3.out 2>&1 && grep -q count p3.out && good 'reconnect with the detached session' || bad 'reconnect'
wait $st || :
eq 'acquisition and archive never noticed: 140 intervals without a gap' "$(cat arc/*.tsv | awk -F'\t' '$3 == "count" { if (n++ && $4 != l + 1) g++; l = $4 } END { print n - 1, g + 0 }')" '140 0'
"$R" src fake -S 5 -T 14 -i 0.1 | grep -c . > n1; cat arc/*.tsv | grep -c . > n2; same 'the archive has every record' n1 n2

for l in monitor laboratory survey compare; do
	"$R" ui --dump -s 120x40 $l > $l.out 2> err || bad "$l: $(cat err)"
	! grep -q 'failed\|empty;' $l.out && good "layout $l runs on simulation" || bad "layout $l: $(grep failed $l.out | head -2)"
	case ${GOLD:-} in 1) cp $l.out "$here/gold/ui_$l.txt" ;; esac
	same "golden $l" $l.out "$here/gold/ui_$l.txt"
done
./pty 110x30 want:'tubePulseCount' want:'GET tubeRate' wait:500 send:":quit${nl}" exit:3000 state -- "$R" ui raw > p.out 2>&1 || :; grep -q '^exit 0' p.out && good 'layout raw runs the driver against the emulator' || bad 'layout raw'
./pty 110x30 want:'resident memory' want:'KiB' wait:3000 screen send:":quit${nl}" exit:3000 state -- "$R" ui custom > p.out 2>&1 || :
grep -q '^exit 0' p.out && grep -q 'LIVE' p.out && good 'layout custom shows ordinary processes' || bad 'layout custom'
mkdir -p up/starc; "$R" src fake -S 5 -T 7200 -b 25 | "$R" log -q up/starc
"$R" ui --dump -s 160x50 -D in="$PWD/up/starc" station > station.out 2> err || bad "station: $(cat err)"
eq 'layout station shows all 14 panes on an archive' "$(grep -o '[0-9][0-9]* SIM [a-zA-Z]' station.out | cut -d' ' -f1 | sort -un | tr '\n' ' ')" '1 2 3 4 5 6 7 8 9 10 11 12 13 14 '
! grep -q 'failed\|empty;\|No matching records yet' station.out && good 'and every pane has data' || bad "station: $(grep 'failed\|No matching' station.out | head -2)"
case ${GOLD:-} in 1) cp station.out "$here/gold/ui_station.txt" ;; esac
same 'golden station' station.out "$here/gold/ui_station.txt"
r=0; "$R" ui --dump -s 160x50 station > /dev/null 2> err || r=$?
eq 'layout station without -D in= stops' "$r $(grep -c 'undefined: %{in}' err)" '1 2'
"$R" ui --dump -s 160x50 -D in="$PWD/up" station > station.up 2> /dev/null || :
grep -q 'No matching records yet' station.up && good 'a folder above the day files shows no records' || bad 'station on the folder above the archive'
eq 'station-counter reads the counter like simple-counter' "$(grep '^default' "$here/../layout/station-counter" | cmp -s - "$(grep '^default' "$here/../layout/simple-counter" > sc; printf sc)" && printf same) $(grep -c '^load station$' "$here/../layout/station-counter")" 'same 1'
rm -f tty0; "$R" emu -i "FNIRSI GC-03" -l "$PWD/tty0" -T 120 & em=$!
waitfor tty0
./pty 160x50 want:'rate, 60 s bins' wait:4000 screen send:":q${nl}" exit:5000 -- "$R" ui -D "tty=$PWD/tty0" -D "data=$PWD/sdata" station-counter > sc.out 2>&1 || :
grep -q 'rate, 60 s bins' sc.out && good 'station-counter shows the rate pane with the emulated counter' || bad "station-counter: $(tail -3 sc.out)"
eq 'and keeps its readings in data' "$(cat sdata/*.tsv 2> /dev/null | awk -F'\t' '$3 == "count"' | grep -c . | awk '{ print ($1 > 0) }') $(ls sdata 2> /dev/null | grep -c '^[0-9-]*\.tsv$')" '1 1'
sleep 1; n=$(pgrep -fc "radscope src gc03 $PWD/tty0" || :); pkill -f "radscope src gc03 $PWD/tty0" || :
eq 'no driver for the emulated counter is left running' "$n" 0
kill $em 2> /dev/null || :; wait $em 2> /dev/null || :
for t in linux vt100 xterm dumb; do (TERM=$t; LANG=C; LC_ALL=C; export TERM LANG LC_ALL; ./pty 80x24 want:'strip' wait:300 screen send:":quit${nl}" exit:3000 state -- "$R" ui one > p.$t 2>&1) || :
	grep -q '^exit 0' p.$t && ! LC_ALL=C grep -q '[^ -~]' p.$t && good "TERM=$t in the C locale: ASCII only" || bad "TERM=$t"; done
"$R" ui --commands | grep -c . > n1; between 'command reference' "$(cat n1)" 50 70
done_
