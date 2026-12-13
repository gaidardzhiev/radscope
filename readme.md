radscope
========

## NAME

radscope - programmable radiation measurement and time-series analysis on Linux

![radscope station screen on a live FNIRSI GC-03](doc/image.png)

## SYNOPSIS

```
radscope command [options] [arguments]
radscope src gc03 [-n name] [-w ms] [-T secs] [-o] tty [secs]
radscope ui [-D name=value] [-c command] [layout]
radscope view type [options] [spec]
```

## DESCRIPTION

*radscope* is a programmable instrument for radiation measurement and the analysis of time-ordered data on Linux. It reads a Geiger counter, archives its exchanges with the device, computes counting rates and their uncertainty, detects changes in the background, and draws measurements in the terminal. The acquisition driver speaks the Rad Pro protocol of the FNIRSI GC-03; the rest of the system works on records from any source.

Each command performs one part of the measurement. Commands read and write records on standard input and standard output, and are put together with pipes:

```
radscope src gc03 /dev/ttyACM0 | radscope log run | radscope view strip
radscope replay -s 0 run | radscope stat
```

The counter's own words are archived first, before anything interprets them, so a change in evaluation can be applied to an earlier measurement. Acquisition and evaluation in a station run in separate process groups. Several consoles can examine a measurement while it is being made, or replay an earlier part of it, without controlling its acquisition. Every derived measurement identifies its input. A missing measurement is a record of its own and is drawn as a gap, distinct from a measured zero.

The same records feed the statistical commands, a small programming language, independent graphical views and a console with synchronised time. Positions can be merged with counts to make a survey. A station can run unattended, maintaining state files and executing alert hooks while retaining the measurements from which they were computed.

The program is a single static C99 binary using the C library and POSIX. Its graphical output is made of terminal characters. Archives are plain text.

The device interface is read-only: the driver sends `GET` requests. Counting rates are the primary measurements. Dose rates are estimates from the configured sensitivity; statistical verdicts describe differences from a measured background, not health risk.

## BUILDING

A C99 compiler and a POSIX shell are needed.

```
./build.sh
```

builds the static binary *./radscope* with *musl-gcc* if it is in the search path, otherwise with *gcc*. A musl build is about 700 KB. The compiler runs with `-Wall -Wextra`. `CC` chooses another compiler, `CFLAGS` adds options and `OUT` names the output file:

```
CC=gcc ./build.sh
```

builds against glibc instead.

```
./build.sh diag
```

builds *out/radscope-diag* with the address and undefined behaviour sanitizers and additional compiler warnings.

Before compiling, *build.sh* turns the table in *doc/accept.md* into *out/accept.h*. The thresholds that `char` and `verify` apply are compiled from there, so the document and the program cannot disagree.

## INSTALLATION

The binary itself needs nothing else. The console looks for layouts in *layout/* next to the binary, and the map view looks for the world map in *share/world.rmap* next to the binary, then in */usr/share/radscope/world.rmap*. The binary is found through */proc/self/exe*, so a symbolic link to it works:

```
install -d /usr/local/lib/radscope
cp -R radscope layout share prog /usr/local/lib/radscope
ln -s /usr/local/lib/radscope/radscope /usr/local/bin/radscope
```

`RADSCOPE_LAYOUT` and `RADSCOPE_SHARE` name other directories for layouts and for the map.

To read the counter without root, the user must be allowed to open the serial port, usually by being in the group *dialout*.

## QUICK START

The supplied layouts include deterministic simulations for exploring the instrument without a counter:

```
./radscope ui monitor                  a simulated station
./radscope ui simple-demo              the simple screen, through every state
./radscope ui survey                   a simulated drive on a map
./radscope ui custom                   the processes of this computer
./radscope src fake -T 3600 | ./radscope stat | tail -3
./radscope src fake -T 7200 -s 5000:3:300 | ./radscope view strip
```

With a counter plugged in, the console can read it directly for an interactive session:

```
./radscope ui -D in='!radscope src gc03 /dev/ttyACM0' monitor
```

For a measurement that lasts, run a station, which keeps reading and recording while consoles come and go. In one terminal:

```
RS=$PWD/radscope RS_DIR=$HOME/radscope-station RS_RUN=$HOME/radscope-run \
RS_SRC="$PWD/radscope src gc03 /dev/ttyACM0" sh contrib/station.sh
```

