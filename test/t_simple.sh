# Copyright (C) 2026 Ivan Gaydardzhiev
# SPDX-License-Identifier: GPL-3.0-only

set -eu
. "$here/lib.sh"
${HOSTCC:-gcc} -O1 -o pty "$here/pty.c"
unset COLORTERM NO_COLOR
TERM=xterm-256color LC_ALL=C.UTF-8 HOME=$PWD
export TERM LC_ALL HOME
G=$here/gold
P='PRACTICE - not real readings'
esc=$(printf '\033')
rest='termios same, alternate screen off, cursor shown, wrap on, unknown sequences 0'
flat() { sed 's/^ *//; s/ *$//' "$@" | grep -v '^$' | tr '\n' ' ' | sed 's/ $//'; }
words() { "$R" view simple -b 600 -s 60x6 --dump "$@" | flat; }
mk() {
	awk -v plan="$1" -v mode="${2:-live}" -v t0="${3:-1700000000}" 'BEGIN {
		printf "%d.000\tc\tsession\t1\t%s\tgc03\t-\t1000000\n", t0, mode
		k = split(plan, a, " ")
		for (i = 1; i <= k; i++) {
			split(a[i], b, ":")
			for (j = 0; j < b[2]; j++) {
				t++
				if (b[1] != "-")
					printf "%d.000\tc\tdpc\t%d\t1000000\tok\t%d\t%d\n", t0 + t, b[1], t - 1, t
			}
		}
	}'
}

"$R" src fake -S 4 -b 60 -T 6000 -s 1200:4:600 -s 1800:25:600 -s 3000:0.05:600 -g 3600:780 > demo
cat > states <<'X'
learning|300|Learning what is usual here
same|1100|Same as usual
higher|1700|Higher than usual
much|2300|Much higher than usual. Tell the person who runs this.
back|2900|Same as usual
lower|3500|Lower than usual. The counter may need checking.
return|5000|Same as usual
X
gold() {
	case ${GOLD:-} in 1) cp "$1" "$G/simple_$1.txt" ;; esac
	same "golden $1" "$1" "$G/simple_$1.txt"
}
while IFS='|' read -r n t w; do
	t=$((1700000000 + t))
	eq "state $n" "$(words -U $t demo)" "$P $w"
	for m in quad ascii; do
		"$R" view simple -b 600 -m $m -U $t --dump demo > "$n.$m"
		gold "$n.$m"
	done
	"$R" view simple -b 600 -U $t --cdump demo > "$n.col"
done < states
lost() { { printf '!size\t%s\t%s\n' "$1" "$2"; awk -F'\t' '$1 + 0 < 1700003000' demo; printf '!now\t%s.000\n!draw\t1\n' "$3"; } | "$R" view simple -b 600 -C true --ipc; }
lost 80 24 1700003100 > none.col
said() { awk -F'\t' '$1 == "C" { print $6 }' | flat; }
eq 'state none: 29 s without a reading are tolerated' "$(lost 60 6 1700003028 | said)" "$P Same as usual"
eq 'state none: 31 s are not' "$(lost 60 6 1700003031 | said)" "$P No reading right now"
has() { awk -F'\t' -v c="$2" '$1 == "C" && ($4 == c || $5 == c) { f = 1 } END { exit !f }' "$1.col"; }
for s in learning same higher much lower; do
	has $s 00aa3c && has $s f0c800 && has $s d72323 && good "$s: green, yellow and red are all visible" || bad "$s: colours"
done
! has none 00aa3c && ! has none f0c800 && ! has none d72323 && has none 8c8c8c && good 'no reading: a grey scale' || bad 'no reading: colours'
row() { awk '/</ { s += NR; n++ } END { print n ? s / n : "none" }' "$1.ascii"; }
eq 'no marker while learning' "$(row learning)" none
{ printf '!size\t80\t24\n'; awk -F'\t' '$1 + 0 < 1700003000' demo; printf '!now\t1700003100.000\n!draw\t1\n'; } | "$R" view simple -b 600 -m ascii -C mono --ipc > o
grep -q '::::' o && ! grep -q '<\|+++\|###' o && good 'no reading without colour: no marker, one shade' || bad 'no reading without colour'
awk -v m="$(row much)" -v h="$(row higher)" -v s="$(row same)" -v l="$(row lower)" 'BEGIN { exit !(m < h && h < s && s < l) }' &&
	good 'without colour the marker has four heights in order' || bad "heights: $(row much) $(row higher) $(row same) $(row lower)"
band() { awk -v r="$(row "$1")" 'NR == int(r + 0.5) { print /#/ ? "top" : /\+/ ? "middle" : "bottom" }' "$1.ascii"; }
eq 'and stands in the part of the scale the words mean' "$(band much) $(band higher) $(band same) $(band lower)" 'top middle bottom bottom'
near 'as usual: the marker is at the line' "$(row same)" "$(awk '/usual -/ { print NR }' same.ascii)" 1
eq 'the line is labelled, and absent before it is known' "$(grep -c 'usual --' same.ascii) $(grep -c 'usual --' learning.ascii || :)" '1 0'

