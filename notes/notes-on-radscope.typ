#set document(title: "Notes on RadScope", author: "Ivan Gaydardzhiev")
#set page(paper: "us-letter", margin: (x: 1.35in, y: 1.2in), numbering: "1")
#set text(font: "New Computer Modern", size: 10.5pt, lang: "en")
#set par(justify: true, leading: 0.62em, first-line-indent: 0pt, spacing: 0.9em)
#set heading(numbering: "1.")
#show heading.where(level: 1): it => {
  v(1.1em, weak: true)
  text(size: 11.5pt, weight: "bold", it)
  v(0.5em, weak: true)
}
#show raw: set text(font: "DejaVu Sans Mono", size: 8.4pt)
#show raw.where(block: true): it => block(
  inset: (left: 1.2em, y: 0.3em),
  width: 100%,
  it,
)

#align(center)[
  #v(0.3em)
  #text(size: 16pt, weight: "bold")[Notes on RadScope]
  #v(0.6em)
  #emph[by] \
  Ivan Gaydardzhiev \
]

#v(1.2em)

#align(center)[#text(weight: "bold", size: 10pt)[ABSTRACT]]
#pad(x: 2.2em)[
  #text(size: 9.8pt)[
  RadScope is a programmable, stream-oriented instrument for radiation measurement and the examination of scientific observations. It consists of a set of commands for Linux, written in C99, which communicate through a common record representation. It acquires measurements from a Geiger counter, reconstructs observations from instrument exchanges, computes counting statistics and sequential tests, and associates measurements with geographical positions. A small language, compiler and stack machine permit further operations upon a stream. The graphical machinery draws scientific figures in a character terminal; a multiprocess console arranges the figures in panes with independent or related time controls. The same acquisition and evaluation commands form an unattended station. These notes describe the representation, the numerical and programmable machinery, the terminal and geographical systems, and the arrangement of the processes.
  ]
]

#v(0.8em)

= Introduction

RadScope was written for the FNIRSI GC-03 Geiger counter running Rad Pro firmware. The counter supplies the number of pulses registered by its tube, together with information concerning the instrument itself. A computer may obtain these quantities by addressing the instrument through its serial interface. The operation of the computer is not confined to the quantities which appear on the counter's own display.

The program obtains successive readings of the cumulative pulse counter and determines the number of pulses and the measured duration between them. The pair is the elementary counting measurement. A rate, its statistical interval, and a comparison with another rate may all be calculated from such pairs. The original communication, the counting measurements, and the results of their examination have a common external representation.

RadScope is one executable with several points of entry. Its commands read and write streams of records. A stream may be produced by a measuring device, another command, a recording, or a program written in the language supplied with RadScope. An operation which accepts records can therefore be used in several arrangements without being altered to suit each arrangement.

```sh
radscope src gc03 /dev/ttyACM0 | radscope stat
```

The source in this example deals with the instrument; `stat` deals with the measurements. Another process can draw the observations or the results. An acquisition process may continue to run when the graphical console is absent. A console can also be constructed without an attached counter, since the source and the interpretation of its records are separate operations.

= Structure

The main implementation consists of C source files under `src/`. The command table in `main.c` associates names with C functions. `util.c` supplies the common record representation, stream input, time arithmetic, escaping, process and socket operations, and random-number routines. The acquisition commands are in `src.c`, and the instrument emulator is in `emu.c`. `pipe.c` contains the commands for retaining, combining, transporting and replaying streams.

The mathematical routines and statistical commands are in `stats.c`; instrument characterisation is in `chr.c`. The language is implemented in `vm.c`. `term.c` supplies a framebuffer and terminal driver, while `views.c` implements the figures which are drawn upon it. `geo.c` supplies the geographical operations and map representation. The console is in `ui.c`, and `state.c` implements station state and alerts. `bench.c` contains the measurement of the program's computational performance.

The executable is built by a POSIX shell script. The release build uses a C99 compiler, the C library and its mathematical functions. The script selects musl-gcc when available, otherwise GCC, and links statically. The diagnostic build uses additional compiler diagnostics and the address and undefined-behaviour sanitisers.

```sh
./build.sh
CC=gcc ./build.sh
./build.sh diag
```