and in another, as often as wanted:

```
./radscope ui -D in=$HOME/radscope-run/sock monitor
```

`-D in=$HOME/radscope-station` shows the whole archive instead, from its beginning. In the console `:q` leaves and `?` lists the keys; in the simple screen `q` leaves. When a station owns the serial port, consoles attach to its socket or archive.

## COMMANDS

Each command explains its options with `-h`. Records go to standard output and messages to standard error. A link named *stat* or *radscope-stat* to the binary runs the command *stat*, and likewise for every other command.

```
src gc03      poll a Rad Pro device; -p pulse timestamps, -d download its
              data log
src gps       NMEA 0183 receiver, with PPS if present
src gpx       a recorded GPX track
src cmd       the output of any command, made into records
src fake      deterministic simulator of counts, drift, link faults,
              drives and source regions
emu           emulate a Rad Pro device on a pseudo-terminal, with faults
log dir       append the stream to dir/YYYY-MM-DD.tsv and pass it on
merge         merge streams in order of time
replay        play an archive at its recorded pace, faster, or follow it
              while it grows (-F)
tee           save a stream and pass it on
serve sock    offer a stream on a UNIX socket to any number of readers
sub sock      read a stream offered by serve, and reconnect (-w)
derive        recompute every derived record from the raw exchanges
stat          pooled rates, exact intervals, baseline, verdicts, dose
detect        sequential detectors (CUSUM, SPRT) for an increase, and their
              calibration by simulation
calc          evaluate one function of the statistics engine
char          characterise an instrument from its records
verify        judge recorded runs against doc/accept.md
c             compile or disassemble a program of the language
run           run a program on a stream
view          draw a stream in the terminal
ui            console with panes, layouts, synchronised time and replay
cells         give counts and positions to map cells
export        write cells as GeoJSON
geo           compile, inspect and dump basemaps
state         keep a directory of small state files current
alert         turn conditions into alert records and run a hook
bench         measure throughput, memory and frame rates on this computer
keys          print the record keys and the names of their values
```

## RECORDS

Everything that flows between the commands is a stream of text lines, one record per line:

```
time<TAB>source<TAB>key<TAB>value<TAB>value...
```

*time* is UNIX time in UTC with exactly three decimals. Internally it is a count of milliseconds, so no rounding of floating point ever reorders records. *source* names the producer, and *key* the kind of record. Tabs, newlines and other control bytes inside a value are escaped, so any byte string survives. An unknown value is written `-` and is never read as zero. A line is at most 4096 bytes; a longer one is counted as `bad` rather than cut into a plausible record. A stream is sorted by time.

Text was chosen over a binary format so that every stage can be read, searched and repaired with ordinary tools, and so that an archive stays readable without *radscope*. *doc/records.md* is the contract: it lists every key and its values, and the test suite compares that table with the one compiled into the program (`radscope keys`).

The most important keys:

```
session   start of an acquisition; live or sim
raw       one exchange with the device, request and response as they were
count     the lifetime counter of the device
dpc       n pulses in us microseconds: the measurement itself
gap       an interval without measurement, and why
stat      rate, exact interval and verdict for one window
base      the learned background and its state
det       state and alarms of a sequential detector
fix       a position
cell      the state of one map cell
alert     something worth looking at
diag      a message from a program or command
```

## ACQUISITION

`src gc03` polls the lifetime pulse counter of the device, once a second by default, and writes each exchange as a `raw` record before deriving anything from it. The counter is cumulative, so a failed poll loses no pulses, only time resolution: the next good poll covers both intervals. The increment between two counts is a `dpc` record; its duration comes from the monotonic clock of the computer rather than its time of day.

A counter that goes backwards is interpreted as either a wrap at 2^32 or a reset. *radscope* decides by whether the unsigned difference is possible at 20000 counts a second; a wrap becomes one `dpc` with status `wrap`, a reset a `reset` and a `gap` record, and no increment. The decision uses the counter and elapsed time alone; a reset that looks like a plausible increment is indistinguishable from that increment. A device that is unplugged gives a `gap`, and *src gc03* reconnects when it returns, unless `-o` is given.

The driver and `radscope derive` share the function that turns raw exchanges into measurement records. The same counts, durations and configuration can therefore be reconstructed from an archive. `derive` also closes incomplete groups of poll statistics at session boundaries and at the end of the input. Changes in the derivation can be evaluated against earlier recordings.

