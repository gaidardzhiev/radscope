#!/bin/sh
# Copyright (C) 2026 Ivan Gaydardzhiev
# SPDX-License-Identifier: GPL-3.0-only

set -eu
here=$(cd "$(dirname "$0")" && pwd)
R=${R:-$here/../radscope}
R=$(cd "$(dirname "$R")" && pwd)/$(basename "$R")
export R here
top=$(mktemp -d "${TMPDIR:-/tmp}/radscope-test.XXXXXX")
trap 'rm -rf "$top"' EXIT INT TERM
code=0
set -- ${*:-$(ls "$here"/t_*.sh | sed 's/.*t_//; s/\.sh$//')}
for t in "$@"; do
	mkdir -p "$top/$t"
	T=$top/$t
	export T
	(cd "$T" && suite=$t && export suite && sh "$here/t_$t.sh") || code=3
done
case $code in
0) printf 'all suites passed\n' ;;
*) printf 'some tests FAILED\n' ;;
esac
exit $code
