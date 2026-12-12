# Report

9 December 2026. Computer: Intel Core i5-3320M, 4 threads, Linux 7.1.5, x86-64. Everything
below was run there. No Geiger counter, GPS receiver, modem, watchdog or ARM board was used.

## Build

`./build.sh` with musl-gcc: static binary, 707784 bytes, no warnings with `-Wall -Wextra`.
`CC=gcc ./build.sh` (glibc) and `./build.sh diag` also build without warnings.

| target | built | executed |
|---|---|---|
| x86-64, musl | yes | all suites |
| x86-64, glibc, sanitizers | yes | all suites |
| x86-64, glibc, static | yes | suite stats only, before the correction described below |
| AArch64, musl | yes | 7 suites under qemu 11.1.3 user emulation, never on a board |
| ARM 32 bit (EABI5), musl | yes | the same |

## Test suite

`test/run.sh`, exit 0, with the Rad Pro sources present:

| suite | passed | failed | skipped |
|---|---|---|---|
| device | 37 | 0 | 0 |
| docs | 35 | 0 | 0 |
| firmware | 13 | 0 | 0 |
| map | 46 | 0 | 0 |
| simple | 88 | 0 | 0 |
| source | 36 | 0 | 0 |
| station | 42 | 0 | 0 |
| stats | 68 | 0 | 0 |
| stream | 43 | 0 | 0 |
| ui | 58 | 0 | 0 |
| view | 79 | 0 | 0 |
| vm | 76 | 0 | 0 |
| sum | 621 | 0 | 0 |

The same with address and undefined behaviour sanitizers (leak detection off): the same numbers,
no report. An earlier run of this kind found a zero-length `memmove` from a null pointer in the
console, another a `qsort` of nothing in `replay -F` of an empty directory; both were corrected.

Under qemu, for both ARM targets: suites stats, vm, stream, map, view, device and source pass
except one check each, restoring the terminal after SIGABRT sent from outside. A program of
five lines shows that qemu ends the emulated process on that signal without calling its
handler; it was not changed to hide this. Console, station, firmware and document suites were not
run under qemu. A simulated hour is identical byte for byte on the three architectures.
The ARM runs were made before the simple screen was added and not repeated.

## Known values

| quantity | expected | source | computed |
|---|---|---|---|
| upper 95 % limit, 0 counts, one-sided | 2.996 | -ln 0.05 | agrees |
| 95 % interval, 10 counts | 4.80 to 18.39 | chi-square relation | agrees |
| critical net count, 108 in 6000 s, sample 3000 s | 14.8 | MARLAP example 20.1 | 14.80 |
| detectable net count, beta 0.05 | 32.3 | MARLAP example 20.5 | 32.31 |
| the same, beta 0.10 | 28.2 | MARLAP example 20.5 | agrees within 0.05 |
| largest count not significant, 4 in equal time | 11 | MARLAP example 20.10 | p(11) = 0.059, p(12) = 0.038 |
| the same, 108 in twice the time | 70 | MARLAP example 20.11 | p(70) = 0.054, p(71) = 0.044 |

Currie (1968) and ISO 11929 were not available, see `doc/stats.md`.

## Detectors

`test/validate.sh`, 240 s, 18 conditions, 1000 false alarms each, 2.0e10 simulated pulses; complete
output in `doc/validation.tsv`. Thresholds are computed, not fitted to simulations; seeds 1001 to
1009 had not been used before. Rates are false alarms per day.