The dispatcher recognises both the first argument of `radscope` and the name by which the executable is invoked. A link named `radscope-stat`, for example, enters the statistical command directly. The names of the views are also recognised by the dispatcher. The executable consequently supplies a collection of commands without requiring a separate binary for each.

= Records and streams

A record consists of a time, a source name, a key, and a sequence of values. The key identifies the meaning of the values. The first three fields are common to every kind of record; the remaining fields belong to its particular kind.

```
time    source    key    value ...
```

Fields are separated by tabs, and a newline terminates the record. Control characters in values are escaped. A record is limited to 4096 bytes including the terminating newline, and the internal representation permits up to 64 fields. `struct rec` contains an integer time, an array of pointers to the fields, the original line and a buffer in which the fields are separated. `struct lr` maintains the state of a buffered reader. These two structures suffice for most of the input paths in the program.

The schema is a table of keys and their field names. A consumer which requires the number of counts in a `dpc` record may refer to the field by its name rather than its position. The `keys` command prints the schema. The same names are available in the language and in the expressions used by the views. A `label` record can introduce names for fields of other records.

A stream can contain several kinds of record. `session` identifies an acquisition; `raw` represents an exchange with an instrument; `count` carries a cumulative count; `dpc` carries a count increment and duration. `gap` describes an interruption in observation or communication. A cumulative count may still account for the interval if the same counter continues across the interruption. `stat`, `base` and `det` carry the results and state of statistical procedures. `fix` carries a geographical position, and `cell` the quantities associated with an area. `diag` carries a diagnostic in the same representation as the other records.

A hyphen represents an unknown field. In numerical examination it becomes a missing value rather than the number zero. A count of zero in a measured interval is a valid observation, whereas the absence of a measurement supplies no such count. The distinction is maintained by the statistical commands, the language and the views.

== Time

Record time is represented internally as an integer number of milliseconds from the UNIX epoch and externally as seconds with three decimal places. Durations used in counting measurements are represented in microseconds. The two quantities serve different purposes: one orders records and relates sources; the other determines the exposure associated with a count.

The acquisition code maintains a correspondence between the monotonic clock of the host and its clock of day. `struct clk` holds the offset and the state used to adjust it. A change to the clock of day need not become a change to the measured duration between successive readings. Backward changes are treated so that observation times can continue from the monotonic clock.

Record time also supplies the time of the language, the statistical windows and the figures. Commands concerned with transport or the condition of a live process may additionally require the clock of the computer. These are separate uses of time.

= Acquisition

The principal acquisition procedure, `src gc03`, opens the serial interface of a Rad Pro instrument and issues requests for its identity, configuration, cumulative counter and other available quantities. A normal acquisition sends read requests. The replies can arrive in fragments; the driver assembles them and checks them against the request in progress.

The state of the driver is held in `struct gc`. It includes the preceding counter reading, the time and sequence of that reading, the identity of the device, the polling period, and the state used when reading the instrument's log or pulse extension. A raw exchange carries its request, response, sequence number, monotonic time, latency and status. Derived records are produced by interpreting this representation.

== Cumulative counts

Let two readings of the counter be $c_0$ and $c_1$, with a measured duration $u$ in microseconds between them. The increment is obtained by unsigned subtraction in the counter's 32-bit representation:

$ n = (c_1 - c_0) op("mod") 2^32. $

The arithmetic permits a wrap of the counter to be represented by an ordinary count increment. `dcalc` distinguishes a plausible increment from one interpreted as a reset, using the elapsed time and a bound on the possible rate. A reset begins a new interval of observation and is represented separately. The distinction depends upon the counter's behaviour: a reset that has the appearance of a plausible increment cannot be identified by the arithmetic alone.

A `dpc` record contains the increment, the elapsed time, the status and the sequence identifiers of the readings from which it was obtained. If a poll is unsuccessful and the next valid reading belongs to the same continuing counter, the next increment covers a longer interval. The resolution in time has changed, but the cumulative count can still supply the pulses registered during that interval.

The raw reply is produced before its interpretation. The live driver and `derive` call the same derivation machinery. `derive` reads the exchanges and reconstructs their associated records. Completion of a stream also permits it to finish an outstanding group of polling statistics. The representation thereby gives the acquisition procedure an input which can be retained independently of the connection to the instrument.

