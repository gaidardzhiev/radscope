# Maps

Two things are kept apart: measurements (`fix`, `cell` records) and basemaps (`.rmap`
files). Neither changes the other.

## Earth

A sphere of radius R = 6371008.8 m. Compared with the ellipsoid distances are off by up to
about 0.6 %, which is nothing against the errors of position here, and all parts agree:
`gdist` is the haversine formula on that sphere and the cells are laid out on it.

## Cells

A cell size s in metres defines rows `row = floor(lat * pi/180 * R / s)` of equal height.
Within a row the circle of latitude through its middle is divided into
`nc = max(1, round(2 pi R cos(mid) / s))` equal columns, `col = floor((lon + 180) / 360 * nc)`.
So all cells of a size have the same height and, away from the poles, nearly the same width
and area, none crosses the antimeridian, and nothing depends on window, zoom or data.

## From counts to cells: `radscope cells`

A `dpc` record covers the interval from `time - us` to `time`. Nobody knows when in it the
pulses came. The interval is therefore given to one cell as a whole, or to none:

1. Positions inside the interval are interpolated linearly on the sphere's degrees between
   neighbouring fixes not more than `-G` seconds apart (default 5). If any part of the
   interval has no such pair, reason `nofix`.
2. If the positions at start, end and at each fix between are further than s/2 from the one
   at the middle, the detector crossed too much ground: reason `moved`.
3. If the position uncertainty, `2 * u * HDOP` with u from `-u` (default 5 m, an assumption,
   not a property of a receiver), is larger than s/2: reason `gps`. If HDOP is missing, 2 is
   assumed.
4. Otherwise pulses and time go to the cell of the position at the middle.

Counts given to no cell are added up in `unloc` records with the reason, so that cells and
`unloc` together always equal the input. A finer grid than speed, interval and receiver
allow thus produces `unloc` counts and not false detail.

A cell holds pulses, time, and the same per UTC day for the last 16 days visited. From these:

- rate with the exact Poisson interval,
- `verdict` against the background as in `stat`. It comes from `-b n:secs`, measured
  separately, which is the better way, or is learned from the drive itself (`-L`),
- `confirmed` if the data of at least two different days are `elevated` each by themselves,
- a gamma-Poisson estimate: the prior is a gamma distribution with mean equal to the
  background and shape `-p` (default 1, i.e. worth one pulse), the result its posterior mean
  and central interval. It is steadier than n/t in cells with few pulses because it is pulled
  towards the background, and for the same reason it must not be used to decide whether a cell
  is elevated; the verdict does not use it.

With m cells at background and error probability a, about m*a of them will be `elevated` by
chance. `confirmed` requires it twice.

Cells never visited do not exist. There is no interpolation between cells.

Limits: 65536 cells; counts beyond go to `unloc` with reason `full`.

## Projections

With latitude p, longitude l, centre (p0, l0), in radians:

| name | x | y | use |
|---|---|---|---|
| `equi` | R (l - l0) | R p | the world; distances true along meridians and the equator |
| `merc` | R (l - l0) | R ln tan(pi/4 + p/2), \|p\| <= 85.0511 deg | comparison with web maps; scale grows as 1/cos p |
| `local` | R c sin(l-l0) cos p / sin c | R c (cos p0 sin p - sin p0 cos p cos(l-l0)) / sin c | surveys; c is the angular distance from the centre |

`local` is the azimuthal equidistant projection. Distance and direction from the centre are
exact. Across it the scale error at distance d is (d/R)^2/6: 4e-7 at 10 km, 0.1 % at 500 km.
In `equi` and `merc` a projected metre is cos p metres on the ground from east to west; the scale bar takes this into account and holds at the centre. Seen from the whole world, polygons near the antipode of the centre of `local` are distorted.

Longitudes are unwrapped: where consecutive points of a line differ by more than 180 degrees
it is taken to cross the antimeridian, and cylindrical maps draw every copy that is visible.
Coordinates outside +-90 or +-180 degrees, or not numbers, are rejected and counted.

## Drawing

Features whose bounds meet the visible rectangle of longitudes and latitudes are found
through the index, decoded, polygons clipped against that rectangle (Sutherland-Hodgman),
projected, and drawn through the framebuffer of `doc/view.md`. The level of detail is the
coarsest whose tolerance is below one pixel. Labels are placed in order of rank, each only
where it covers no other.

