# Views

A view is a process. It reads records, keeps a bounded number of samples, and draws
them when asked. What it draws is a function of the samples, the options, the cursor and
selection, and the size of the frame. It never draws on receipt of data, so the rate of
display has no influence on what is displayed, and it never writes records.

	radscope view <type> [options] [spec]
	radscope <type> [options] [spec]

`spec` is a file, a socket of `radscope serve`, `-` or `!command`; default standard
input.

## From records to samples

1. `-k key` keeps records of one key, `-F expr` those for which the expression is true.
2. `-f list` gives one to eight expressions separated by commas. The simple forms `f4`,
   `4`, `4-6` (a range) and value names such as `volts` need no program. In `-g` the same
   forms are taken as text, so `-g verdict` groups by the word. Anything else is an
   expression of the language (`doc/vm.md`), e.g. `$volts * 1000`. Transformations that
   need memory belong in a program before the view: `!radscope run p.rad < x`.
3. `-g expr` gives the group, a string or number: a series, a row, a bar, a rectangle.
4. `-e expr` gives the time of the event in seconds where that differs from the time of
   the record.
5. `-c` is an expression for the colour value, or `#rrggbb[,#rrggbb...]` per field.

Without `-f`, `-k` and `-F` each view uses a preset for counter data, listed by
`radscope view <type> -h`. Presets are nothing but values of these options; no view
other than `health` and `simple` knows a key by itself, apart from three which concern every kind of
data: `gap` (drawn as a hatched interval), `session` (whether the data are live or
simulated) and `label` (field names).

A value which is missing or not a number is missing in the picture: lines are
interrupted, cells stay empty. It is never drawn as zero.

At most `-N` samples (default 65536) are kept. When older ones have been discarded the
header says so.

## Time and bins

`-p secs` is the bin length. Bins are `[kp, (k+1)p)` in data time. They depend on the
data and on `-p` only, never on the width of the terminal; if there are more bins than
columns, several are drawn in one column. A record belongs to the bin of its time, which
for `dpc` is the end of its interval, as in `stat`.

`-w secs` is the visible period, 0 for everything kept.

With `-r scale` the first two fields are a count and its duration, and each bin shows
`scale * sum(first) / sum(second)` with the exact Poisson interval of confidence `-a`
(default 0.95). For `dpc`, scale 6e7 gives CPM. This is pooling: rates are never
averaged. Without `-r` a bin shows the mean of the values and the range from smallest to
largest, which is not a confidence interval and is labelled `range`.

## Types

| type | shows | needs |
|---|---|---|
| strip | lines over time with band and baseline | any number |
| area | the same, filled | any number |
| bar | bars over time, or totals per group with `-g` | any number |
| num | one rate or value in large digits, interval, verdict | any number |
| hist | distribution with prediction `-D poisson, exp, normal, none` | any number |
| scatter | second field against first | two numbers |
| density | the same as counts in `-n` by `-n` bins | two numbers |
| rain | events falling, by interval to the event before | event times |
| raster | events, one row per group or per period `-p` | event times |
| heat | value against time as counts, or group against time | any number |
| calendar | one row per UTC day, one column per `-p`, default an hour | any number |
| polar | value by phase of a period `-P` | any number |
| parallel | parallel coordinates | two to eight fields |
| treemap | nested rectangles, area by value, label by `-g` | numbers and groups |
| spectrum | power against frequency, averaged over segments | evenly binned numbers |
| waterfall | the same against time | evenly binned numbers |
| recur | recurrence of binned values | evenly binned numbers |
| corr | autocorrelation of binned values | evenly binned numbers |
| disp | index of dispersion against interval length | counts with durations |
| table | newest record per group | any record |
| raw | records as they are | any record |
| log | events in readable form | any record |
| health | sources: last seen, gaps, battery, polling | any record |
| canvas | `draw` records of a program | `draw` |
| simple | level against the usual one for people without training, `doc/ui.md` | `dpc` |
| grid, map | cells, track, basemap; see `doc/map.md` | `cell`, `fix` or positions |

`-x lo:hi`, `-y lo:hi` fix the axes. `-L x`, `-L y`, `-L xy` make them logarithmic in
strip, area, hist, scatter, density, spectrum and disp; elsewhere the option is refused.
`-l` gives axis labels, `-t` a title, `-M viridis|grey|inferno` the colour map.

