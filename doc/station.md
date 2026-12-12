# Station

A station is a pipeline of ordinary processes. `contrib/station.sh` starts two of them:

	source | radscope log DIR | radscope serve SOCK
	radscope sub -w SOCK | radscope stat -A | radscope detect -A | radscope alert -A -- HOOK | radscope state -q DIR

The first measures and archives. The second evaluates and can fail, be stopped or be
changed without loss of data. Consoles attach to the socket or the archive (`doc/ui.md`).

## State directory

`radscope state DIR` keeps six files. Each is written under another name and renamed, so
a reader sees the old or the new contents. Lines are a name, a tab and values.

| file | names | written |
|---|---|---|
| `rate` | time cpm lo hi conf pulses us | with each `stat` record |
| `verdict` | time verdict | with each `stat` record |
| `baseline` | time cpm lo hi pulses us state | with each `base` record |
| `position` | time lat lon alt sats hdop clock | with each `fix` record |
| `alert` | lines of time, kind, severity, text; newest first, ten at most | with each `alert` record |
| `health` | written, state, records, last, battery, one `source` line each | every 10 s (`-i`) and at the end |

`state` in `health` is `ok`, `silent` (a source gave nothing for 30 s, `-g`), `nodata` or
`ended`. A file that does not exist means that there was no such record. A crash leaves the
files as they were: judge by `written`, which is the clock of the computer, whether they
are current. `position` is as private as the track itself.

## Alerts

`radscope alert` writes `alert` records with kind, severity, text and source.

| kind | severity | when |
|---|---|---|
| `lost` | alarm | nothing from a source for 30 s (`-g`) |
| `back` | info | it returned |
| `gap` | warn | a `gap` record: an interval without measurement |
| `detect` | alarm | a sequential detector of `detect` crossed its threshold |
| `battery` | warn | below 3.5 V (`-b`); again only after it rose by 0.1 V |
| `range` | warn | a parameter of the detector left the range given with `-p` |
| `config` | warn | a parameter of the detector changed |
| `nopulse` | alarm | no pulse for so long that the probability at the learned background is below 1e-9 |
| `disk` | alarm | the archive could not be written for a while |
| `end` | alarm | the stream of a live source ended |

3.5 V and 30 s are choices, not properties of the GC-03; its battery curve was not
measured. While the disk is full nothing passes `log`, so the first sign is `lost`; `disk`
follows when writing works again. An alert says that something is worth looking at. A
`detect` alert means that the counting rate rose, not why, nor what it means for health.

`hb` records every hour of stream time (`-H`) show that the evaluation is running. After
a jump of the clock there is one, not one for each missed hour.

## The hook

`alert ... -- command args` runs the command with four more arguments: kind, severity,
UNIX time, text. They are passed as arguments, never through a shell.

- It runs only for live sources, unless `-f` is given: replaying an archive sends nothing.
- One at a time, 60 s at most (`-t`), three attempts, then a `diag` record.
- The same kind and source is passed on once in 600 s (`-q`); the next message says how
  many were held back. The records are always written.
- 64 wait at most; more are counted and reported on standard error.
- The stream never waits for it.

Nothing is sent anywhere unless you give a hook. Alert texts hold no coordinates.
A station that has lost power or its network cannot report that. Have the receiving side
expect a heartbeat (`-B` passes them to the hook) and raise the alarm if none comes.

## contrib/station.sh

`station.sh` runs in the foreground until SIGTERM, for use from init, runit or a systemd
unit. `station.sh check` prints the health and returns 0 only if it is `ok` and current.
Settings are environment variables:

| variable | default | meaning |
|---|---|---|
| `RS` | `radscope` | the program |
| `RS_DIR` | `/var/lib/radscope` | archive |
| `RS_RUN` | `/run/radscope` | `sock` and `state/` |
| `RS_SRC` | `radscope src gc03 /dev/ttyACM0` | shell command of the source |
| `RS_STAT`, `RS_DETECT`, `RS_ALERT` | none | options of these commands |
| `RS_HOOK` | none | command for alerts with its first arguments, in shell syntax |
| `RS_WATCHDOG` | none | watchdog device, e.g. `/dev/watchdog` |
| `RS_STALE` | 60 | seconds without a new `health` after which evaluation is restarted |
| `RS_REBOOT` | 600 | seconds after which the watchdog is no longer fed |
| `RS_WAIT` | 60 | longest pause between restarts; they begin at 1 s and double |

A part that ends is started again. After a restart the evaluation gets the history of
the socket and learns its baseline from that. It needs `setsid` (util-linux or BusyBox).

Opening a watchdog device arms it: the computer reboots if the script is killed with
SIGKILL or hangs. Therefore it is used only if named. An unplugged counter does not cause
a reboot, since `health` is still written. On SIGTERM the script writes `V`, which disarms
the watchdog unless the kernel was built with `nowayout`.

## contrib/sms.sh

	RS_HOOK='/opt/radscope/contrib/sms.sh /dev/ttyUSB2 +46700000000'

Sends a text message in text mode (`AT+CMGF=1`, `AT+CMGS`), at most 160 characters, others
than ASCII replaced by blanks. The time in the message is the time of sending. The SIM
must need no PIN; the script never enters one. Messages may cost money; `-q` limits them.

## contrib/push.sh

	RS_HOOK='/opt/radscope/contrib/push.sh ssh me@host'
	RS_HOOK='/opt/radscope/contrib/push.sh http https://host/path'

Sends time, kind, severity and text as one line: by ssh appended to `radscope-alerts` in
the home directory there, or as the body of a POST request with `curl`, else `wget`. ssh
needs a key without a passphrase and a known host key; restrict that key on the host.

## What was tested

| script | status | how |
|---|---|---|
| `station.sh` | SIMULATION_VERIFIED | simulated source; parts killed with SIGKILL; untested with a real watchdog device: a plain file stood for it |
| `sms.sh` | SIMULATION_VERIFIED | untested with a modem: a program of the test suite answered the commands |
| `push.sh` | IMPLEMENTED | untested against a server: `ssh` and `curl` were replaced by scripts that record their input; the `wget` branch never ran |

## Losses and recovery

| event | behaviour |
|---|---|
| slow or dead reader of `log` | no effect on the archive; the copy is read back from the archive |
| slow reader of `serve` | gets a `lost` record with the number of records missed |
| disk full | `log` keeps 1 MiB, then holds back its input; retries each second; writes a `disk` record |
| source held back by a full disk | the counter of the device goes on; the next `count` record covers the whole time |
| power loss | at most the time between two fsync calls is lost, 10 s by default; a damaged last line is kept, closed and followed by a `recover` record |
| clock set | times of records follow the clock; intervals come from the monotonic clock |
