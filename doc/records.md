# Records

Everything that flows through radscope is a stream of records. This document is
the contract; `src/util.c` implements it and the `schema` table there must match
the key table below (`radscope keys` prints the compiled table, and the test
suite compares it with this file).

## Line format

One record per line, terminated by `\n`:

	<time>\t<source>\t<key>\t<value>\t<value>...

- `time` is UNIX time in UTC with exactly three decimals, e.g.
  `1700000000.250`. Internally it is a signed 64-bit count of milliseconds; no
  floating point is involved. Negative times are valid and are written with a
  leading `-`.
- `source` names the producer (`gc03`, `fake`, `gps`, or the name given with
  `-n`). Two devices must be given two names.
- `key` names the kind of record. Key and source match `[A-Za-z0-9_.:+-]+`.
- Values are separated by single tabs. An empty value is an empty string
  between tabs. A value that is *unknown* is written `-`. `-` is never read as
  zero: numeric access yields not-a-number.
- In the language and in view options, fields are numbered as in awk: `$1`
  time, `$2` source, `$3` key, `$4` the first value.

Limits: a line is at most 4096 bytes including the newline and has at most 64
fields. Longer input lines are not split or truncated into plausible records:
they are counted and reported as `bad` (below).

## Escaping

Inside a value the following bytes are escaped: tab `\t`, newline `\n`,
carriage return `\r`, backslash `\\`, and any other byte below 0x20 or equal
to 0x7f as `\xHH` (two lower-case hex digits). Bytes from 0x80 are passed
unchanged. An unknown escape is kept literally. Escaping is reversible for
every byte string.

A line beginning with `!` is never a record; that prefix is reserved for the
control lines of the view protocol (`doc/view.md`).

## Order

A stream is sorted by time, not strictly: equal times are allowed and keep the
order of arrival. `merge` orders by time, then by position of the source on the
command line, then by arrival. Consumers may rely on this.

When `merge` runs with a timeout and a source stays silent past it, the other
sources are released and a `gap` with reason `late:<source>` is emitted for the
silent one. A record that afterwards arrives with a time before the last
released time cannot be put back in order; it is emitted as a `late` record
which carries the complete original line, escaped. Nothing is dropped.

## Units

| quantity | unit | representation |
|---|---|---|
| time of day | ms since the epoch, UTC | int64, printed as seconds with 3 decimals |
| monotonic time | us since an arbitrary origin, per host boot | int64 |
| durations in records | us | int64 |
| pulse counter | pulses, modulo 2^32 | uint32 |
| pulse tick | 1 us device timer ticks, modulo 2^32 | uint32 |
| rate | counts per minute (CPM) | decimal |
| dose rate | uSv/h, always an estimate | decimal |
| latitude, longitude | degrees, WGS84 | decimal, 7 places |

1 CPM = 1/60 count per second. Rates are always pooled pulses divided by pooled
seconds.

## Keys

| key | values |
|---|---|
| session | id mode driver dev period_us |
| raw | seq mono_us lat_us req resp st |
| cfg | name value unit |
| id | hw sw dev |
| count | seq n mono_us lat_us |
| devrate | seq cpm |
| dpc | n us st from to |
| reset | old new from to |
| dup | seq n |
| gap | t0 t1 reason |
| bat | volts |
| devtime | dev off_ms |
| poll | polls p50_us p99_us max_us missed dup timeouts |
| dlog | sess devt n |
| dlogend | st records sessions |
| pulse | seq tick mono_us ticks age_us |
| pdrop | n total |
| fix | lat lon alt sats hdop q clock |
| stat | n us cpm lo hi conf verdict in |
| sdt | n us cpm lo hi tau_us model in |
| dose | usvh lo hi sens st in |
| base | n us cpm lo hi st in |
| det | kind s h r0 ratio st in |
| alert | kind sev text in |
| hb | up_s recs gaps alerts |
| cell | row col lat lon size n us days cpm lo hi gp gplo gphi verdict in |
| unloc | n us reason in |
| label | key names |
| late | rec |
| lost | n reason |
| bad | n reason |
| disk | st bytes |
| recover | bytes |
| diag | who msg |
| draw | op a b c d e f |
| note | text |

`radscope src cmd` and programs may emit any other key. A `label` record gives
field names for a key at run time: `names` is a comma-separated list.

### Acquisition

- `session` starts every acquisition. `id` is a random 64-bit hex identifier
  (seeded and therefore reproducible for simulated sources), `mode` is `live` or
  `sim`. A device whose hardware id contains the word `simulator` is recorded as
  `sim`. Replayed data keeps its original records unchanged, so that replay is
  bit-identical; the fact that a stream is a replay is a property of the source
  specification and is shown by the console, not written into the data.