If the input cannot support a picture, the view says why in words. In particular `rain`
and `raster` need measured event times. Given only cumulative counts they refuse:
the times of individual pulses are not in such data.

### Definitions

- hist with `-D poisson`: only bins whose summed duration is within 5 % of `-p` enter,
  since the prediction is for equal intervals. The prediction uses the sample mean.
  With `-d` the histogram is of differences between successive values in stream order;
  a `pdrop`, `gap` or `session` record breaks the chain, so no interval spans a loss.
- spectrum and waterfall: segments of `-n` bins (a power of two, default 128) without
  missing bins and without overlap, mean removed, Hann window. For counts the power is
  divided by that expected of a Poisson process, so that white counting noise is 1. The
  upper line is the level one frequency in the whole picture exceeds with probability
  0.01 if there is only noise, from the gamma distribution. Other data are divided by
  their variance.
- recur: bins i and j are marked if their values differ by at most `-E`, default half the
  standard deviation.
- corr: pairs with a missing member are left out; the lines are +-1.96/sqrt(pairs).
- disp: variance over mean of counts in windows of `p`, `2p`, `4p`, ... that contain no
  missing bin, with the central 99 % interval of chi-square/(N-1).
- num: the verdict is that of `stat`, against a baseline learned for `-b` seconds.

## Canvas

| op | a b c d e f |
|---|---|
| range | x0 y0 x1 y1: coordinates of the lower left and upper right corner, default 0 0 1 1 |
| clear | start a new picture |
| show | the picture is complete; without any `show`, whatever exists is drawn |
| point | x y colour |
| line, rect, fill | x0 y0 x1 y1 colour |
| circle, disc | x y r colour |
| text | x y string colour |

A colour is `#rrggbb` or a number from 0 to 1 on the colour map. At most 8192 operations
make a picture; more are counted and reported.

## Rendering

Drawing goes to a framebuffer with a text layer. `-m` selects how pixels become
characters: `ascii` (1x2), `half` (1x2), `quad` (2x2), `braille` (2x4). A character has
one foreground and at most one background colour; where more meet, the most frequent
wins, in braille the brightest, so that a line stays visible on its band. Circles and maps are corrected for a character cell `-A` times as high as wide,
default 2. Characters of double or zero width are never written: the first are shown
as `?`, the second omitted, so columns cannot shift.

`-C` selects `mono`, `16`, `256` or `true`. The default comes from `TERM`, `COLORTERM`,
`NO_COLOR` and the locale. In `mono`, values that are otherwise colours become a ramp of
characters.

`--dump` reads all input and writes the last frame as text; `--cdump` writes it in the
frame format below, with colours. `-s COLSxROWS` sets the size, default 80x24 for dumps.
`-U time` stops reading at the first record after that time. A dump depends on input and
options only.

Keys when run on a terminal: `q` quit, space freeze the picture (reading goes on),
`+ -` zoom in time, `h l` move in time, `0` reset, `j k` scroll text, `[ ]` move the
cursor, `c` remove it. Maps have more.

## Protocol between view and compositor

With `--ipc` the view reads records and control lines from standard input and writes
frames to standard output. All is text. Records never begin with `!`.

To the view:

| line | meaning |
|---|---|
| `!size<TAB>cols<TAB>rows` | new frame size; the next frame is full |
| `!draw<TAB>seq` | answer with a frame |
| `!now<TAB>time` | stream time, for ages; used when a live source is silent; for `simple` the present |
| `!cursor<TAB>time` or `-` | linked cursor |
| `!sel<TAB>t0<TAB>t1` or `-` | linked selection |
| `!key<TAB>name` | a key for the focused view |
| `!reset` | forget all samples, for seeking |
| `!full` | the next frame is full |
| `!quit` | exit |

From the view:

	F<TAB>seq<TAB>time<TAB>cols<TAB>rows<TAB>full|diff
	C<TAB>row<TAB>col<TAB>fg<TAB>bg<TAB>text
	E<TAB>seq

`full` starts from blank cells, `diff` from the previous frame. `fg` and `bg` are six
hex digits or `-` for the default. `text` is UTF-8, one column per code point. Further
lines: `T<TAB>time` asks the compositor to set the linked cursor, `S<TAB>t0<TAB>t1` the
selection. The compositor checks every number and drops what lies outside the pane; a
view has no access to the terminal. A frame without its `E` is discarded.
