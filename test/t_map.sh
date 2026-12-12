# Copyright (C) 2026 Ivan Gaydardzhiev
# SPDX-License-Identifier: GPL-3.0-only

set -eu
. "$here/lib.sh"
W=$here/../share/world.rmap
pi='atan2(0, -1)'
"$R" geo proj merc 0,0 48.2082,16.3738 > p
near 'Web Mercator x against the formula' "$(cut -f1 p)" "$(awk "BEGIN { printf \"%.4f\", 6371008.8 * 16.3738 * $pi / 180 }")" 0.001
near 'Web Mercator y against asinh(tan)' "$(cut -f2 p)" "$(awk "BEGIN { p = 48.2082 * $pi / 180; t = sin(p) / cos(p); printf \"%.4f\", 6371008.8 * log(t + sqrt(t * t + 1)) }")" 0.001
for p in equi merc local; do for q in 0,0 48.2,16.4 -77.8,166.7 64.1,-179.99; do for a in 48.2,16.5 -60.5,170.25 80.1,-179.5 0.0001,0.0001; do
	"$R" geo proj $p $q $a | awk -F'\t' -v a=$a '{ split(a, c, ","); d = $4 - c[2]; while (d > 180) d -= 360; while (d < -180) d += 360; e = $3 - c[1]; exit !(d * d < 1e-14 && e * e < 1e-14) }' || printf '%s %s %s\n' $p $q $a
done; done; done > inv
eq '48 projections invert to better than 1e-7 degrees' "$(wc -l < inv)" 0
"$R" geo proj local 59.3,18 59.4,18.3 > p
near 'local: distance from the centre is the great circle' "$(awk '{ printf "%.3f", sqrt($1 * $1 + $2 * $2) }' p)" \
	"$(awk "BEGIN { r = $pi / 180; a = sin(0.05 * r)^2 + cos(59.3 * r) * cos(59.4 * r) * sin(0.15 * r)^2; printf \"%.3f\", 2 * 6371008.8 * atan2(sqrt(a), sqrt(1 - a)) }")" 0.01
rc 'local: the antipode is refused' 1 "$R" geo proj local 10,20 -10,-160