On opening the port, *radscope* discards input for 100 ms, because a previous program may have left an answer pending, and it checks that the type of each answer fits its request. Answers arrive in pieces of at most 64 bytes, which the driver reassembles.

The instantaneous rate of the device is retained as `devrate` for reference. RadScope computes rates from the uncompensated counter instead. The shortest interval reported by Rad Pro is recorded as an upper bound on dead time. *doc/device.md* describes the pulse path of the firmware, with file and line references.

`src gps` reads NMEA sentences and writes `fix` records, stamped with the time of the computer, of the receiver (`-g`) or of the PPS signal. `src cmd` makes the lines of any command into records, with options to take the time from a field, label, filter, rewrite and cut them, after saving the untouched output with `-o`. `src fake` simulates all of these deterministically: every stream is a function of its options alone.

## ARCHIVES AND STREAMS

`radscope log dir` appends every record to *dir/YYYY-MM-DD.tsv*, by the UTC date of the record, and then copies it to standard output. Files are opened for appending and never rewritten. After a power failure the damaged last line stays where it is, followed by a newline and a `recover` record. A slow reader never delays the archive: its copy is read back from the archive at its own pace. When the disk is full, writing is retried every second and the input is held back after 1 MiB.

`replay` plays an archive at the pace at which it was recorded, at a multiple of it, or as fast as possible, with keys to pause and step. A replay is identical to the original byte for byte at any speed. `replay -F` writes everything there is and then follows what `log` appends, also across new days.

`serve` offers a stream on a UNIX socket to up to 16 readers, and sends each new reader the last 4 MiB, and the newest `session` record of each source even when it is older, so that a reader that joins late still knows whether the data are simulated. A reader that falls behind is never waited for; it gets a `lost` record with the exact number of records it missed. `sub -w` waits for the socket and reconnects without repeating records.

`merge` combines streams in order of time. With `-t` it waits no longer than that for a silent source, writes a `gap` for it, and writes what arrives too late for its place as a `late` record, so nothing is dropped.

## STATISTICS

The counting model is a Poisson process, with independent events at a constant rate over the interval considered. Rates are always pooled: the sum of pulses divided by the sum of measured time, never an average of rates. All intervals express counting uncertainty only. The error of the sensitivity, the energy response and the geometry cannot be derived from counts and are not included.

`radscope stat` writes, for each window of `-w` seconds (60 by default), the rate in counts per minute with its exact Garwood interval, and a verdict against the background:

```
elevated      above the background; the exact conditional test of two
              Poisson rates gives p < 0.001 (-a)
background    not distinguishable from it, with enough data that a
              doubling would have been noticed
insufficient  too little data, or no background yet
confirmed     map cells only: elevated on at least two different days
```

There is no other verdict. *elevated* means a higher counting rate than the background measured with the same instrument; it says nothing about risk. With one window a minute and alpha 0.001, the nominal expectation under the null model is at most about 1.4 elevated windows a day. Sequential detectors use thresholds chosen for a specified false alarm rate instead.

The background is learned from the first hour (`-L`), starting from the median of 60 s blocks and leaving out blocks that do not fit, and then tracked over 24 hours (`-W`). Blocks that differ from it, singly or in groups of ten, are not admitted. Its state is *learning*, *ok*, *held* when recent data differ, or *drift* when the admitted data have moved away from what was learned. A lasting change keeps the state *held* or *drift* until learning is restarted. The reference describes the conditions under which it was learned, including any source present at the time. `-b counts:seconds` supplies an independently measured background.

`radscope detect` runs CUSUM and a repeated SPRT for an increase by a factor `-R` (2 by default) over the background. Their thresholds are computed from the wanted number of false alarms per day (`-F`, 0.1 by default) by a Markov chain. `detect -K` measures false alarm rate, delay and probability of detection by simulation; *test/validate.sh* does so for 18 conditions, with results and acceptance thresholds in *doc/validation.tsv* and *doc/accept.md*. The calibration model uses a known, constant background and equal sampling intervals; false alarm rates depend on the accuracy of this model.

With `-d`, `stat` also writes rates corrected for dead time, as separate `sdt` records. A dose rate is the counting rate divided by the sensitivity the device reports, labelled an estimate, and valid only for the photon energy at which that sensitivity was determined.

