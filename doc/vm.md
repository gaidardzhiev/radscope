# The language and its machine

A program is a list of rules run against a record stream (`doc/records.md`).
`radscope run prog.rad < stream` compiles and runs it, `radscope c prog.rad -o
prog.rvm` compiles it to a bytecode file, `radscope c -d prog.rad` disassembles.
`run` accepts either; it looks at the first four bytes.

## Example

	var n = 0;
	var us = 0;
	key == "dpc" { n += $n; us += $us; }
	every 60 {
		if (us > 0)
			emit("rate", n, us, fmt("%.2f", n * 6e7 / us),
				fmt("%.2f", plo(n, 0.95) * 6e7 / us),
				fmt("%.2f", phi(n, 0.95) * 6e7 / us));
		n = 0; us = 0;
	}

## Grammar

	program  = { item } .
	item     = "var" name [ "=" [ "-" ] number ] ";"
	         | "arr" name "[" number "]" ";"
	         | "budget" number ";"
	         | "fn" name "(" [ name { "," name } ] ")" block
	         | "begin" block | "end" block
	         | "every" number block
	         | [ expr ] block .
	block    = "{" { stmt } "}" .
	stmt     = block
	         | "var" name [ "=" expr ] ";"
	         | "if" "(" expr ")" stmt [ "else" stmt ]
	         | "while" "(" expr ")" stmt
	         | "for" "(" [ simple ] ";" [ expr ] ";" [ simple ] ")" stmt
	         | "break" ";" | "continue" ";" | "next" ";"
	         | "return" [ expr ] ";"
	         | simple ";" | ";" .
	simple   = name asg expr | name "[" expr "]" asg expr | expr .
	asg      = "=" | "+=" | "-=" | "*=" | "/=" .
	expr     = or [ "?" expr ":" expr ] .
	or       = and { "||" and } .
	and      = cmp { "&&" cmp } .
	cmp      = sum [ ( "==" | "!=" | "<" | "<=" | ">" | ">=" | "~" ) sum ] .
	sum      = term { ( "+" | "-" ) term } .
	term     = unary { ( "*" | "/" | "%" ) unary } .
	unary    = ( "-" | "!" ) unary | power .
	power    = primary [ "^" unary ] .
	primary  = number | string | "(" expr ")" | field | name
	         | name "[" expr "]" | name "(" [ expr { "," expr } ] ")" .
	field    = "$" ( number | name | "(" expr ")" )
	         | "@" ( number | name | "(" expr ")" ) .

Comments run from `#` to the end of the line. Strings are written in double quotes
with `\n`, `\t`, `\\`, `\"`. Numbers are decimal with optional fraction and
exponent.

## Values

There are numbers (IEEE double) and strings. Variables and array elements hold
numbers only. Strings exist as literals, fields, `key`, `src` and the results of
`fmt` and `verdict`; they can be compared with `==`, `!=` and `~` (contains) and passed to functions
which take strings. Using a string where a number is needed aborts the invocation.

`$4` is field 4 as a number, `@4` the same field as a string. `$name` looks the
name up in the labels of the record's key, from the table in `doc/records.md` or
from a `label` record seen earlier. A missing or non-numeric field is NaN as a
number and empty as a string. An unknown measurement is therefore NaN, and NaN is
contagious; it compares false with everything, and `isnan()` tests for it. A
condition which is NaN counts as false.

Predefined: `time` (seconds since the epoch, of the record or of the timer tick),
`key`, `src`, `nf` (number of fields).

Names introduced with `var` at top level are global. Inside a function or action,
`var` introduces a local visible to the end of the enclosing block. Assigning to
an undeclared name is a compile error. Arrays are global, zeroed at start, and of
fixed size; an index is truncated toward zero, and one out of range aborts the
invocation. `-v name=value` on the command line replaces the initial value of a
global.

The language is Turing complete up to its finite memory: it has loops, recursion
and arrays. Every invocation is nevertheless finite, see below.

## Events

1. `begin` actions, once, before the first record. `time` is NaN.
2. For each record: first every timer tick that lies at or before the record's
   time, in order of time and then of position in the program; then the rules in
   program order. `next` skips the remaining rules for this record.
3. `end` actions, after the last record, with the time of the last record.

`every s` ticks at multiples of `s` seconds of *data time* since the epoch,
starting with the first multiple after the first record. No clock is ever
read, so a replay at any speed gives the same output. If more than 100000 ticks of
one timer would be due between two records the excess is skipped and reported.

A record whose time equals the tick is processed after the tick: the interval
belonging to a tick at T is closed on the left and open on the right.

## Budget and limits

Each invocation (one rule on one record, one tick, one `begin` or `end` action)
may execute a fixed number of instructions: 100000 by default, `budget n;` in the
program, `-b n` on the command line, the latter winning. On exhaustion, or on any
run-time error, that invocation is aborted, a `diag` record is written into the
output, and execution continues with the next event. Effects made before the abort
(assignments, emitted records) remain.

| limit | value |
|---|---|
| operand stack | 1024 values |
| call depth | 64 |
| globals | 256 |
| locals per function | 64 |
| arrays / elements in total | 64 / 1048576 |
| instructions in a program | 65536 |
| constants | 4096 |
| functions, rules | 128 each |
| temporary string space per invocation | 65536 bytes |
| records emitted per invocation | 10000 |
| entries in one sliding window | 65536 |
| instances of each kind of statistical state | 16 |

## Built-in functions

Angles in radians. `id` is a constant 0..15 which selects one of sixteen
independent instances of the state in question.

Mathematics: `abs ceil floor round int sqrt exp ln log10 sin cos tan` (one
argument), `atan2(y,x) pow(x,y) min(a,b) max(a,b) isnan(x) nan()`.