== Other sources

`src gps` reads NMEA 0183 sentences, with pulse-per-second timing where available. Positions are represented by `fix` records with latitude, longitude, altitude and the available quality and clock information. `src gpx` supplies positions from GPX tracks. These sources use the same record times as the counting instrument, allowing their streams to be combined.

`src cmd` adapts the output of an ordinary command to records. The interpreter and figures can operate upon these records by means of their fields and expressions. `src fake` is a deterministic generator for exercising the instrument with known conditions, including changes in rate, motion and communication faults. `emu` operates at the protocol boundary: it supplies an emulated Rad Pro instrument through a pseudo-terminal, to which the ordinary acquisition command may be connected.

= Transport and storage

The stream commands are ordinary UNIX processes. `log` appends records to files organised by UTC day and forwards the stream. `tee` writes a copy to a specified destination. The record representation remains the same on a pipe, in a file and on a socket.

`merge` accepts several ordered sources and releases their records in time order. Equal times are ordered by source position and arrival within the source. When a waiting limit is specified, a silent source need not hold up the others indefinitely. An arriving record whose place in the ordering has already passed is represented as a `late` record containing the original line. A gap can also be introduced for the silent source.

`serve` offers a stream through a UNIX domain socket. It keeps a bounded history for readers which join after the source has started and retains session information for the sources. A slow reader has its own position in the history. Once that position falls outside the retained portion, the reader is informed of the loss. `sub` reads the socket and can wait for and reconnect to it.

`replay` reads a stream and controls its delivery according to record time. The speed of delivery may be multiplied or the delay omitted. It also has a following mode for a growing source. The procedure changes the intervals between delivery of the records, rather than replacing their times with the times of the new execution.

= Counting statistics

The statistical routines use a Poisson model, in which pulses occur independently at a constant rate over the interval under consideration. Suppose that a series of counting measurements has counts $n_i$ and durations $u_i$ in microseconds. The pooled count and exposure are

$ N = sum_i n_i, quad U = sum_i u_i. $

The estimate of the counting rate in counts per minute is

$ R = (6 times 10^7 N) / U. $

A measurement of longer duration contributes correspondingly more exposure. Pooling is used instead of taking the arithmetic mean of the individual rate estimates. The count and duration remain available beside the computed rate.

== Numerical functions and intervals

The mathematical engine implements the regularised incomplete gamma and beta functions, numerical inversion, Poisson probabilities and quantiles, and normal and chi-square quantiles. The commands call these functions directly; the language calls the same C routines through its built-ins.

For $N$ counts at a two-sided confidence level $1-alpha$, the Garwood interval for the expected count is

$ m_l = cases(0 & N = 0, chi^2_(2N, alpha/2)/2 & N > 0), $
$ m_h = chi^2_(2N+2, 1-alpha/2)/2. $

Here $chi^2_(v,p)$ denotes the quantile of order $p$ of the chi-square distribution with $v$ degrees of freedom. Division by the exposure and conversion of units give the interval for the rate. The interval includes counting uncertainty; the sensitivity and energy response of the detector enter a different part of the measurement problem.

`stat` pools count increments in windows, ordinarily of sixty seconds. It emits the counts, duration, rate, confidence limits, verdict and an indication of the input upon which the result depends. It may also pass the original stream onwards. `calc` provides a command-line entry to the individual numerical functions.

== Comparison with a background

Let $N_0$ counts be observed in time $T_0$, and $N$ in time $T$. Under the hypothesis that the two independent Poisson observations have the same rate, the conditional distribution of $N$, given $N+N_0$, is binomial with probability

$ p = T / (T+T_0). $

The upper tail of this distribution gives the probability used by the comparison with the background. The background count is thus treated as an observation with its own exposure rather than as an exact rate.

The statistical verdict is one of `elevated`, `background` and `insufficient`. An elevation is declared by the exact conditional test. Otherwise the verdict is `background` if the approximate detection limit for the net rate does not exceed the background rate, and `insufficient` if it does, or if the requisite observations are absent. The decision threshold and detection limit are calculated using normal approximations. The second verdict therefore concerns the ability of the measurement to detect a doubling of the background; it does not establish equality of the rates.

