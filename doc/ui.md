# Console

	radscope ui [options] [layout]

The console arranges views in panes and gives them streams. It does not acquire,
archive or evaluate anything for a station: that happens in the station's own
processes (`doc/station.md`), which the console only reads.

## Parts

| part | process | task |
|---|---|---|
| source | one per distinct specification | writes records |
| subscription | inside the console | a position in a stream for one consumer, limited by the time of its group |
| view | one per pane | turns records into frames, protocol in `doc/view.md` |
| compositor | one | the only process that writes to the terminal |
| supervisor | one | parent of the compositor; restores the terminal and ends all children if the compositor dies in any way |

If the supervisor is killed, the compositor notices, restores the terminal and leaves.

## Sources

	source NAME FILE                a recorded stream, followed while it grows
	source NAME DIR                 an archive written by `log', followed across days
	source NAME SOCKET              a socket of `serve'
	source NAME !COMMAND            output of a shell command, which must be records
	source NAME @PARENT COMMAND     another source passed through a shell command

Two names with the same specification share one process and one stream. `radscope` in a
command is the program that runs the console. Output that is not yet records becomes so
with `src cmd`; see `layout/custom`.

Output of sources that are not files is kept in an unlinked temporary file in `TMPDIR`,
or `/tmp`. All consumers read from there, each at its own pace, so a slow view delays
neither other views nor the source. Going back in time works for live sources too, as far
as the moment the console started; for earlier data use the archive as source. The file
grows with the stream and is gone when the console ends. On a machine whose `/tmp` is
memory, set `TMPDIR` for long sessions. If the file cannot be written, the source is ended
and its panes say that the display is incomplete.

Derived sources run once per synchronization group in which a pane uses them, because
groups may be at different times.

## Time

Every pane belongs to a synchronization group; the first is `main`. A group has a time,
a speed, a cursor and a selection, and gives its views the records up to its time. The
title of a pane shows the state: `LIVE` a live source, `SIM` a simulated one, `RECORDED`
a file, `PAUSED`, `REPLAY xN`. Simulated data are marked in addition by the view itself.

`pause`, `step`, `speed`, `play` and `seek` act on the display only. `group b follow a
86400` ties a group to another at a fixed distance: one cursor and one replay control
then serve two periods, as in `layout/compare`.

Seeking back gives the views `!reset`, starts the derived sources again and passes
the stream from its beginning to the new time. There are no checkpoints. Statistics, VM
programs and views therefore have exactly the state they had at that time; the price is
that a jump takes as long as reading the stream once. Programs that use the clock or
random numbers of the system are not reproducible; the language has neither.

Streams shown together in one view in the order of time, with waiting for the slowest,
are made by `merge`; use it in a `!command`.

## Commands

`:` opens the command line. Tab completes commands, names, view types and files; the
line above explains what is expected. Up, Down and Ctrl-R use the history, which is kept
between sessions only with `-H file`. `radscope ui --commands` prints all commands and
keys; `:help COMMAND` explains one. Short forms: `q` quit, `w` write, `sp` split, `vs`
vsplit, `h` help, `e` load, `v` view. A view type alone, such as `:hist -p 60`, is also
a command.

Arguments are separated by blanks; `'...'` and `"..."` group them. Times are UNIX seconds
or `2026-12-09T17:30:00`, in UTC. Keys are changed with `bind` and `unbind`, for example `bind F5 live` or
`bind "^W x" close`.

`sweep 10,60,300 hist -p {}` makes one pane for each value. With `-u w{}` the source
varies too, if sources with `{}` in name and command are defined:

	source w{} @in radscope stat -w {}
	sweep 60,600 -u w{} raw -k stat

`note TEXT` appends a `note` record with the time of the cursor to the file given by
`set notes FILE`. It refuses a file that is a source: recordings are never changed.

## Layouts

A layout is a file of these commands. `write FILE` saves the session: sources,
transformations, view options, weights, workspaces, groups with time, speed, cursor and
selection, settings and changed keys. Commands in layouts and in `rc` run with your
rights; read a layout from others before using it.

	# radscope layout
	default in !radscope src fake -S 1 -T 3600
	source in %{in}
	source stat @in radscope stat
	workspace main
	layout col(2:1,row(2,3))
	pane 1 main in strip -p 60
	pane 2 main in hist -p 10
	pane 3 main stat table -k stat -f cpm,lo,hi -g verdict

`layout` divides the workspace: `row` side by side, `col` one below the other, numbers are
panes, `2:` is a weight. `%{name}` is replaced by the value from `-D name=value` or from
`default`; `%{dir}` is the directory of the program.