Statistics, the same code as the native commands use:

| function | result |
|---|---|
| `ppmf(k,mu) pcdf(k,mu)` | Poisson probability of k, of at most k |
| `pquant(p,mu)` | smallest k with `pcdf(k,mu) >= p` |
| `plo(n,c) phi(n,c)` | Garwood limits for the mean at two-sided confidence c |
| `gamp(a,x) gamq(a,x)` | regularised incomplete gamma functions P and Q |
| `gaminv(p,a)` | x with P(a,x) = p |
| `chi2q(p,df) normq(p)` | quantiles |
| `betai(a,b,x)` | regularised incomplete beta function |
| `pratio(n,t,n0,t0)` | one-sided exact conditional p-value for rate n/t above n0/t0 |
| `crit(n0,t0,t,alpha)` | decision threshold for the net rate |
| `dlim(n0,t0,t,alpha,beta)` | detection limit for the net rate |
| `dtcorr(r,tau,p)` | rate r in 1/s corrected for dead time tau in s, paralyzable if p |
| `verdict(n,us,n0,us0,alpha)` | verdict string |
| `cusumh(r0,ratio,dt,far)` | CUSUM threshold; r0 in 1/s, dt in s, far per day |
| `sprth(r0,ratio,dt,far,beta)` | upper SPRT threshold |

Stateful:

| function | effect and result |
|---|---|
| `ssum(id,x,w)` | add x to a sliding window of w seconds, return its sum. The window holds entries with time in (now-w, now] |
| `scnt(id)` | number of entries in that window |
| `tsum(id,x,w)` | add x to the tumbling window [k w, (k+1) w) containing now, return its sum so far |
| `tcnt(id) tprev(id)` | entries in the current window; sum of the previous window, NaN if it had no entries |
| `base(id,n,us)` | feed a count to the baseline estimator, return the baseline in 1/s, NaN while learning |
| `basecfg(id,learn,win)` | restart the estimator with these times in seconds; defaults 3600 and 86400 |
| `basen(id) baseus(id) basest(id)` | pooled counts and time behind it; state 0 learning, 1 ok, 2 held, 3 drift |
| `cusum(id,n,us,r0,ratio,h)` | update, return 1 on alarm (the statistic then restarts at 0), else 0 |
| `sprt(id,n,us,r0,ratio,beta,h)` | the same for the repeated sequential probability ratio test |
| `stats(id) statp(id)` | value of the CUSUM and of the SPRT statistic after the last update, before any restart |

Geography: `cellrow(lat,size) cellcol(lat,lon,size) celllat(row,size)
celllon(row,col,size) gdist(lat1,lon1,lat2,lon2)`, see `doc/map.md`.

Strings: `fmt(f, ...)` with the conversions `d i u x f e g s c %` and flags, width
and precision as in C; a number is converted to an integer for `d i u x c`.

Output: `emit(key, ...)` writes a record with the current time and the source name
of the program (`-n`, default `run`); numbers are written as integers when integral
and below 1e15, otherwise with ten significant digits, NaN as `-`. `alert(kind, sev, text)` writes an
`alert` record. `draw(op, ...)` writes a `draw` record for the `canvas` view.
`print(...)` writes its arguments separated by tabs, without time and source, to
standard output. `pass()` copies the current input record to the output.

## Machine

A stack machine with tagged values (number or string). An instruction is 32 bits:
the low 8 bits are the opcode, the high 24 bits a signed operand `a`.

| op | name | effect |
|---|---|---|
| 0 | halt | end of invocation |
| 1 | num a | push numeric constant a |
| 2 | str a | push string constant a |
| 3 | pop | drop the top |
| 4 | dup | duplicate the top |
| 5 | ldg a / 6 stg a | load, store global a |
| 7 | ldl a / 8 stl a | load, store local a of the current frame |
| 9 | lda a | pop index, push element of array a |
| 10 | sta a | pop value, pop index, store |
| 11 | fld | pop field number, push as number |
| 12 | sfld | pop field number, push as string |
| 13 | fldn a / 14 sfldn a | the same by name, string constant a |
| 15 | tim | push current time |
| 16 | nf | push number of fields |
| 17-22 | add sub mul div mod pow | pop b, pop a, push a op b |
| 23 | neg / 24 not | |
| 25-30 | eq ne lt le gt ge | push 1 or 0; eq and ne also on two strings |
| 31 | has | pop strings b, a; push 1 if a contains b |
| 32 | jmp a | continue at instruction a |
| 33 | jz a | pop, jump if false |
| 34 | andj a | if the top is false replace it by 0 and jump, else pop |
| 35 | orj a | if the top is true replace it by 1 and jump, else pop |
| 36 | call a | call function a; its arguments are on the stack |
| 37 | ret | pop the result, drop the frame, push the result |
| 38 | bi a | built-in: function number a & 255, argument count a >> 8 |
| 39 | next | end this rule and skip the remaining rules |
| 40 | bool | replace the top by 1 or 0 |

A frame's locals live on the operand stack; a function declares how many it needs.

### Bytecode file

All integers little-endian. `RSVM`, u16 version (1), u16 reserved, u32 budget, then
u32 counts of: numeric constants, string constants, globals, arrays, functions,
rules, instructions. Then the sections in this order: numeric constants as IEEE
binary64; strings as u16 length and bytes; globals as binary64 initial value, u8
name length and name; arrays as u32 size; functions as u32 entry, u16 parameters,
u16 locals; rules as u8 kind (0 begin, 1 end, 2 timer, 3 rule), u32 entry, u16
locals, binary64 period; instructions as u32.

The loader checks every count against the limits above and every operand against its
section, and the machine checks types, stack bounds and instruction pointer at run
time. A damaged file is rejected or aborts invocations; it cannot read or write
outside the machine.