The background estimator has an initial learning period and a subsequent tracking period. During learning it forms a background from blocks, starting from their median and excluding inconsistent blocks. During tracking, new blocks are compared with the estimated background individually and in groups. The estimator carries a state indicating learning, ordinary tracking, holding the background, or drift from the learned level. A separately determined count and exposure can also be supplied as the background.

== Sequential detection

`detect` implements two sequential procedures for an increase above a background rate $r_0$. Consider the alternative rate $q r_0$, where $q>1$. For a count $n$ observed during $t$ seconds the log likelihood ratio is

$ ell = n ln(q) - r_0 (q-1)t. $

In the CUSUM procedure the statistic is updated by

$ S_i = max(0, S_(i-1)+ell_i). $

An alarm occurs on reaching the upper threshold, and the statistic is then restarted. The repeated sequential probability ratio test instead has a lower boundary at which the test restarts, as well as an upper boundary for an alarm.

Thresholds are determined using a numerical Markov-chain calculation of the average run length under the null hypothesis. The chain uses a grid of possible values of the statistic and transition probabilities obtained from the Poisson distribution. The requested false alarm rate is thereby related to a threshold, with a known constant background and equal observation intervals as the calibration model. The simulator entry to `detect` supplies another means of examining the detection procedure under specified conditions.

== Other quantities

Dead-time correction is a separate calculation, with paralysable and non-paralysable models. Corrected rates are distinguished from the directly pooled rates. A dose-rate estimate is obtained using the sensitivity specified for the instrument. The counting rate remains the quantity obtained from the observations; the conversion depends on the calibration and response of the tube.

`char` contains procedures for characterising the instrument and its communication: dispersion, Allan deviation, event interval distributions and correlations, polling jitter, and agreement with the instrument log. The applicability of a procedure depends upon the representation supplied by the source. `verify` applies the conditions defined for particular instrument checks. The build obtains the numerical acceptance thresholds from `doc/accept.md`, so that those used by the program and those stated in the document have a common source.

= The language

Transformations which the ordinary commands do not provide may be written in the language and executed by `radscope run`. A program consists of declarations, functions and rules. Rules have an optional condition and a body. There are also actions for the beginning and end of the stream and timers which operate in record time.

```c
var n = 0;
var us = 0;
key == "dpc" { n += $n; us += $us; }
every 60 {
	if (us > 0)
		emit("rate", n, us, fmt("%.2f", n * 6e7 / us));
	n = 0; us = 0;
}
```

The two variables retain the pooled count and exposure. The rule adds to them on receipt of a counting measurement. At each timer event the program emits a record and begins another accumulation. The name `rate` is a key in the new stream. A further command can read its values just as it reads those of a built-in key.

== Values and expressions

A value is either a number or a string. Numbers are represented as double-precision floating-point quantities. Variables and array elements store numbers; strings occur in literals, fields and the results of particular built-in functions. A value has a numerical member and a string pointer in `struct val`. The latter distinguishes a string from a number.

A field can be addressed by position or by name. `$n` obtains a numerical field called `n`; `@n` obtains its textual form. The numerical representation of a missing field is NaN. A program can examine it with `isnan`. The predefined quantities `time`, `src`, `key` and `nf` give the time, source, key and field count of the current event or record as applicable.

The grammar includes arithmetic and comparison, conditional expressions, short-circuit logical operations, assignment and compound assignment. Statements include conditionals, loops, return, break, continue and `next`. The last skips the remaining rules for a record. Functions have local variables and parameters and may call themselves. Arrays are global and have fixed lengths. Names are resolved by the compiler, and an array access is checked against its declared extent by the machine.

== Compilation

The compiler is a recursive-descent parser in `vm.c`. It emits instructions while examining expressions and statements. Numeric and string constants are placed in separate tables. A global or local variable is represented by its index; array instructions carry the index of the array and obtain the element index at execution. The compiler records function entries and the number of parameters and local variables. Rules have an entry address, kind, local count and, for a timer, a period.

An instruction occupies 32 bits. The low eight bits select the operation; the remaining 24 bits hold an unsigned operand. The instruction set includes loads and stores, constants, field access, arithmetic, comparisons, branches, calls and returns. There are also instructions for invoking built-in functions and ending an event. Short-circuit operations are expressed by conditional branches, preserving the evaluation order of the source expression.

