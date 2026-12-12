# Copyright (C) 2026 Ivan Gaydardzhiev
# SPDX-License-Identifier: GPL-3.0-only

set -eu
. "$here/lib.sh"
ck() { s=$1; x=0; while [ -n "$s" ]; do c=${s%"${s#?}"}; s=${s#?}; x=$((x ^ $(printf '%d' "'$c"))); done; printf '$%s*%02X\r\n' "$1" $x; }
fx() { awk -F'\t' '$3 == "fix"' "$1"; }
printf '$GPRMC,123519,A,4807.038,N,01131.000,E,022.4,084.4,230394,003.1,W*6A\r\n$GPGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,*47\r\n' > ref
"$R" src gps ref > o
eq 'published example sentences' "$(fx o)" "764426119.000	gps	fix	48.1173000	11.5166667	545.4	8	0.9	1	gps"
eq 'time agrees with date(1)' "$(date -u -d '1994-03-23 12:35:19' +%s)" 764426119
eq 'raw sentences are kept' "$(awk -F'\t' '$3 == "raw"' o | wc -l | tr -d ' ')" 2
eq 'checksum helper agrees with the published value' "$(ck 'GPGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,' | tr -d '\r')" '$GPGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,*47'
sed 's/545\.4/645.4/' ref > wrong; "$R" src gps wrong > o
eq 'a wrong checksum gives no fix' "$(fx o | wc -l | tr -d ' ')" 0
grep -q '	bad	' o && good 'but a bad record' || bad 'no bad record'
tr -d '*' < ref | sed 's/6A//; s/47\r/\r/' > nock; "$R" src gps nock > o; eq 'a missing checksum gives no fix' "$(fx o | wc -l | tr -d ' ')" 0
{ ck 'GPRMC,235958,A,3351.5,S,15112.6,E,0,0,311223,,'; ck 'GNGGA,235958,3351.5,S,15112.6,E,2,11,0.8,12.0,M,,M,,'; ck 'GNGGA,235959.50,3351.5,S,15112.6,E,2,11,,12.0,M,,M,,'; ck 'GNGSA,A,3,1,2,3,,,,,,,,,,2.5,1.7,1.9'; ck 'GNGGA,000000.25,3351.5,S,15112.6,E,2,11,,,M,,M,,'; ck 'GNGGA,000001,,,,,0,00,,,M,,M,,'; ck 'GNRMC,000002,V,,,,,,,010124,,'; ck 'GNGGA,000003,9100.0,N,15112.6,E,1,5,1,1,M,,M,,'; } > mid
"$R" src gps mid > o; fx o > f
eq 'southern latitude, multi-constellation talker' "$(sed -n 1p f | cut -f 1,4,5)" '1704067198.000	-33.8583333	151.2100000'
eq 'fractional seconds' "$(sed -n 2p f | cut -f 1)" 1704067199.500
eq 'midnight before the next RMC; HDOP from GSA; no altitude' "$(sed -n 3p f | cut -f 1,6,8)" '1704067200.250	-	1.7'
eq 'no fix is unknown, not zero' "$(sed -n 4p f | cut -f 4-6)" '-	-	-'
eq 'impossible latitude is unknown' "$(sed -n 5p f | cut -f 4,5)" '-	-'
"$R" src gps mid | "$R" merge - > m; sort -s -n -k 1,1 -t "$(printf '\t')" o | cmp -s - o && good 'sorted by time' || bad 'order'
{ head -c 100000 /dev/urandom; cat mid; head -c 30 ref; } > junk; c=0; "$R" src gps junk > o 2>/dev/null || c=$?; between 'garbage survives' $c 0 1
eq 'and the valid sentences in it are found' "$(fx o | awk -F'\t' '$4 != "-"' | wc -l | tr -d ' ')" 3
command -v socat > /dev/null && {
	socat pty,raw,echo=0,link=ga pty,raw,echo=0,link=gb & so=$!; waitfor gb
	"$R" src gps -P none ga > live & gp=$!; sleep 0.5; t0=$(date +%s); cat ref > gb; sleep 0.7; printf '$GPGGA,1' > gb; sleep 0.2; kill $gp; wait $gp || :; kill $so; wait $so 2>/dev/null || :
	eq 'serial line: one fix, stamped by the host clock' "$(fx live | cut -f 4,10)" '48.1173000	host'
	between 'with host time' "$(fx live | cut -f 1)" $((t0 - 1)) $((t0 + 2))
	printf '%s.500000000#42\n' "$(date +%s)" > pps
	socat pty,raw,echo=0,link=ga pty,raw,echo=0,link=gb & so=$!; waitfor gb
	"$R" src gps -P pps ga > live & gp=$!; sleep 0.5
	d=$(date -u +%d%m%y); h=$(date -u +%H%M%S); printf '%s.000400000#43\n' "$(date +%s)" > pps
	{ ck "GPRMC,$h,A,4807.038,N,01131.000,E,0,0,$d,,"; ck "GPGGA,$h,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,"; } > gb; sleep 0.7; kill $gp; wait $gp || :; kill $so; wait $so 2>/dev/null || :
	eq 'a simulated PPS file is named as the clock' "$(fx live | cut -f 10)" pps
} || skipped 'serial GPS: no socat'

cat > t.gpx <<'E'
<?xml version="1.0"?><gpx version="1.1"><metadata><time>2020-01-01T00:00:00Z</time></metadata><wpt lat="1" lon="2"><time>2020-01-01T00:00:00Z</time></wpt>
<trk><name>a &lt;trkpt lat="9" lon="9"&gt;</name><trkseg>
<trkpt lon="11.5" lat="48.1"><ele>500.5</ele><time>2023-11-14T22:13:20Z</time><sat>7</sat><hdop>1.2</hdop></trkpt>
<!-- <trkpt lat="3" lon="3"><time>2023-11-14T22:13:21Z</time></trkpt> -->
<trkpt lat='48.2' lon='11.6'><time>2023-11-15T00:13:21.250+02:00</time></trkpt>
<trkpt lat="48.3" lon="11.7"></trkpt>
<trkpt lat="148.3" lon="11.7"><time>2023-11-14T22:13:23Z</time></trkpt>
</trkseg></trk></gpx>
E
"$R" src gpx t.gpx > o 2>e; fx o > f
eq 'GPX: attribute order, elevation, extras' "$(sed -n 1p f | cut -f 1,4-8)" '1700000000.000	48.1000000	11.5000000	500.5	7	1.2'
eq 'GPX: time zone, fraction, single quotes' "$(sed -n 2p f | cut -f 1,4,5)" '1700000001.250	48.2000000	11.6000000'
eq 'GPX: comments, waypoints, untimed and impossible points give no position' "$(awk -F'\t' '$4 != "-"' f | wc -l | tr -d ' ')" 2
"$R" src gpx -o 3600 t.gpx | fx /dev/stdin | sed -n 1p | cut -f 1 > o; eq 'GPX: clock offset' "$(cat o)" 1700003600.000
k=0; n=$(wc -c < t.gpx); while [ $k -lt $n ]; do head -c $k t.gpx > tr.gpx; c=0; timeout 5 "$R" src gpx tr.gpx > /dev/null 2>&1 || c=$?; [ $c -le 1 ] || { bad "GPX truncated at $k: exit $c"; break; }; k=$((k + 37)); done; good 'GPX truncated at every 37th byte'
"$R" src gpx junk > /dev/null 2>&1 && c=0 || c=$?; between 'GPX garbage' $c 0 1

printf 'epoch user cpu\n1700000000 root 5\n1700000001 bin 7\nnoise line here\n1700000002 root 9\n' > log
b() { awk -F'\t' -v OFS='\t' '$3 != "session"' ; }
"$R" src cmd -k ps -t 1 -L '^epoch' -g '^[0-9]' -c 2,3 -- cat log | b > o
eq 'cmd: time field, filter, columns' "$(awk -F'\t' '$3 == "ps"' o | tr '\n' '|')" '1700000000.000	cmd	ps	root	5|1700000001.000	cmd	ps	bin	7|1700000002.000	cmd	ps	root	9|'
awk -F'\t' '$3 == "label"' o | grep -q 'user,cpu$' && good 'cmd: labels from a header, reduced to the columns' || bad "cmd labels: $(grep label o)"
"$R" src cmd -k ps -t 1 -L '^epoch' -g '^[0-9]' -c 2,3 -- cat log | "$R" run -e 'key == "ps" && @user == "root" { print($cpu); }' > o; eq 'cmd: labels reach the language' "$(tr '\n' ' ' < o)" '5 9 '
"$R" src cmd -t 1 -v noise -e 's/root/admin/' -s ' ' -o saved -- cat log | b > o
eq 'cmd: replacement' "$(grep -c admin o)" 2; same 'cmd: -o keeps the untouched output' log saved
printf 'T 2023-11-14T22:13:20Z\na 1\nb 2\nT 2023-11-14T22:14:20Z\na 3\n' > hdr
"$R" src cmd -T '^T' -t 2 -- cat hdr | b > o; eq 'cmd: a time line applies to what follows' "$(awk -F'\t' '$4 == "a" { printf "%s ", $1 }' o)" '1700000000.000 1700000060.000 '
"$R" src cmd -r 0.2 -N 3 -k n -- sh -c 'printf "x 1\n"' | b > o; eq 'cmd: repeated' "$(awk -F'\t' '$3 == "n"' o | wc -l | tr -d ' ')" 3
between 'cmd: at its period' "$(awk -F'\t' '$3 == "n" { if (!a) a = $1; b = $1 } END { printf "%.2f", b - a }' o)" 0.35 0.6
"$R" src cmd -- sh -c 'head -c 100000 /dev/urandom' > o 2>/dev/null || :; "$R" replay -s 0 o > o2 2>/dev/null; same 'cmd: binary output becomes valid records' o o2
"$R" src cmd -- sh -c 'printf "x\n"; exit 3' > o 2>&1 && c=0 || c=$?; [ $c != 0 ] || grep -q 'exit\|diag' o && good 'cmd: failure of the command is reported' || bad 'cmd: silent failure'
rc "a rate of zero for ever ends in time" 0 timeout 10 "$R" src fake -T 20000 -s 7200:0
eq "and its intervals are zero, not missing" "$("$R" src fake -T 20000 -s 7200:0 | awk -F"\t" "\$3 == \"dpc\" && \$1 > 1700007200 { n++; s += \$4 } END { print n, s }")" "12800 0"
done_
