# Copyright (C) 2026 Ivan Gaydardzhiev
# SPDX-License-Identifier: GPL-3.0-only

set -eu
. "$here/lib.sh"
D=$(cd "$here/.." && pwd)
"$R" help | sed -n 's/^  \([a-z]*\)  .*/\1/p' | grep -v '^help$' | sort > have
sed -n '/^## COMMANDS/,/^## RECORDS/s/^\([a-z][a-z]*\) .*/\1/p' "$D/readme.md" | sort -u > said
same 'README lists exactly the commands of the program' have said
while read -r c; do
	k=0; "$R" "$c" -h > o 2> e || k=$?
	[ $k = 0 ] && grep -q "^usage: radscope $c" o && [ ! -s e ] && good "$c -h" || bad "$c -h: exit $k"
done < said
for s in gc03 gps gpx cmd fake; do rc "src $s -h" 0 "$R" src $s -h; done
for f in $(grep -oh '`\(doc\|contrib\|prog\|layout\|share\|test\|firmware\)/[a-zA-Z0-9_./]*`' "$D/readme.md" "$D"/doc/*.md | tr -d '`' | sort -u); do
	[ -e "$D/$f" ] || printf '%s ' "$f"
done > missing
eq 'every file named in the documents exists' "$(cat missing)" ''
"$R" keys | cut -f1 | sort > have; sed -n '/^## Keys/,/^### Acq/s/^| \([a-z]*\) | .*/\1/p' "$D/doc/records.md" | grep -v '^key$' | sort > said
same 'record keys' have said
ls "$D"/src/*.c "$D"/src/*.h "$D"/test/*.c "$D"/firmware/*.c > cfiles
ls "$D"/build.sh "$D"/contrib/*.sh "$D"/test/*.sh "$D"/share/*.sh "$D"/firmware/*.sh > shfiles
ls "$D"/layout/* "$D"/prog/*.rad "$D"/contrib/map.html | cat cfiles shfiles - | sort > own
who='Copyright (C) 2026 Ivan Gaydardzhiev'
spdx='SPDX-License-Identifier: GPL-3.0-only'
printf '/*\n * %s\n * %s\n */\n\n' "$who" "$spdx" > hc
printf '# %s\n# %s\n\n' "$who" "$spdx" > hs
printf '<!-- %s\n%s -->\n\n' "$who" "$spdx" > hh
: > nohead
while read -r f; do
	case $f in
	*.c | *.h) n=0 h=hc ;;
	*/layout/* | */map.html) n=1 h=hs ;;
	*) case $(head -c 2 "$f") in '#!') n=1 ;; *) n=0 ;; esac; h=hs ;;
	esac
	case $f in */map.html) h=hh ;; esac
	tail -n +$((n + 1)) "$f" | head -n "$(wc -l < $h)" | cmp -s - $h || printf '%s\n' "${f#$D/}" >> nohead
done < own
eq 'every own C, shell, layout, program and HTML file starts with the licence header' "$(cat nohead)" ''
find "$D" -type f ! -path "$D/.git/*" ! -path "$D/out/*" ! -path "$D/radscope" | sort | comm -23 - own > other
eq 'no other file carries a licence header' "$(xargs grep -l -F "$spdx" < other | head -3)" ''
eq 'licence text is GPL-3.0' "$(head -1 "$D/COPYING")" '                    GNU GENERAL PUBLIC LICENSE'
eq 'no comments in C' "$(while read -r f; do tail -n +6 "$f" | grep -nE '(^|[^:"])//|/\*' | grep -v '"[^"]*\(//\|/\*\)' | sed "s|^|$f:|"; done < cfiles | head -3)" ''
eq 'no comments in shell' "$(while read -r f; do grep -vxF -e "# $who" -e "# $spdx" "$f" | grep -nE '^[[:space:]]*#[^!]' | sed "s|^|$f:|"; done < shfiles | head -3)" ''
done_