| layout | shows | parameters |
|---|---|---|
| `monitor` | rate with interval and baseline, counts, results, alerts, health | `in` |
| `laboratory` | intervals between pulses, counts, dispersion, autocorrelation, raster, recurrence; detectors; frequency | `in` |
| `survey` | map, cells, observation time, uncertainty, altitude | `in`, `cells`, `map` |
| `compare` | two streams or periods with one cursor | `in`, `in2`, `shift` |
| `raw` | all records, exchanges with the device, latency, events | `in` |
| `custom` | processes of the computer, as an example | `in` |
| `simple` | one scale and one sentence, see below | `in`, `contact`, `low`, `high`, `much`, `learn`, `stale` |
| `simple-demo` | `simple` with simulated data that pass through every state | `contact` |
| `simple-counter` | `simple` with a counter on this computer, keeps its readings | `tty`, `data`, and those of `simple` |
| `station` | one screen: rate, counts, verdicts, CUSUM and SPRT, distribution over time, histogram, dispersion, autocorrelation, spectrum, phase, records, health, alerts | `in` |
| `station-counter` | `station` with a counter on this computer, keeps its readings | `tty`, `data` |

Without parameters `simple`, `monitor`, `laboratory`, `survey` and `compare` run on deterministic
simulation and `raw` on the emulated device. `custom` shows the computer it runs on.

## The station screen

	radscope ui -D in=SOURCE station        a station, its socket or archive, on one screen
	radscope ui station-counter             a counter at /dev/ttyACM0, readings kept

`station` has no simulated default: without `-D in=` it stops with `undefined: %{in}`. For
an archive, `-D in=` must name the folder that holds the day files (`YYYY-MM-DD.tsv`) of `log`,
not a folder above it, since a folder without day files shows only `No matching records yet`.
`station-counter` keeps its readings in `$HOME/radscope-data`, the folder of `simple-counter`,
so both share one archive and one usual level; only one of them can read the counter at a time.

## The simple screen

	radscope ui simple-demo                              every state, simulated, 75 s
	radscope ui -D contact=NAME simple-counter           a counter at /dev/ttyACM0
	radscope ui -D contact=NAME -D in=SOURCE simple      a station, its socket or archive

For a person without training: a vertical scale, green at the bottom, yellow, red at the
top; a line at the usual level; an arrow at the level now; one sentence. `q` or Ctrl-C
leaves, other keys do nothing. It needs no key to work.

| sentence | when, with the default limits |
|---|---|
| Same as usual | between the others |
| Higher than usual | 2 times the usual level or more (`high`) |
| Much higher than usual. Tell NAME. | 10 times or more (`much`) |
| Lower than usual. The counter may need checking. | half or less (`low`) |
| Learning what is usual here | until there are 3600 s of data (`learn`) |
| No reading right now | nothing for 30 s (`stale`) or three poll periods, or no pulse in the first 10 minutes |

The scale compares with the usual level at this place and says nothing about health. If the
level was already raised while it learned, that is what it calls usual. Learn where and when
nothing special is going on, and use a new `data` directory after moving the counter.

- Usual is the baseline of `stat`: it follows slow changes of a day and leaves out what
  does not fit, so a long rise does not become usual.
- Now is the pooled rate of the last 300 s, or longer until 400 pulses are expected at the
  usual level. When the CUSUM detector, or an exact test of newer against older data, finds a
  change, the data before it are dropped, so a large rise shows within seconds.
- No flicker: a limit is crossed upward only if the 99.99 % interval lies above the limit
  divided by 1.4, and left only below that value, with the interval below the limit. The arrow
  always stands in the part of the scale that the sentence means.
- Lost readings: the arrow disappears and the scale is grey. Data of a real counter are
  compared with the clock of this computer, so a recording never looks current. After an
  interruption 10 s of new data are needed. If the source failed, the reason is printed after
  leaving.
- Simulated data are labelled `PRACTICE - not real readings`. When real data follow
  simulated ones in a stream, the usual level is learned anew.
- Without colour, three shades, or three characters, replace the colours. Letters are large
  where they fit; a name with letters other than ASCII is written in normal size. In a small
  window the scale goes first; a sentence is never cut, instead it says `Window too small`.

`simple-counter` polls the device read-only, keeps the readings in `$HOME/radscope-data`
(`data`) and learns from them after a restart. The counter may be plugged in later. It must be
the only program that uses the port: with a station running, give `simple` its socket instead.

`set plain on`, used by these layouts, removes titles, status line and keys from any layout.

## Attach and detach

	radscope ui -D in=/run/radscope/sock monitor      attach to a running station
	radscope ui -D in=/var/lib/radscope monitor       or to its archive, with the past
	:detach mysession                                 save and leave
	radscope ui mysession                             continue

Any number of consoles can be attached. Leaving one, or killing it, does not touch the
station. The socket sends its history (`serve -b`, 4 MiB by default) and what arrives; the
archive has everything.

## Failures

| what | result |
|---|---|
| a view ends or is killed | its pane says why; it starts again after 1 s and gets its stream from the beginning; after the fourth failure it waits for `:restart` |
| a view refuses its options | its pane shows the message; no restart |
| a view does not answer for 20 s | it is killed, then as above |
| a source fails | its panes say why and keep what they have; `:restart` |
| the compositor is killed | the supervisor restores the terminal and ends the children |

## Without a terminal

`--dump` reads all input, runs each `-c` after the display has settled and writes the
screen as text. The tests compare such screens with files.

## Limits

64 sources, 64 panes, 16 groups, 16 workspaces. Tested terminal types are listed in
`doc/report.md`.