| detector | rate 1/s | ratio | interval s | configured | measured | 95 % interval | delay computed s | measured s |
|---|---|---|---|---|---|---|---|---|
| cusum | 0.5 | 2 | 1 | 0.1 | 0.093 | 0.087 to 0.099 | 56.4 | 56.6 |
| sprt | 0.5 | 2 | 1 | 0.1 | 0.100 | 0.094 to 0.106 | 54.6 | 54.7 |
| cusum | 0.5 | 2 | 0.25 | 1 | 0.993 | 0.932 to 1.056 | 44.2 | 44.3 |
| sprt | 0.5 | 2 | 0.25 | 1 | 0.998 | 0.937 to 1.062 | 42.6 | 42.3 |
| cusum | 0.5 | 1.5 | 1 | 1 | 0.967 | 0.908 to 1.029 | 135.8 | 135.4 |
| sprt | 0.5 | 1.5 | 1 | 1 | 0.956 | 0.897 to 1.017 | 129.9 | 130.3 |
| cusum | 0.5 | 4 | 1 | 0.1 | 0.109 | 0.102 to 0.116 | 10.2 | 10.2 |
| sprt | 0.5 | 4 | 1 | 0.1 | 0.098 | 0.092 to 0.104 | 10.0 | 10.0 |
| cusum | 0.5 | 2 | 10 | 0.1 | 0.101 | 0.095 to 0.107 | 58.2 | 58.3 |
| sprt | 0.5 | 2 | 10 | 0.1 | 0.094 | 0.089 to 0.100 | 56.8 | 56.7 |
| cusum | 0.05 | 2 | 1 | 1 | 0.973 | 0.914 to 1.035 | 322.1 | 320.5 |
| sprt | 0.05 | 2 | 1 | 1 | 1.006 | 0.944 to 1.070 | 306.9 | 306.1 |
| cusum | 5 | 1.3 | 1 | 1 | 1.013 | 0.952 to 1.078 | 42.5 | 42.4 |
| sprt | 5 | 1.3 | 1 | 1 | 1.004 | 0.943 to 1.069 | 40.9 | 40.9 |
| cusum | 5 | 2 | 1 | 0.1 | 0.107 | 0.101 to 0.114 | 7.0 | 7.0 |
| sprt | 5 | 2 | 1 | 0.1 | 0.099 | 0.093 to 0.106 | 6.9 | 6.9 |
| cusum | 50 | 1.1 | 1 | 1 | 1.029 | 0.967 to 1.095 | 36.9 | 37.1 |
| sprt | 50 | 1.1 | 1 | 1 | 1.024 | 0.961 to 1.089 | 35.5 | 35.6 |

All are within the limits of `doc/accept.md` (0.8 to 1.25 for the rate, 10 % for the delay).
Measured over computed rate lies between 0.93 and 1.10; the delay differs by 0.7 % at most. In 3
of 18 cases the computed rate lies outside the 95 % interval of the measurement, where about one is
expected. This can be chance (probability about 0.06); an error of a few percent in the
computation is not excluded.

A fault was found before the validation runs above. A new seed gave 0.125 and 0.086 false alarms per day
where 0.1 was configured. Three more seeds confirmed that it was systematic. The cause was
rounding in the computation of the thresholds; it was replaced (`doc/decisions.md`, 6), and the
suite now contains a comparison that the old computation fails.

The simulation assumes a known constant background. With a real, estimated and varying
background false alarms will be more frequent or rarer than configured.

Dispersion test, runs of 86400 s at 1200 CPM: with constant rate 0 of 10 runs failed a test, with a
sinusoidal drift of 10 % 10 of 10 (1.7e7 pulses each group).

## Performance

`radscope bench -t 10`, complete output in `doc/bench.tsv`. Simulated input.

| command | records/s | peak memory KiB |
|---|---|---|
| src fake | 682800 | not measured |
| merge | 3212000 | 444 |
| stat | 925100 | 524 |
| detect | 2776000 | 1292 |
| run stat.rad | 651300 | 672 |
| cells | 106500 | 27580 |
| alert | 2460000 | 532 |
| view strip | 1791000 | 8612 |

Archive at one poll a second: 30 MiB a day with the real driver and the emulator, extrapolated
from 20 s including the start, hence somewhat too high. The driver used 0.06 % of one core.

Console with data at 60 times real speed; frames are limited by `set fps`:

| layout | size | limit | frames/s | terminal KiB/s | % of one core | memory KiB |
|---|---|---|---|---|---|---|
| monitor | 80x24 | 10 | 9.4 | 3.4 | 4.7 | 5447 |
| monitor | 120x40 | 10 | 9.4 | 6.3 | 5.4 | 5818 |
| monitor | 200x60 | 10 | 9.4 | 10.8 | 5.9 | 6575 |
| monitor | 80x24 | 60 | 43.2 | 9.9 | 9.3 | 5438 |
| monitor | 120x40 | 60 | 43.4 | 9.9 | 10.1 | 5802 |
| monitor | 200x60 | 60 | 43.5 | 29.6 | 14.7 | 6580 |
| survey | 80x24 | 10 | 9.6 | 5.5 | 14.6 | 41220 |
| survey | 120x40 | 10 | 9.7 | 21.6 | 15.4 | 38970 |
| survey | 200x60 | 10 | 9.6 | 34.7 | 17.1 | 38750 |

