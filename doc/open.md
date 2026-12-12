# Open

What is untested, unknown or not done, and why.

## Needs hardware

| item | reason |
|---|---|
| everything in `src gc03` on a real GC-03 beyond a first reading | tested against two independent implementations of the protocol, the emulator and the firmware's own `comm.c`; on 11 December 2026 one GC-03 with Rad Pro 3.2 was read for a few minutes, no experiment of `doc/protocol.md` was made |
| `firmware/pulselog.patch` on a device | never installed; timer and interrupt code was compiled, never run |
| `src gps` with a receiver and real PPS | no receiver; tested with recorded sentences, a pseudo-terminal and a file in the format of `/sys/class/pps` |
| battery threshold of `alert` (3.5 V) | chosen; the discharge curve of a GC-03 was not measured |
| `contrib/sms.sh` with a modem | none available; answered by `test/modem.c` |
| `contrib/station.sh` with `/dev/watchdog` | a plain file stood for the device |
| any ARM board | ARM binaries ran under qemu user emulation only: no speed, memory or serial port of a board was measured |
| every experiment in `doc/protocol.md` | none was carried out; `verify` has only ever judged simulated runs |

## References that could not be obtained

| item | state |
|---|---|
| CH32F203 data sheet | not consulted; see `doc/device.md` |
| Currie (1968) | paper not obtained; its table was checked in a reprint by NIST, worked examples come from MARLAP; see `doc/stats.md` |
| ISO 11929 | not obtained; no comparison with its text or examples, no conformity claimed |

## Needs network or other people's systems

| item | reason |
|---|---|
| OpenStreetMap tiles in `contrib/map.html` | no tile was requested; see `doc/map.md` |
| `contrib/push.sh` against a real ssh or web server | not tried; its `wget` branch never ran |
| data of official stations | not used; see `doc/protocol.md` |

## Not done

| item | reason |
|---|---|
| Sixel and Kitty graphics | see `doc/decisions.md` |
| interpolation between map cells | not implemented; unvisited places stay unknown |
| multipolygon relations of OpenStreetMap | counted and skipped by `geo build` |
| `ui`, `state`, `alert` and station scripts under qemu | the console starts itself through `/proc/self/exe`, which needs binfmt support for a foreign program |

## Licences

| item | state |
|---|---|
| lines added by `firmware/pulselog.patch` | written for radscope, applied to Rad Pro (MIT); whether they are offered under GPL-3.0-only or MIT, the licence of Rad Pro, is the author's choice and is not decided |
| font table `font` in `src/views.c` | used by the simple screen; it has no documented source, so its licence cannot be confirmed. Its glyphs appear to equal the widely copied classic 5x7 font, for example in Adafruit GFX's `glcdfont.c`. Not compared with a copy; origin and licence are not established. Open: keep it, attribute it after a comparison, or draw new glyphs |