cat > limits <<'X'
1.9 times: green|10:700 19:400|Same as usual|
2.1 times: yellow|10:700 21:400|Higher than usual|
9.5 times: yellow|10:700 95:400|Higher than usual|
10.5 times: red|10:700 105:400|Much higher than usual. Tell the person who runs this.|
0.6 times: green|10:700 6:400|Same as usual|
0.4 times: lower|10:700 4:400|Lower than usual. The counter may need checking.|
no pulse at all: lower|10:700 0:60|Lower than usual. The counter may need checking.|
yellow stays at 1.6|10:700 21:400 16:400|Higher than usual|
and ends at 1.3|10:700 21:400 13:400|Same as usual|
red stays at 8|10:700 105:400 80:400|Much higher than usual. Tell the person who runs this.|
and ends at 6|10:700 105:400 60:400|Higher than usual|
other limits: yellow from 4|10:700 35:400|Same as usual|-o high=4 -o much=20
other limits: red from 20|10:700 150:400|Higher than usual|-o high=4 -o much=20
other limits: lower from 0.3|10:700 4:400|Same as usual|-o low=0.3
30 times: red after 3 s|10:700 300:3|Much higher than usual. Tell the person who runs this.|
one second with twice the pulses changes nothing|10:700 22:1 10:5|Same as usual|
a rise of a day does not become usual|10:700 30:90000|Higher than usual|
a counter that never counted|0:700|No reading right now|
after a gap nothing is claimed at once|10:700 -:100 10:5|No reading right now|
but soon|10:700 -:100 10:15|Same as usual|
X
while IFS='|' read -r n plan w o; do
	mk "$plan" > s
	eq "$n" "$(words $o s)" "$w"
done < limits
mk '10:700 300:60' > s
eq 'contact' "$(words -o 'contact=Anna Li, 555 0100' s)" 'Much higher than usual. Tell Anna Li, 555 0100.'
eq 'an empty contact' "$(words -o contact= s)" 'Much higher than usual. Tell the person who runs this.'
eq 'a contact in other letters' "$(words -o 'contact=Мария' s)" 'Much higher than usual. Tell Мария.'
eq 'contact through the layout' "$("$R" ui --dump -s 60x6 -D learn=600 -D in=demo -D "contact=Pat O'Neil" -c 'seek 1700002300' simple | flat)" "$P Much higher than usual. Tell Pat O'Neil."
mk '10:700 300:100' sim > s1; mk '10:700' live 1700001000 > s2; cat s1 s2 > s
eq 'real data after simulated: learned anew, no practice' "$(words -U 1700001300 s) / $(words s)" 'Learning what is usual here / Same as usual'
for o in low=2 high=1 much=2 stale=0 hihg=3; do rc "refused: $o" 2 "$R" view simple -o $o --dump s1; done

k=0
for s in 1x1 3x2 10x3 12x5 16x8 20x6 30x10 40x12 60x15 79x23 81x25 120x40 200x60 317x90; do
	for m in ascii half quad braille; do
		for t in 300 1100 1700 2300 3500; do
			"$R" view simple -b 600 -m $m -s $s -U $((1700000000 + t)) --dump demo > o 2> e || k=1
			[ "$(wc -l < o | tr -d ' ')" = "${s#*x}" ] || k=2
		done
	done
done
eq 'from 1x1 to 317x90, every state and mode' $k 0
eq '16x8: complete words' "$("$R" view simple -b 600 -s 16x8 -U 1700002300 --dump demo | flat)" "$P Much higher than usual. Tell the person who runs this."
eq '12x4: no part of a sentence' "$("$R" view simple -b 600 -s 12x4 -U 1700002300 --dump demo | flat)" 'Window too small'
"$R" view simple -b 600 -s 40x12 -U 1700001700 -m ascii --dump demo | grep -q '<<' && good '40x12 still has scale and marker' || bad 40x12
eq 'never a verdict, never a digit' "$(cat ./*.ascii | grep -ci 'safe\|danger\|[0-9]' || :)" 0

