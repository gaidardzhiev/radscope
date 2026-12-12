#!/bin/sh
# Copyright (C) 2026 Ivan Gaydardzhiev
# SPDX-License-Identifier: GPL-3.0-only

set -eu
[ $# -eq 1 ] || { printf 'usage: share/make.sh <directory with the Natural Earth GeoJSON files>\nfetch them from https://github.com/nvkelso/natural-earth-vector, directory geojson\n' >&2; exit 2; }
d=$1
s=$(dirname "$0")
(cd "$d" && sha256sum -c -) < "$s/world.sha256" >&2 || { printf 'the files differ from those used for the distributed map\n' >&2; exit 1; }
"$s/../radscope" geo build -o "$s/world.rmap" -t 0,0.05,0.25 -S 'Natural Earth 1:50m, 5.2.0-pre' -L 'public domain' -A 'Natural Earth' \
	land="$d/ne_50m_land.geojson" lake="$d/ne_50m_lakes.geojson" river="$d/ne_50m_rivers_lake_centerlines.geojson" \
	coast="$d/ne_50m_coastline.geojson" border="$d/ne_50m_admin_0_boundary_lines_land.geojson" place="$d/ne_50m_populated_places_simple.geojson"