## View options (`-o name=value`)

| option | meaning |
|---|---|
| `map=file` | basemap, default `world.rmap` for `map`, none for `grid`; repeatable; `map=none` |
| `proj=equi, merc, local` | default `local` for `grid`; for `map`, `local` if the window is narrower than 2000 km, otherwise `equi` |
| `center=lat,lon`, `span=km` | position and width of the window; default: fit to the data |
| `follow` | keep the newest position in the middle |
| `graticule` | coordinate grid |
| `layer=` | `verdict`, `rate`, `gp`, `time`, `unc` (relative width of the interval), `days`, `dose`, `none` for cells |
| `track=` | `1` (default), `0`, `alt` (coloured by altitude) |
| `sens=` | CPM per uSv/h for `layer=dose`, else taken from the stream; without either the layer says unavailable |
| `labels=0` | no names |

Other records are drawn as points with `-k`, `-f lat,lon[,value]`, `-g label`.

Keys: `h j k l` pan, `+ -` zoom, `0` fit to data, `f` follow, `g` graticule, `p` next
projection, `v` next layer, `m` crosshair (then `h j k l` move it), `t` set the linked time
cursor to the passage nearest to the crosshair, `n` names. `/lat,lon` in the console
centres the map there.

## `.rmap`

Little-endian. Offsets count from the beginning of the file.

	"RMAP"  u16 version = 1  u16 number of levels
	i32 west, south, east, north          1e-7 degrees
	u32 offset of strings, u32 length     NUL-terminated; the first three are
	                                      source, licence, attribution
	per level, 32 bytes:
	    u32 tolerance, u32 quantum        1e-7 degrees
	    u32 features, u32 offset of feature table
	    u16 nx, u16 ny                    index cells over the bounds
	    u32 offset of index               nx*ny+1 u32 starts, then feature numbers
	    u32 number of feature numbers in the index, u32 zero
	feature, 32 bytes:
	    u8 class, u8 rank, u8 kind (0 point, 1 line, 2 polygon), u8 zero
	    u32 label, offset into strings or 0xffffffff
	    i32 west, south, east, north
	    u32 offset of geometry, u32 length in bytes
	geometry: varint parts; per part varint points, then for each point the
	    difference to the previous one (first: to zero) in quanta, longitude
	    then latitude, as zigzag varints

Classes: land, lake, river, coast, border, road, rail, building, place, other.
Parts of a polygon are rings, filled by the even-odd rule. Simplification is
Douglas-Peucker; polygons and lines smaller than the tolerance vanish from that level.
A loader must check every offset; radscope does, and it is tested with damaged files.

	radscope geo build -o x.rmap [-S source] [-L licence] [-A attribution] class=file.geojson ... osm=file.osm
	radscope geo info x.rmap
	radscope geo dump x.rmap          as GeoJSON

`osm=` reads OpenStreetMap XML (nodes and ways; multipolygon relations are counted and
skipped) as offered by Geofabrik and others. OpenStreetMap data are under the ODbL: keep the
attribution, which is set automatically. radscope downloads nothing.

## `share/world.rmap`

Built from Natural Earth, public domain; `share/make.sh` is the recipe and
`radscope geo info` prints the provenance.

## Privacy

Nothing is sent anywhere. `export geojson` writes a file for which the user decides:

| option | effect |
|---|---|
| `-m metres` | merge into cells of this larger size. Pulses and times are added, so the result is a valid coarser measurement, not a blurred one |
| `-d n` | decimals of coordinates, default 6 |
| `-T` | no times and no number of days |
| `-x lat,lon,m` | leave out cells that come closer than m to this point; repeatable |
| `-t` | include the track; never by default |

A hole in a map has a centre. Whoever excludes a home should not put the circle's centre on
it.

`contrib/map.html` reads such a file in the browser. It loads OpenStreetMap tiles only after
a click, because requesting tiles tells the tile server which area is being looked at.
Rendering, choosing a cell and the missing-network case were checked in Chromium; the tiles
themselves were not requested. OpenStreetMap requires a Referer header, which browsers do
not send for pages opened as `file:`; if tiles are refused, serve the directory through any
local web server.

## Limitations

Position errors are treated as independent of each other and of HDOP's optimism. Shielding by
the vehicle, height above ground and orientation are not modelled. A cell's rate belongs to
the path driven through it, not to its area.