The formulas, their sources and the published worked examples they are checked against are in *doc/stats.md*. `radscope calc` evaluates each function alone.

## INSTRUMENT CHECKS

`radscope char` characterises an instrument from its records: index of dispersion against Poisson, Allan deviation, distribution and serial correlation of intervals between pulses, dead time against the bound of the device, jitter and loss of polls, and agreement with the data log of the device. Each test prints PASS, FAIL or SKIP with its numbers.

`radscope verify` judges recorded runs: a background of a day, a comparison with the device log, an increase from a known source such as potassium chloride, or the same place on several days. *doc/protocol.md* describes the experiments for a person with a counter, and the thresholds and their reasons are in *doc/accept.md*, written before the tests that use them. Simulated runs are labelled, and can never count as evidence about hardware.

Both exit with status 3 when a test fails. The acceptance criteria include the sample sizes required for each test. A test whose required data are absent returns SKIP.

## LANGUAGE

Transformations that the commands do not provide are written in a small language and run with `radscope run`. A program is a list of rules applied to each record, timers that tick in data time, and `begin` and `end` actions:

```awk
var n = 0;
var us = 0;
key == "dpc" { n += $n; us += $us; }
every 60 {
	if (us > 0)
		emit("rate", n, us, fmt("%.2f", n * 6e7 / us));
	n = 0; us = 0;
}
```

It has numbers and strings, numeric variables and global arrays, functions, recursion and loops, and the same statistical functions as the commands, so a program computes exactly what a command would. No clock is ever read, so a replay at any speed gives the same output. Every invocation has an instruction budget, 100000 by default; one that runs out, or makes an error, is aborted with a `diag` record and the stream goes on. The instruction limit applies to each invocation, independently of the length of the stream.

Programs compile to a bytecode for a stack machine, which `radscope c` writes and disassembles. The loader checks the bytecode format, table bounds and instruction operands before execution. The machine checks its stack and array bounds as it runs. *prog/* holds examples, among them `stat` written in the language. Grammar, built-in functions, instruction set and file format are in *doc/vm.md*.

## VIEWS

`radscope view type` draws a stream in the terminal. There are 27 types: lines, areas and bars over time, a large number, histograms with a Poisson prediction, scatter and density plots, falling events, rasters, heat maps, a calendar, polar and parallel plots, a treemap, spectrum and waterfall, recurrence, autocorrelation, index of dispersion, tables, raw records, events, the health of the sources, a canvas for programs, the simple screen, and maps. `radscope view -h` lists them with their options.

A view keeps a bounded number of samples and draws them when asked, never on receipt of data, so the speed of the display has no influence on what is displayed. Bins are fixed intervals of data time and never depend on the width of the terminal. With `-r`, bins show pooled rates with their exact interval. A missing value interrupts a line and leaves a cell empty. Views of individual pulses take timestamped events as input; cumulative counts describe intervals. Each view retains the distinction between the two.

Pixels become characters as ASCII, half blocks, quadrants or braille, in true colour, 256 or 16 colours or none, chosen from `TERM`, `COLORTERM`, `NO_COLOR` and the locale. Without colour, values become a ramp of characters. `--dump` writes the last frame as text without a terminal; the tests compare such frames with stored ones. *doc/view.md* describes the types, the definitions behind each picture, and the protocol between a view and the console.

## CONSOLE

`radscope ui` arranges views in panes and workspaces and gives them streams. Each view is a process of its own, and one compositor is the only process that writes to the terminal, Views send frames to the compositor. If a view ends, its pane reports the failure and the view is started again. A supervisor restores the terminal if the compositor is killed in any way.

Sources are files, archive directories, sockets of `serve`, or commands. Equal sources share one process. Their output is kept in an unlinked temporary file, so a slow view delays neither the others nor the source, and going back in time works for live sources too. Panes belong to synchronisation groups, each with its own time, speed, cursor and selection. Going back replays the stream from its beginning instead of restoring checkpoints, so statistics, programs and views are reconstructed from the same history.

Commands are typed after `:`, with completion, help and history. A layout is a file of the same commands. `write file` saves the whole session, and `detach` saves and leaves. The layouts in *layout/* are:

```
monitor         rate with interval and baseline, counts, verdicts, alerts,
                health
laboratory      intervals between pulses, dispersion, autocorrelation,
                raster, recurrence, detectors, frequency
survey          map, cells, observation time, uncertainty, altitude
compare         two streams or two periods with one cursor
raw             every record, exchanges with the device, latency, events
custom          the processes of this computer, as an example
simple          one scale and one sentence, see below
simple-demo     simple on simulated data, through every state
simple-counter  simple with a counter on this computer
station         one screen: rate, counts, verdicts, detectors, distributions,
                dispersion, spectrum, records, health, alerts
station-counter station with a counter on this computer
```

`-D in=...` gives a layout its source; without it, each runs on simulation, except `station`, which has none and needs `-D in=`, and `station-counter`, which reads the counter. A console attached to a station reads its measurements and can run independent analyses of them. The station continues when the console leaves. *doc/ui.md* describes the commands, the time model and the layouts. The organisation of sources, views and synchronised time follows ideas from P. Z. Kolano's SAVORS; *doc/savors.md* describes the relation between the two systems.

## THE SIMPLE SCREEN

The simple screen presents a measurement in a form intended to be read from across a room: a vertical scale, green at the bottom, yellow, red at the top; a line at the usual level; an arrow at the level now; and one sentence in large letters:

```
Same as usual
Higher than usual                               2 times usual or more
Much higher than usual. Tell NAME.              10 times or more
Lower than usual. The counter may need checking.  half or less
Learning what is usual here                     the first hour
No reading right now                            nothing for 30 s
```

```
./radscope ui -D contact="NAME" simple-counter
./radscope ui -D contact="NAME" -D in=$HOME/radscope-run/sock simple
```

The first reads the counter at */dev/ttyACM0* (`-D tty=...`) and keeps the readings in *$HOME/radscope-data* (`-D data=...`), so the usual level is known again after a restart. The second watches a station. `q` or Ctrl-C leaves; no other key is needed or does anything.