The compiled program can remain in memory or be written as a file. `radscope c` produces and disassembles this representation:

```sh
radscope c prog/rate.rad -o rate.rvm
radscope c -d rate.rvm
radscope run rate.rvm
```

The bytecode has an `RSVM` header with version, execution budget and section counts. It contains numeric constants in binary64, length-prefixed strings, global declarations, array sizes, function and rule descriptions, and the instruction words. Integers are stored in little-endian order. The loader checks section lengths, counts, instruction operands and entries against their respective bounds. Source and bytecode ultimately supply the same machine with its program.

== The machine

`struct vm` contains the constant tables, global values, array storage, function and rule tables, instruction buffer, operand stack and execution state. A frame's locals occupy space on the operand stack. At a call the arguments are already on that stack; return discards the frame and leaves the function's result. The stack holds at most 1024 values, the call depth is 64, and the instruction buffer holds at most 65536 instructions. The machine also has bounded storage for temporary strings and emitted records.

The stateful mathematical built-ins use their own instances of sliding and tumbling windows, background estimators and sequential detectors. An integer argument selects an instance. A program can therefore maintain several independent windows or detectors while processing a single stream. The native commands and the machine use the same underlying statistical functions. The language expresses their arrangement and the conditions under which they are applied.

A rule, function call chain or timer action operates within an invocation. The instruction allowance is normally 100000 per invocation. An execution error or an exhausted allowance ends that invocation and produces a `diag` record; the next event can still be examined. Assignments and output already performed are retained. The allowance is a bound upon the machine's execution of an event, rather than a transaction over its state.

== The order of events

The machine runs its `begin` actions before the first record. For each succeeding record it first executes timers which are due, in order of time and program position, and then examines the ordinary rules in program order. A timer at the exact time of a record precedes that record. Its accumulation therefore belongs to the interval ending immediately before the tick. Timer periods are aligned to the epoch. The first tick is the first multiple of the period after the first observation. Large gaps are subject to a bound on the number of timer invocations. The `end` actions operate at the time of the final record.

The language obtains its time from these events and has no built-in access to the computer's clock or to its random-number generator. With the same program, initial state and ordered input, execution proceeds in the same order however rapidly the records are delivered. The machine's timers are part of the computation upon the stream, not timers in the process scheduler.

A program may emit ordinary records, pass the current record onwards, or emit instructions for a canvas. In this last case the result of its execution is a description of a picture, which another process draws. The language is thus also available for figures whose construction requires more than the expressions of an existing view.

= Terminal graphics

The graphics engine operates upon a framebuffer defined in `term.h`. `struct fb` contains the dimensions in terminal cells, the number of pixels represented by a cell, clipping bounds, a pixel array and a separate array for text. The drawing procedures operate upon the pixel coordinates. They include lines, rectangles, circles, polygon filling and text. Plot axes transform numerical values to positions and determine tick marks and labels.

The terminal is a rectangular array of characters, each having a foreground and a background colour. RadScope represents a character by `struct cell`, whose members hold the Unicode code point and the two colours. A framebuffer is converted to such cells before presentation. The available pixel arrangements include ASCII characters, half blocks, quadrants and braille. A braille character, for example, gives a two-by-four arrangement of positions within one cell. The framebuffer dimensions follow from the terminal dimensions and the chosen arrangement.

Colour may be represented in full RGB, with 256 or 16 colours, or omitted. The terminal driver converts colours and characters to the form selected for the terminal. With a monochrome display, character patterns provide a means of expressing different intensities. Axis labels and annotations remain text.

`struct term` retains the last screen, the terminal dimensions and an output buffer. The drawing procedure compares the desired character cells with those already presented and emits changes. The console can therefore construct complete frames internally while writing only the required differences to the terminal. The engine can also produce a textual frame independently of an interactive terminal.

= Views

A view is a process which receives a stream and constructs a picture from its samples. Its options select the records, fields, groups, event times and colours to be used. The simpler field selectors obtain values directly; more general expressions are compiled by the language machinery. The drawing procedures thus receive a representation of samples rather than requiring a separate parser for every kind of observation.