- `raw` is one protocol exchange exactly as seen: request and response bytes,
  escaped, the sequence number within the session, host monotonic time at which
  the request was sent, latency until the complete response, and `st`, one of
  `ok`, `error` (the device said ERROR), `timeout`, `corrupt` (not a valid
  response), `stale` (bytes that
  belong to no request), `closed` (the link was lost), `open` (it is back). Responses longer
  than 2048 bytes are written as several `raw` records with `st` `part`,
  followed by the last one with the final status.
- All other `gc03` records are derived from `raw` records by one function.
  `radscope derive` applies the same function to an archive and must reproduce
  them byte for byte.
- `count` is the value of the lifetime counter. Its time is estimated as the
  midpoint of request and response.
- `dpc` is the pulse increment between two `count` records: `n` pulses in `us`
  microseconds of *monotonic* time, ending at the record's time. `st` is `ok` or
  `wrap`. `from` and `to` are the sequence numbers of its inputs.

### What the absence of a number means

| situation | representation |
|---|---|
| no pulses were observed during an interval | `dpc` with `n` 0 |
| counter overflow | `dpc` with `st` `wrap`, increment by unsigned 32-bit subtraction |
| counter reset | `reset`, and a `gap` with reason `reset` for the interval; no `dpc` |
| a poll failed, the next succeeded | `raw` with the failure; the next `dpc` spans both intervals. No pulses are lost because the counter is cumulative; only time resolution is |
| device gone | `gap` with reason `disconnect`, `t0` last good count, `t1` first good count afterwards. If the same device returns with a plausible counter the increment is also given as one `dpc`, since it is a real measurement of that interval; otherwise there is none |
| the same response delivered twice | `dup`; not counted |
| late delivery | `late`, see above |
| queue overflow at a subscriber | `lost` with the number of records |
| value unavailable | `-` |

Overflow against reset: let `d = (uint32)(new - old)`. If `new < old` and `d` is
no more than `limit * dt + 100`, where `limit` is 20000 counts per second, it is
an overflow. If `new < old` and `d` is larger, it is a reset. If `new >= old` and
`d` exceeds the same bound it is also treated as a reset (somebody set the
counter). A reset that happens to land inside the plausible range cannot be
recognised from the counter; this is a limitation of the protocol.

The limit is an assumption: Rad Pro reports a dead time, and for no supported
tube is a sustained rate of 20000/s possible with dead times of 50 us or more.

A `gap` record is written when the gap *ends* (its time is `t1`), or, by `merge`
and by the live station, when a timeout expires, in which case `t1` is the time
of writing and further `gap` records extend it.

### Pulse timestamps

`pulse` carries the device tick (`tick`, 32-bit) and the host monotonic time of
the response which delivered it (`mono_us`) together, plus `ticks`, the tick
unwrapped to 64 bits, and `age_us`, how long before the response it happened. The
record's time is the time of delivery, which keeps the stream sorted; the pulse itself
occurred `age_us` earlier. Intervals must be computed from `ticks`, never from record
times. `pdrop` reports `n` events lost between
the pulse record before and the one after it: counted by the firmware but not stored
(`total` is then the running total of the device) or lost on the link (`total` is `-`). Pulse records are only ever produced from
timestamps taken by the device (or by `src fake -P`, marked `sim`). They are
never synthesised from `count`.

### Derived records

Every derived record names its inputs in its last value `in`, as
`<key>:<source>` with further inputs joined by `,`.

Verdicts, and no other words:

- `insufficient`: too little data for a statement, or no background is known
- `background`: not distinguishable from the measured background, with enough
  data that a doubling of the background would have been noticed
- `elevated`: above the measured background at the stated error probability
- `confirmed`: map cells only; `elevated` independently on at least two
  different UTC days

There is no verdict about safety.

`base` status: `learning`, `ok`, `held` (current data disagree with the baseline
and are being kept out of it), `drift` (the tracked baseline has moved
significantly from the one first learned).

`dose` status: `estimate`, or `unavailable` with `-` for every number when the
device gave no sensitivity.

`cfg` names are the protocol property names. `tubeDeadTime` is labelled with unit
`s(bound)` because Rad Pro documents it as an upper bound obtained from the
shortest interval seen; `tubeDeadTimeCompensation` has unit `s`.

## Archives

`radscope log <dir>` writes `<dir>/YYYY-MM-DD.tsv`, the UTC date being that of
the record, opened append-only. Files are never rewritten. If a file does not end
in a newline when it is opened (power loss), a newline and a `recover` record
with the length of the damaged line are appended, the damaged bytes stay.