now=$(date +%s)
mk '10:700' live $((now - 700)) > live; mk '10:700' live $((now - 4000)) > old; mk '10:700' sim > sim
plain() { f=$1; shift; "$R" ui --dump -s 60x6 -D learn=600 -D "in=$f" "$@" simple | flat; }
eq 'console: current data' "$(plain live)" 'Same as usual'
eq 'console: data of an hour ago' "$(plain old)" 'No reading right now'
eq 'console: simulated data' "$(plain sim)" "$P Same as usual"
eq 'a replay of real data is never shown as current' "$(plain old -c "seek $((now - 3350))")" 'No reading right now'
plain sim -c 'write saved' > /dev/null; grep -q '^set plain on' saved && good 'a saved session keeps the plain screen' || bad saved
for q in q '\^c'; do
	./pty 60x6 want:'Same as usual' send:' ' send:'?' send:s send:"${esc}[A" send:/ wait:500 screen send:"$q" exit:3000 state -- "$R" ui -D learn=600 -D 'in=!cat sim; sleep 60' simple > p.out 2>&1 || :
	eq "other keys do nothing, $q leaves" "$(flat p.out)" "$P Same as usual exit 0 $rest"
done
./pty 60x6 want:'Same as usual' want:'No reading right now' screen send:q exit:3000 -- "$R" ui -D learn=600 -D stale=3 -D 'in=!cat sim; sleep 60' simple > p.out 2>&1 || :
eq 'a source falls silent' "$(flat p.out)" "$P No reading right now exit 0"
mk '10:700' live $(($(date +%s) - 700)) > live
./pty 60x6 want:'Same as usual' want:'No reading right now' send:q exit:3000 screen -- "$R" ui -D learn=600 -D stale=5 -D 'in=!cat live; echo unplugged >&2; exit 1' simple > p.out 2>&1 || :
flat p.out | grep -q 'source in failed.*unplugged' && good 'a source fails: no reading, and the reason after leaving' || bad "failed source: $(flat p.out)"
./pty 60x6 want:'Same as usual' sh:'pkill -9 -f "^radscope [v]iew simple"' want:'No reading right now' want:'Same as usual' send:q exit:3000 -- "$R" ui -D learn=600 -D 'in=!cat sim; sleep 60' simple > p.out 2>&1 &&
	good 'a killed view: no reading until it is back' || bad "killed view: $(flat p.out)"
NO_COLOR=1 ./pty 80x24 want:'▓▓' raw:raw.mono 'size:81x24' wait:500 send:q exit:3000 -- "$R" ui -D learn=600 -D 'in=!cat sim; sleep 60' simple > p.out 2>&1 || :
grep -q '▓▓' raw.mono && ! grep -q "$esc\[[0-9;]*[34][0-9][;m]" raw.mono && good 'NO_COLOR: shades instead of colours' || bad NO_COLOR
(TERM=linux LC_ALL=C; export TERM LC_ALL; ./pty 80x24 want:'Same as usual' screen send:q exit:3000 -- "$R" ui -D learn=600 -D 'in=!cat sim; sleep 60' simple) > p.out 2>&1 || :
! LC_ALL=C grep -q '[^ -~]' p.out && grep -q '<<' p.out && good 'C locale: ASCII only' || bad 'C locale'
./pty 60x6 want:'Learning what' wait:6000 want:'Same as usual' wait:6000 want:'Higher than' wait:6000 want:'Much higher' wait:6000 want:'Same as usual' wait:6000 want:'Lower than' \
	wait:6000 want:'No reading right now' wait:6000 want:'Same as usual' send:q exit:3000 -- "$R" ui simple-demo > p.out 2>&1 && good 'the demo passes through every state' || bad "demo: $(flat p.out)"
./pty 60x6 want:"$P" want:'Same as usual' send:q exit:3000 -- "$R" ui simple > p.out 2>&1 && good 'without arguments: practice' || bad "default: $(flat p.out)"

mkdir h; rm -f tty0; (sleep 3; exec "$R" emu -i "FNIRSI GC-03" -l tty0 -T 34) & em=$!
HOME=$PWD/h ./pty 60x6 want:"No reading right now" want:"Learning what" wait:2000 screen send:q exit:4000 -- "$R" ui -D "tty=$PWD/tty0" simple-counter > p.out 2>&1 || :
eq "simple-counter: a counter plugged in later, real data without the word practice" "$(flat p.out)" "Learning what is usual here exit 0"
eq "only GET requests reach it" "$(awk -F"\t" "\$3 == \"raw\" && \$7 != \"\" && \$7 !~ /^GET /" h/radscope-data/*.tsv | wc -l | tr -d " ") $([ "$(grep -c "GET tubePulseCount" h/radscope-data/*.tsv)" -gt 0 ] && printf some)" "0 some"
wait $em || :
{ "$R" src fake -T 3000; sleep 3; } | "$R" serve -b 16 s.sock & sv=$!
waitfor s.sock; sleep 1; "$R" sub s.sock > o || :; wait $sv || :
eq 'a socket still says that its data are simulated when its history is full' "$(head -1 o | cut -f3,5) $(grep -c '	session	' o)" 'session	sim 1'
eq 'nothing is left running' "$(pgrep -fc '^radscope [v]iew simple' || :)" 0
done_