The scale is relative to the reference learned in the first hour at the place of measurement. Its thresholds are ratios to that reference, rather than absolute dose or health limits. They are set with `-D high=`, `-D much=` and `-D low=`. The level now is the pooled rate of the last five minutes or more; when a detector or an exact test finds a sudden change, older data are dropped, so a large rise shows within seconds. A colour changes back only well below its limit, so the screen does not flicker. Simulated data are labelled `PRACTICE - not real readings`. Without colour, shades or characters take the place of colours, so colour is never the only sign. *doc/ui.md* gives the details and *doc/decisions.md* the reasons for the limits.

## MAPS

`radscope cells` combines counts with positions into cells of a fixed grid on the sphere, 50 m by default. Each `dpc` interval goes to one cell as a whole, or to none: counts recorded while the detector crossed more than half a cell, without a position, or with a poor one, are added up in `unloc` records with the reason, so cells and `unloc` together always equal the input. A cell holds rate, interval, a verdict against the background, and `confirmed` when it was elevated on two different days.

`radscope view map` draws cells, the track and a basemap in three projections, with labels, scale bar and graticule; `view grid` draws the cells alone, true to scale. *share/world.rmap* is a world map built from Natural Earth by *share/make.sh*. `radscope geo` builds such maps from GeoJSON or OpenStreetMap XML that the user provides; *radscope* downloads nothing. `export geojson` writes cells for other programs, and *contrib/map.html* draws such a file in a browser. *doc/map.md* describes the grid, the projections and the `.rmap` format. Unvisited cells remain empty: the map represents observations rather than an interpolated radiation field. The OpenStreetMap XML importer reads nodes and ways; multipolygon relations are skipped.

## STATION AND ALERTS

*contrib/station.sh* runs an unattended station as two process groups joined by a socket:

```
source | radscope log DIR | radscope serve SOCK
radscope sub -w SOCK | radscope stat -A | radscope detect -A | radscope alert -A -- HOOK | radscope state -q DIR
```

The first measures and archives. The second evaluates the live stream and can be restarted independently of the archive. A part that ends is started again with increasing pauses. `station.sh check` prints the health and returns 0 only when it is current. A watchdog device is fed only when named. Opening the device arms it. Settings are environment variables: `RS`, `RS_DIR`, `RS_RUN`, `RS_SRC`, `RS_STAT`, `RS_DETECT`, `RS_ALERT`, `RS_HOOK`, `RS_WATCHDOG` and others.