There are twenty-seven view types. The time plots are `strip`, `area` and `bar`; `num` presents a quantity in large digits. `hist`, `scatter` and `density` draw distributions and relations between quantities. `rain` and `raster` represent individually timed events. `heat`, `calendar`, `polar`, `parallel` and `treemap` supply other arrangements of samples. `spectrum`, `waterfall`, `recur`, `corr` and `disp` examine frequency, recurrence, correlation and dispersion. The remaining types are `table`, `raw`, `log`, `health`, `canvas`, `simple`, `grid` and `map`.

== Sampling and bins

A view stores a bounded number of samples, ordinarily 65536. A frame is constructed when requested. The receipt of a sample changes the state from which a picture will be made; it need not immediately draw another picture.

A time bin of width $p$ is the interval $[k p,(k+1)p)$ for an integer $k$. Its definition is independent of the width of the terminal. Several bins can consequently occupy the same column without becoming one statistical interval. With pooled-rate drawing, the view uses the sums of counts and exposure and obtains the associated Poisson limits. Other numerical bins may display a mean and the observed range. A range is a different quantity from a confidence interval and is labelled accordingly.

A missing sample leaves a blank or interrupts a line. The views concerned with individual pulse times require those times in the input. A cumulative reading identifies the number of events in an interval, not their positions within it. The distinction determines which figures the source can supply.

== Frequency and distribution

The histogram can compare observed frequencies with Poisson, exponential or normal predictions. In a Poisson histogram of binned counts the durations are checked against the selected interval width. Intervals between individual events may be examined separately; a discontinuity in the sequence breaks the interval calculation.

The spectral and waterfall views operate on evenly spaced bins. Complete segments are centred by removing the mean and multiplied by a Hann window. A discrete Fourier analysis supplies the power at each frequency. For counting data the power is expressed relative to that expected from Poisson counting noise. The recurrence view compares pairs of binned values, and the correlation view uses pairs for which both samples are present. The dispersion view examines count variance relative to mean at successively larger time scales. These operations have a numerical interpretation before their results are reduced to terminal characters.

The `canvas` view receives drawing records produced by a program. A program can decide the geometry and contents of a figure and the view can perform the actual drawing. The simple view instead presents a comparison with the usual level through a scale, a large indication and a short sentence. Its thresholds describe departures from the background; the graphical indication is distinct from a statement of radiological risk.

= The console

The console arranges views in panes. Its graphical operation is divided between the view processes, a compositor and a supervisor. A view produces frames for its pane; the compositor positions them, adds the surrounding interface and writes to the terminal. The supervisor retains the means of restoring the terminal when the compositor terminates. A failed view can be replaced without having it take control of the terminal or the other panes.

The arrangement of processes and their communication was influenced by SAVORS, by P. Z. Kolano (see `doc/savors.md`). In RadScope the views obtain their input through the record representation and can be arranged around transformations written either as ordinary commands or in the supplied language.

== Sources and subscriptions

A source may be a file, an archive directory, a socket or the output of a command. One source may also be defined as the output of another passed through a command. Equal source specifications share a process and stream. A source transformation can therefore occur once for several views which need it, rather than be repeated in every view.

The source state is represented in `ui.c` by structures including `src`, `spool`, `proc` and `cons`. A spool has a file descriptor, byte positions, time bounds and an index. A consumer maintains its own position and pending input. Output from a live source or command is retained in an unlinked temporary file. The file is shared by the consumers and exists for the life of the console. The position of one consumer does not determine the position of another.

A derived source has an instance for each synchronisation group in which it is used. This distinction is necessary because two groups may request different positions of the same original stream. Stateful transformations at those positions require different states. The instance contains its own process, spool and subscription.

== Time and synchronisation

A group contains its observation time, speed, cursor and selection, with a possible relation to another group. A pane belongs to a group, and its subscription supplies records up to the group's time. Several figures can therefore refer to the same interval, even though their representations of that interval differ.

Pausing and changing speed affect the delivery of records to a group. Seeking backwards resets its views, restarts its derived sources and supplies the preceding records again. For a deterministic transformation this reconstructs the state appropriate to the new time without requiring a saved copy of the transformation's internal variables. The work required for this operation depends upon the length of the preceding stream.

A group may follow another at a fixed time displacement. This arrangement permits comparison of two periods while retaining one set of time controls. A cursor can also be used by a geographical view, relating a selected location to a time on the route.