"$R" src fake -S 3 -T 1200 -b 30 -w '59.3000,18.0000;59.3000,18.0400;59.3060,18.0400;59.3060,18.0000:4' -z 59.3000,18.0200,1500,60 > d
"$R" cells -b 30000:60000 < d > c
sum='{ k = $4 " " $5 } $3 == "cell" { a[k] = $9; b[k] = $10 } $3 == "unloc" { a["u" $6] = $4; b["u" $6] = $5 } END { for (k in a) { n += a[k]; u += b[k] } printf "%d %.0f\n", n, u }'
eq 'drive: cells and unloc add up to the input' "$(awk -F'\t' "$sum" c)" "$(awk -F'\t' '$3 == "dpc" { n += $4; u += $5 } END { printf "%d %.0f", n, u }' d)"
dist="function dist(la, lo) { return sqrt(((la - 59.3) * 111195)^2 + ((lo - 18.02) * 111195 * cos(59.3 * $pi / 180))^2) }"
last='$3 == "cell" { k = $4 " " $5; la[k] = $6; lo[k] = $7; v[k] = $18; n[k] = $9; us[k] = $10 }'
eq 'drive: each cell within 100 m of the source with 10 s or more is elevated' "$(awk -F'\t' "$dist $last END { for (k in v) if (dist(la[k], lo[k]) < 100 && us[k] >= 1e7 && v[k] != \"elevated\") x++; print x + 0 }" c)" 0
between 'drive: and there are some' "$(awk -F'\t' "$dist $last END { for (k in v) if (dist(la[k], lo[k]) < 100 && v[k] == \"elevated\") x++; print x + 0 }" c)" 3 6
between 'drive: elevated further than 900 m away' "$(awk -F'\t' "$dist $last END { for (k in v) if (dist(la[k], lo[k]) > 900 && v[k] == \"elevated\") x++; print x + 0 }" c)" 0 2
between 'drive: passed in seconds at background, cells are insufficient' "$(awk -F'\t' "$dist $last END { for (k in v) if (dist(la[k], lo[k]) > 900) { t++; x += v[k] == \"insufficient\" } printf \"%.3f\", x / t }" c)" 0.95 1
"$R" src fake -S 4 -T 7200 -b 30 -w '59.3,18;59.3,18.00001:0.0001' | "$R" cells -b 30000:60000 > s
eq 'standing for two hours at background: background' "$(awk -F'\t' '$3 == "cell" { v = $18 } END { print v }' s)" background
for k in 1 2; do "$R" src fake -S $k -T 400 -t $((1700000000 + k * 86400)) -b 30 -w '-17,179.99;-17,-179.99:5' -z -17,180,2500,60; done > am
"$R" cells -b 30000:60000 < am > amc
between 'second day: cells become confirmed' "$(awk -F'\t' "$last END { for (k in v) x += v[k] == \"confirmed\"; print x + 0 }" amc)" 5 40
eq 'never after a single day' "$(awk -F'\t' '$3 == "cell" && $18 == "confirmed" && $11 < 2' amc | wc -l)" 0
eq 'antimeridian: both sides have cells and nothing is lost' "$(awk -F'\t' '$3 == "cell" { if ($7 > 0) e = 1; else w = 1 } END { print e + w }' amc) $(awk -F'\t' "$sum" amc)" "2 $(awk -F'\t' '$3 == "dpc" { n += $4; u += $5 } END { printf "%d %.0f", n, u }' am)"
"$R" src fake -S 5 -T 300 -w '59.3,18;59.4,18:30' | "$R" cells -s 25 > f
eq 'too fast for the cell: all moved' "$(awk -F'\t' '$3 == "cell" { c = 1 } $3 == "unloc" && $6 == "moved" { m = 1 } END { print c + 0, m + 0 }' f)" '0 1'
"$R" src fake -S 5 -T 300 -w '59.3,18;59.4,18:2' -x 100:60 | "$R" cells > f
between 'no fix: not placed' "$(awk -F'\t' '$3 == "unloc" && $6 == "nofix" { u = $5 } END { print u / 1e6 }' f)" 60 64
"$R" src fake -S 5 -T 300 -w '59.3,18;59.4,18:2' | "$R" cells -u 50 > f
eq 'poor GPS: not placed' "$(awk -F'\t' '$3 == "cell" { c++ } END { print c + 0 }' f)" 0
"$R" run "$here/../prog/grid.rad" < d | awk -F'\t' '$3 == "gcell" { print $4, $5, $9, $10 }' | sort > g1
awk -F'\t' "$last END { for (k in v) print k, n[k], us[k] }" c | sort > g2
between 'prog/grid.rad and cells: lines that differ' "$(comm -3 g1 g2 | wc -l)" 0 4

"$R" export geojson < c > e.json
ok 'GeoJSON is accepted by the importer' "$R" geo build -o e.rmap other=e.json
eq 'one feature per cell' "$("$R" geo info e.rmap | awk -F'\t' '$1 == "level" { split($4, a, " "); print a[1]; exit }')" "$(awk -F'\t' "$last END { for (k in v) x++; print x }" c)"
"$R" export geojson -T < c > t.json
eq 'export -T has no time and no days' "$(grep -c 'updated\|days\|17000' t.json || :)" 0
eq 'the track is not exported unless asked for' "$(cat d c | "$R" export geojson | grep -c track || :)" 0
eq 'and is with -t' "$(cat d c | "$R" export geojson -t | grep -c track)" 1
cat d c | "$R" export geojson -t -x 59.3,18.02,300 2>/dev/null > x.json
eq 'export -x: no coordinate inside the circle' "$(grep -o '\[[0-9.-]*,[0-9.-]*\]' x.json | tr -d '[]' | awk -F, "$dist dist(\$2, \$1) < 299" | wc -l)" 0
cat c | "$R" export geojson -m 400 -x 59.3,18.02,300 2>/dev/null > x.json
eq 'nor after merging' "$(grep -o '\[[0-9.-]*,[0-9.-]*\]' x.json | tr -d '[]' | awk -F, "$dist dist(\$2, \$1) < 299" | wc -l)" 0
"$R" export geojson -m 500 -b 30000:60000 < c > m.json
eq 'merging keeps pulses' "$(grep -o '"pulses":[0-9]*' m.json | awk -F: '{ n += $2 } END { print n }')" "$(awk -F'\t' "$last END { for (k in v) x += n[k]; print x }" c)"

printf '{"type":"Feature","properties":{"name":"A \\"q\\" \\u00fc"},"geometry":{"type":"Polygon","coordinates":[[[170,10],[-170,10],[-170,20],[170,20],[170,10]],[[175,12],[178,12],[178,15],[175,12]]]}}' > p.json
"$R" geo build -o p.rmap land=p.json 2>/dev/null
"$R" geo info p.rmap | grep -q '^bounds	170.0000000,10.0000000,190' && good 'a polygon across the antimeridian stays 20 degrees wide' || bad 'antimeridian polygon'
"$R" geo dump p.rmap | grep -q '"name":"A \\"q\\" ü"' && good 'names survive' || bad 'names'
"$R" geo dump p.rmap > q.json; "$R" geo build -o q.rmap land=q.json 2>/dev/null; "$R" geo dump q.rmap > q2.json
same 'dump and build are inverse' q.json q2.json
printf '{"type":"LineString","coordinates":[[0,0],[500,1],[1,95],[2,2]]}' > i.json
"$R" geo build -o i.rmap road=i.json 2> err; grep -q '2 invalid positions' err && good 'invalid coordinates are rejected and counted' || bad "invalid coordinates: $(cat err)"
for j in '' '{' '[1,2' '{"type":"Feature"' '{"type":"Polygon","coordinates":[[[1,2],[3' '{"a":"\u12' 'null' '{"type":"FeatureCollection","features":[{}]}' "$(printf '%0500d' 0 | tr 0 '[')"; do
	printf '%s' "$j" > b.json; r=0; "$R" geo build -o b.rmap land=b.json > /dev/null 2>&1 || r=$?; [ $r = 1 ] || printf '%s: %s\n' "$r" "$j"; done > r
eq '9 broken inputs fail cleanly' "$(cat r)" ''
cat > o.osm <<'E'
<?xml version="1.0"?><osm version="0.6"><!-- <node id="9" lat="1" lon="1"/> -->
<node id="3" lat="48.21" lon="16.37"/><node id="1" lat="48.20" lon="16.36"/><node id="2" lat="48.20" lon="16.38"/>
<node id="7" lat="48.205" lon="16.37"><tag k="place" v="village"/><tag k="name" v="B &amp; C"/></node>
<way id="10"><nd ref="1"/><nd ref="2"/><nd ref="3"/><tag k="highway" v="primary"/><tag k="name" v="Ring"/></way>
<way id="11"><nd ref="1"/><nd ref="2"/><nd ref="3"/><nd ref="1"/><tag k="building" v="yes"/></way>
<way id="12"><nd ref="1"/><nd ref="99"/><tag k="highway" v="path"/></way><relation id="5"/></osm>
E
"$R" geo build -o o.rmap osm=o.osm 2> err
eq 'OpenStreetMap: classes' "$("$R" geo info o.rmap | awk -F'\t' '$1 == "level" { print $7, $8, $9; exit }')" 'road 1 building 1 place 1'
"$R" geo info o.rmap | grep -q 'OpenStreetMap contributors' && good 'and the attribution is set' || bad 'attribution'
"$R" view map -m ascii -s 60x15 -o map=o.rmap -o center=48.205,16.37 -o span=3 --dump < /dev/null > o.txt
grep -q 'B & C' o.txt && grep -q 'OpenStreetMap' o.txt && good 'drawn with name and attribution' || bad 'OSM drawing'

n=$(wc -c < "$W"); i=0; : > r
while [ $i -lt 120 ]; do
	head -c 60000 p.rmap > z.rmap
	o=$(awk -v s=$i -v n="$(wc -c < p.rmap)" 'BEGIN { srand(s); print int(rand() * n) }')
	printf "\\$(awk -v s=$i 'BEGIN { srand(s + 1000); printf "%03o", int(rand() * 256) }')" | dd of=z.rmap bs=1 seek="$o" conv=notrunc 2>/dev/null
	[ $((i % 4)) = 0 ] && head -c "$o" p.rmap > z.rmap
	c=0; "$R" geo info z.rmap > /dev/null 2>&1 || c=$?; [ $c -le 1 ] || printf 'info %s %s\n' $i $c
	c=0; "$R" view map -s 40x12 -m ascii -o map=z.rmap --dump < /dev/null > /dev/null 2>&1 || c=$?; [ $c = 0 ] || printf 'view %s %s\n' $i $c
	i=$((i + 1))
done > r
eq '120 damaged maps: no crash' "$(head -3 r)" ''

gold() {
	g=$1; shift
	"$R" view "$@" --dump > "$g.out" 2>&1 || bad "$g: failed"
	[ -z "${GOLD:-}" ] || cp "$g.out" "$here/gold/$g.txt"
	same "golden $g" "$g.out" "$here/gold/$g.txt"
}
cat d c > dc; cat am amc > ac
gold mapworld map -m braille -s 110x34 -o map="$W" - < /dev/null
gold mapmerc map -m quad -s 80x24 -o map="$W" -o proj=merc - < /dev/null
gold maplocal map -m braille -s 100x30 -o map="$W" -o proj=local -o center=90,0 -o span=9000 -o graticule - < /dev/null
gold mapdate map -m ascii -s 90x20 -o map="$W" -o span=3000 ac
gold grid grid -m ascii -s 100x28 dc
gold gridrate grid -m ascii -s 100x28 -o layer=rate -o graticule dc
gold griddose grid -m ascii -s 60x12 -o layer=dose dc
printf '1.000\ta\tsite\t48.2\t16.4\t5\tVienna\n2.000\ta\tsite\t47.5\t19.05\t9\tBudapest\n' > pts
gold mappoints map -m ascii -s 80x20 -o map="$W" -k site -f 4,5,6 -g f7 pts
grep -q Vienna mappoints.out && grep -q Budapest mappoints.out && good "points carry their names" || bad "names of points"
"$R" view grid -s 60x12 -m ascii --dump < /dev/null | grep -q 'No positions' && good 'an empty grid says why' || bad 'empty grid'
grep -q unavailable griddose.out && good 'dose without sensitivity is unavailable' || bad 'dose layer'
done_