`radscope state` keeps small files with rate, verdict, baseline, position, alerts and health in a directory, each replaced by rename, so a reader never sees half of one. `radscope alert` writes alerts for silent sources, gaps, detector alarms, a low battery, a tube without pulses, changed settings and a full disk, and runs a hook for each, at most once in ten minutes for each kind and source, without ever delaying the stream. *contrib/sms.sh* sends a text message through a modem, *contrib/push.sh* appends to a file over ssh or posts to a web server. Nothing is sent anywhere unless a hook is given. *doc/station.md* describes the files, the alerts and the scripts.

## FIRMWARE

The ordinary Rad Pro protocol supplies cumulative counts. For measurements of the time between individual pulses, *firmware/pulselog.patch* adds a pulse timestamp interface to Rad Pro 3.2: a hardware timer captures the time of each pulse in microseconds, a ring of 512 entries holds the ticks, and `GET pulseLog` transfers them to the host. `src gc03 -p` reads this interface and records losses separately.

The patch is a separate experimental extension; ordinary acquisition uses unmodified Rad Pro. *firmware/build.sh* builds the extension for Cortex-M3, and *firmware/host.c* runs its protocol code on the host. The hardware capture path awaits on-device validation. *doc/device.md* describes the implementation, pin-mapping assumptions and build procedure.

## PRIVACY

Nothing is sent to anyone by default. Positions and measurements stay in the archive. `export geojson` can merge cells into larger ones, round coordinates, leave out times and exclude circles around given points, and it includes the track only when asked. *contrib/map.html* loads OpenStreetMap tiles only after a click, because requesting tiles shows the tile server which area is being looked at.

## EXIT STATUS

0 on success, 1 on failure, 2 on a usage error, 3 when a test or verification failed.

## DIAGNOSTICS

Messages go to standard error, prefixed with `radscope` and the name of the command. Problems inside a stream become records, so they are archived with the data: `bad` for malformed lines, `lost` for records a reader missed, `late` for records that came too late for their place, `gap` for intervals without measurement, `diag` for aborted program invocations and failed hooks.

## IMPLEMENTATION

The program is C99 using only the C library and POSIX. The sources are in *src/*, with the headers *rs.h*, *term.h* and *views.h*:

```
main.c    command table, dispatch by name, keys
util.c    records, escaping, the key table, messages, time
src.c     sources gc03, gps, gpx, cmd and fake; derive
emu.c     the device emulator
pipe.c    log, merge, replay, tee, serve, sub
stats.c   statistics engine; stat, detect, calc
chr.c     char, verify
vm.c      compiler, bytecode and machine of the language; c, run
term.c    framebuffer, characters, colours, terminal output
views.c   the views
geo.c     cells, projections, basemaps, map views; cells, export, geo
state.c   state, alert
ui.c      console, compositor and supervisor
bench.c   bench
```

Memory is bounded where streams are long: views keep at most `-N` samples, the console keeps streams in temporary files, and the language has fixed limits. Times in records are integers of milliseconds, and durations of microseconds. The console starts its own views and sources through */proc/self/exe*, so it needs no installation to find itself. Foreign binaries running under QEMU user emulation require binfmt support for this process model.

## TESTING

```
test/run.sh
```

runs every suite and exits 0 only if all pass; `test/run.sh vm view` runs some. Each check prints `ok`, `FAIL` or `skip` with its name, and each suite a total. The suites are

```
device    the driver against the emulator with every injected fault,
          wraparound, resets, derive, char
docs      the documents against the program: commands, options, keys,
          named files, licence headers, no comments in source
firmware  the patch applies; the patched protocol code answers the
          driver; every pulse arrives once across the 32-bit wrap
map       grid, projections, cells, unloc, export, basemaps, map frames
simple    every state, the colour limits, lost readings, no colour,
          small terminals, stored screens
source    NMEA, GPX, cmd, the simulator
station   state, alert, hooks, station.sh with parts killed, sms.sh
          against a modem program, push.sh
stats     intervals, exact test, thresholds, detectors, against bc and
          published worked examples
stream    log, merge, replay, tee, serve, sub, full disks, slow readers
ui        the console in a pseudo-terminal: panes, groups, seeking,
          sessions, killed processes
view      every view type against stored frames and independent
          computations
vm        the language, its limits and errors, programs against the
          native commands
```