== Layouts and commands

A layout is expressed in the commands of the console. Sources, workspaces, pane contents, dimensions and group relations are introduced by name. Row and column expressions form a tree; weights determine the division of space between its children. The console can execute the same commands from its command line or from a layout file.

```
source in %{in}
source stat @in radscope stat
workspace main
layout col(2:1,row(2,3))
pane 1 main in strip -p 60
pane 2 main in hist -p 10
pane 3 main stat table -k stat -f cpm,lo,hi
```

The first source is supplied as a parameter of the layout. The second is the result of the statistical command applied to it. Two panes examine the original stream and the third examines the derived one. The layout tree puts one pane above two others and assigns a greater weight to the upper pane.

A session can be written as a set of layout commands. These describe the sources, transformations, panes, workspaces, groups and their controls. Reading them constructs the corresponding arrangement of processes again. The supplied layouts include a monitor, laboratory, survey, comparison, raw-record examination, general command monitor, simple screen and station screen, with several arrangements for direct use of a counter. They are instances of the console's command language rather than separate graphical applications.

= Geographical measurement

The geographical machinery treats positions and measurements as a combination of timed observations. A counting interval occupies a duration, during which the detector may have moved. The assignment of the interval to a place must account for both its extent in time and the available positions.

== Cells

The grid used by `cells` is defined on a sphere of radius 6371008.8 metres. Let $s$ be the chosen nominal cell size and $phi$ the latitude in radians. The row number is

$ j = floor(R phi / s). $

At the middle latitude $phi_j$ of that row, the number of columns is approximately

$ k_j = max(1, op("round")(2 pi R cos(phi_j)/s)). $

Longitude determines a column within that division of the circle of latitude. Each row has the same nominal height, with its bounds clipped at the poles, and each cell within a row has the same angular width. The definition of a cell is independent of the dimensions, zoom and projection of the map on which it is displayed.

The position during a count interval is obtained from neighbouring fixes. The assignment procedure examines the positions at its ends, its middle and the fixes within it. An interval is assigned as a whole to a cell when the spatial extent and estimated position quality meet the conditions of the grid. An interval which lacks sufficient position information, crosses too much ground or exceeds the permitted uncertainty is counted in an `unloc` record instead.

The cell accumulators and the unlocated accumulators account for the original counts and exposure together. A cell consequently contains counts and duration from which a rate and its statistical interval can be determined. It also retains a limited history by day, permitting elevations on different days to be distinguished from an elevation determined by a single pooled observation.

The gamma-Poisson estimate available for a cell uses a gamma prior centred on the background. It provides a separate estimate for depiction when few counts are present. The statistical verdict uses the counting comparison rather than that smoothed estimate. Unvisited cells remain unrepresented; the map does not fill them by interpolation.

== Projections and basemaps

The three projections are equirectangular, Mercator and local azimuthal equidistant. The first is suitable for the world view, the second for comparison with conventional web maps, and the third for local surveys with distances and directions measured from its centre. The map can include cells, the path of the detector, a graticule, place names and a scale bar. The grid calculation remains on the sphere when the choice of projection changes.

Basemaps have a separate binary representation, `RMAP`. The file begins with bounds, offsets and descriptions of levels of detail. Features are represented as points, lines and polygons, with integer coordinates in geographical units, class and rank. An index associates areas with feature numbers. The drawing code selects the features which intersect the visible region, chooses a level of detail appropriate to the scale, clips the geometry and projects it onto the framebuffer. Label placement considers features in order of rank and avoids occupied label regions.

`geo` constructs the representation from GeoJSON or supported OpenStreetMap XML features. The supplied world basemap is made from Natural Earth geographical material. The map compiler and the map renderer are part of the same program; basemap preparation is distinct from the evaluation of radiation measurements. `export` produces GeoJSON cell features for examination by other geographical programs.

= The station

A station consists of two pipelines joined by a socket. The first pipeline acquires and retains the observations; the second subscribes to them and evaluates them. In schematic form the arrangement is

```sh
source | radscope log DIR | radscope serve SOCK
radscope sub -w SOCK | radscope stat -A | \
    radscope detect -A | radscope alert -A | \
    radscope state -q DIR
```