CPU and memory include all views and sources. Single views as fast as possible, frames/s:

| view | 80x24 | 120x40 | 200x60 |
|---|---|---|---|
| strip | 297 | 281 | 255 |
| hist | 2021 | 1662 | 1164 |
| grid | 225 | 220 | 213 |
| map | 134 | 133 | 129 |

The map was panned over the world map of Natural Earth. No performance was measured on ARM:
emulation says nothing about a board.

## Half an hour in real time

`contrib/station.sh` with the real driver and the emulated counter ran for 1799 s. The emulator
fragmented every 50th answer, delayed every 97th by 300 ms and dropped every 400th. Result: 9
timeouts for 9 dropped answers, 1818 pulses on the counter and 1818 in the archive, no gap, no
restart, no process left after the end. A console was attached and left meanwhile. `verify`
returned FAIL for this run, as it should: 0.74 % of polls without a valid answer in time,
0.1 % are allowed. All its other tests passed or were skipped for lack of data.

## Simple screen

Ten simulated days at each constant level, one seed (7), after two hours at the usual level, polled
every second and looked at every 5 s. Changes are those after the first one; `first` is the time
until the first sentence other than `Same as usual`, `red` until `Much higher`.

| level, times usual | 30 CPM usual: changes, first, red | 15 CPM usual: changes, first, red |
|---|---|---|
| 0 | 0, 40 s | 0, 80 s |
| 0.5 | 0, 490 s | 0, 880 s |
| 0.7, 1, 1.2 | none at all | none at all |
| 1.5 | 9, 81 h | 24, 42 h |
| 1.7 | 4, 91 min | 4, 19 h |
| 2 | 0, 230 s | 0, 50 s |
| 4 | 0, 25 s | 0, 30 s |
| 7 | 2, 5 s, after 8.9 days for a moment | 0, 10 s |
| 10 | 1, 5 s, 115 s | 1, 5 s, 35 s |
| 12 | 1, 5 s, 25 s | 1, 5 s, 20 s |
| 30 | 0, 5 s, 5 s | 0, 5 s, 5 s |

The change at 10 and 12 is the step from yellow to red. The times are single draws, not means.
All states were looked at in tmux at 80x24 with true colour, 16 colours and none, and at 160x50.
`simple-counter` was run with the real driver against the emulated counter, which was also
connected late and disconnected. Nobody without training has tried to read the screen.

## Terminals

Tried: tmux 3.7c and GNU screen 5.0.2, by looking at one layout, and the terminal emulator of
the test suite with `TERM` set to `xterm-256color`, `xterm`, `linux`, `vt100` and `dumb`. Not tried:
a real Linux virtual console, a hardware terminal, any graphical terminal emulator, a slow ssh link.

## 11 December 2026

Same computer. One GC-03 with Rad Pro 3.2 was read for a few minutes with `src gc03`; only
`GET` requests were sent. No experiment of `doc/protocol.md` was made, and no number from that
reading is given here.

`./build.sh` with musl-gcc: static binary, 703824 bytes, no warnings. `test/run.sh`, exit 0,
with the Rad Pro sources present but without an ARM compiler:

| suite | passed | failed | skipped |
|---|---|---|---|
| device | 37 | 0 | 0 |
| docs | 38 | 0 | 0 |
| firmware | 9 | 0 | 1 |
| map | 46 | 0 | 0 |
| simple | 88 | 0 | 0 |
| source | 36 | 0 | 0 |
| station | 42 | 0 | 0 |
| stats | 68 | 0 | 0 |
| stream | 43 | 0 | 0 |
| ui | 58 | 0 | 0 |
| view | 79 | 0 | 0 |
| vm | 76 | 0 | 0 |
| sum | 620 | 0 | 1 |

The skipped check is the build for Cortex-M3, which needs `arm-none-eabi-gcc`. The same suite
against `./build.sh diag`, set up as in `readme.md`, with leak detection off: the same numbers,
no report.

## Unverified

- Everything that needs hardware: `doc/open.md` lists it, `doc/protocol.md` says how to do it.
- The pulse timestamp firmware has never been executed on a chip.
- Accuracy, sensitivity, dead time and energy response of any counter.
- Long operation: the longest run in real time was 30 minutes. Days were only simulated at high
  speed or replayed.
- `contrib/push.sh` with real servers; `contrib/map.html` with real tiles.
- Conformity with any standard.