The firmware suite needs a clone of Rad Pro in `RADPRO`, and its ARM build also `arm-none-eabi-gcc` with `CMSISDEV` and `CMSISCORE`; without them those checks are skipped. Some checks need *socat* or user namespaces. *test/modem.c* and *test/pty.c* are helper programs that the tests compile.

To run the suites with the sanitizers, give the diagnostic binary the name *radscope*, since the program dispatches on its own name, in a directory beside links to *layout*, *share* and *prog*, which the layouts find next to the binary:

```
./build.sh diag
mkdir -p /tmp/rsdiag && cp out/radscope-diag /tmp/rsdiag/radscope
ln -s $PWD/layout $PWD/share $PWD/prog /tmp/rsdiag
R=/tmp/rsdiag/radscope ASAN_OPTIONS=detect_leaks=0 test/run.sh
```

```
test/validate.sh
```

simulates the detectors for 18 conditions with 1000 false alarms each, which takes some minutes, and writes *doc/validation.tsv*. `radscope bench` measures this computer and wrote *doc/bench.tsv*. *doc/report.md* records the results of all of these.

## VALIDATION

The test suite covers acquisition against the device emulator and Rad Pro's protocol implementation, archive and socket behaviour, statistical functions against worked examples, the language against native commands, and views against stored frames. The release and diagnostic builds recorded on 11 December 2026 each passed 620 checks; one cross-build check was skipped. Detector calibration runs and host benchmarks are in *doc/validation.tsv* and *doc/bench.tsv*.

On 12–13 December 2026, an FNIRSI GC-03 running Rad Pro 3.2/bg with the M4011 tube setting was read in two sessions, the longer lasting 13 h 39 min 57 s. The combined archive contains 106168 successful exchanges and 21412 pulses over 51055 seconds of measured time. The pooled rate is 25.163 CPM, with a 95 % Garwood interval of 24.828 to 25.503 CPM. `char` reports 11 PASS, 0 FAIL and 9 SKIP on the combined archive. These are measurements of acquisition and counting behaviour, not a calibration of the tube.

*doc/report.md* contains the development test and benchmark history; *doc/protocol.md* describes instrument experiments, and *doc/open.md* records outstanding validation and provenance work.

## FILES

```
radscope            the program, made by build.sh
build.sh            builds it, release or diag
src/                the sources, one file per component
layout/             layouts of the console
prog/               programs in the language
share/world.rmap    world map from Natural Earth
share/make.sh       rebuilds it from the Natural Earth files
share/world.sha256  checksums of those files
contrib/station.sh  unattended station
contrib/sms.sh      alert hook: text message through a modem
contrib/push.sh     alert hook: ssh or HTTP
contrib/map.html    draws exported cells in a browser
firmware/           pulse timestamp patch for Rad Pro, its build script
                    and its host harness
test/               test suites, run.sh, validate.sh, stored screens in
                    test/gold/
doc/records.md      record format and keys
doc/stats.md        statistical methods, assumptions, references
doc/accept.md       acceptance thresholds and their reasons
doc/vm.md           the language and the bytecode
doc/view.md         views and their protocol
doc/ui.md           console, layouts, the simple screen
doc/map.md          cells, projections, the .rmap format
doc/station.md      state directory, alerts, scripts
doc/device.md       Rad Pro's pulse path and the firmware patch
doc/savors.md       relation to NASA's SAVORS
doc/protocol.md     experiments for a person with a counter
doc/report.md       what was run, with numbers
doc/decisions.md    choices and their reasons
doc/open.md         outstanding validation and provenance work
notes/              technical writings on the construction
COPYING             the GNU General Public License, version 3
NOTICE              parts from other projects and their licences
```

## NOTES


[Notes on RadScope](notes/notes-on-radscope.pdf) is a technical exposition of the construction and its implementation.

## SEE ALSO

Rad Pro, https://github.com/Gissio/radpro; MARLAP, EPA 402-B-04-001C, chapter 20; Natural Earth, https://www.naturalearthdata.com; tmux(1), socat(1).

## LICENSE

Copyright (C) 2026 Ivan Gaydardzhiev. *radscope* is distributed under the GNU General Public License, version 3 only. See *COPYING*. Parts that come from other projects keep their own licences; see *NOTICE*.