The shell script `contrib/station.sh` constructs the actual processes, supervises the pipelines and restarts a terminated part with increasing delays. The evaluation pipeline and a graphical console are consumers of the station. A console can be opened or closed independently of the acquisition and can obtain its input from the socket or the retained stream.

`state` provides an interface for other programs which need the present state rather than a stream. It keeps separate small files named `rate`, `verdict`, `baseline`, `position`, `alert` and `health`. A new version of a file is written under another name and renamed into place. A reader consequently sees a complete old or new version of that file. The health file includes the time at which it was written, making the freshness of the state a separately observable quantity.

`alert` interprets conditions concerning the sources and detectors. It produces records for a silent source, a return of communication, a gap, a sequential alarm, a low battery, a configuration change and other conditions. A configured hook may be executed with the kind, severity, time and text as arguments. Execution of hooks is separate from the progress of the stream and is subject to queue, retry and time limits. An SMS modem and remote notification script are supplied as examples of hooks. External notification is an explicitly selected operation.

The supervisor script can also use a named Linux watchdog device. It examines the condition of the evaluation pipeline and its health updates. The watchdog is opened only when configured. The arrangement permits the station to run under a system service while a console is used separately for examination.

= Individual pulse times

The ordinary Rad Pro interface supplies cumulative counts. The additional firmware material in `firmware/` concerns an experimental extension to Rad Pro 3.2 for capturing individual pulse times. The proposed timer configuration uses a one-microsecond hardware counter and a capture register, whose value is read by the pulse interrupt. The capture times are retained in a ring of 512 entries. The extension adds a `GET pulseLog` request and communicates losses as well as ticks.

The acquisition command has a corresponding pulse input path. It extends device ticks across wraparound and associates them with host monotonic time. Missing ticks are represented separately so that the figures which use event times need not construct intervals across a loss. The firmware extension is an additional source of observations, distinct from the ordinary cumulative-counter acquisition. Its host-side protocol can be exercised with the accompanying C harness; the physical capture path remains experimental.

= Implementation notes

The implementation uses the same representations at several levels. The record parser and schema are shared by the commands. The statistical routines are called by the native analysis, the language and the relevant views. The expression compiler used by the language also supplies the expressions with which a view selects its samples. The drawing machinery is shared by time plots, geographical figures, the simple screen and the console. The console constructs its sources and transformations from ordinary commands of the executable.

The build script generates the header containing acceptance thresholds before compiling the program. The test scripts under `test/` exercise the source and device protocol, stream operations, statistics, language and bytecode, terminal views, console, simple screen, maps, station and firmware protocol. The view and console tests include comparison with reference textual frames; the device tests can use pseudo-terminals; the statistical validation has a separate simulation procedure. The scripts provide distinct checks of the representation, numerical functions, process arrangements and rendering. The `bench` command examines throughput, memory use and frame generation under specified workloads.

The command interface is independent of the terminal interface. A statistical procedure can write to another process without constructing a window, and a view can examine a stream without opening a device. A language program may operate at any of the stream boundaries. The graphical console is itself constructed by supplying these components with sources and layout commands. The station uses a similar arrangement without requiring a graphical process.

= Conclusion

RadScope consists of acquisition and stream-processing commands, a mathematical library and statistical procedures, a language with a compiler and stack machine, a terminal graphics engine and multiprocess console, geographical machinery, and the processes of an unattended monitoring station. Its parts communicate through records carrying time, source, key and values. The counting measurement retains a count and its duration; the statistical and geographical operations use these quantities in their respective arrangements.

The same executable supplies the commands from which the instrument is assembled. The language extends the operations of the commands, the views express their results graphically, and the console arranges the views and their sources. An unattended station is another arrangement of the acquisition, transport and evaluation processes. These arrangements share the implementation of the record, the numerical functions and the time representation.

#strong[Availability.] RadScope is written in C99 and distributed under the GNU General Public License, version 3 only. The source distribution includes the shell build procedure, language examples, console layouts, test procedures, geographical tools and the experimental pulse-logging firmware extension. Material originating in other projects retains its respective licence. The firmware patch and questions of provenance and licensing are described in `NOTICE` and `doc/open.md`. The source and documentation are available at:\
`https://github.com/gaidardzhiev/radscope`
