# SAVORS and radscope

Sources: P. Z. Kolano, paper in Proc. Conf. on Visualization and Data Analysis, 2015,
https://pkolano.github.io/papers/vda15.pdf, and the repository
https://github.com/pkolano/savors at commit `bb25a8eaf28a8a56d0507d048446baf12a91ef2d`
(manuals and Perl sources). Both were read; SAVORS itself was not run. No code was taken
from it.

## The original

SAVORS shows the output of arbitrary commands. It has three kinds of processes:

- The console, a Perl/Tk window with a vi-like line editor and help that depends on
  the context. It starts the others and synchronizes them. Its display follows GNU
  screen: layouts contain regions, regions contain windows, a window is a view.
- Data servers, one for each data specification. A server runs a command pipeline and
  changes its output by directives: `time`, `time_grep`, `label`, `label_grep`, `grep`,
  `grep_v`, `sed`, `split`, `cut`, `repeat`, `tee`, `replay` and others. A new view with
  the specification of a running server joins it midstream.
- Views, processes of their own with the types axis, chart, cloud, graph, grid, map,
  rain and tree, which receive lines over sockets. Options common to them choose fields,
  colour, filter and period. Fields are ranges such as `f2-f4` or Perl expressions.

Time is the means of synchronization: servers announce each line to the console, and the
one with the oldest data may send. Groups (`sync`) are independent of each other. The
`data` directive multiplies sources, the `view` directive multiplies views over a list of
values, `layout` arranges them. Views can be spread over the hosts of a display wall.

## What is reproduced

| SAVORS | radscope |
|---|---|
| any command as source | `src cmd -- command`, `source NAME !command` |
| `time`, `time_grep` | `src cmd -t`, `-T` |
| `label`, `label_grep` | `src cmd -l`, `-L` |
| `grep`, `grep_v`, `sed`, `split`, `cut` | `src cmd -g`, `-v`, `-e`, `-s`, `-c` |
| `repeat` | `src cmd -r`; all lines of one run have one time |
| `tee`, `replay` | `src cmd -o`, `log`; `replay -s`, `play` |
| oldest data first | `merge`, with a time limit for a silent source and then a `gap` record |
| synchronization groups | `group`, also one following another at a distance |
| one server for equal specifications | equal sources share one process and stream |
| views as processes | `radscope view TYPE`, alone or under the console |
| field ranges and expressions | `-f 2-4`, or expressions of the language in `doc/vm.md` |
| `--color`, `--grep`, `--period` | `-c`, `-F`, `-p` |
| layouts, regions, windows | workspaces, nested splits, panes |
| `view` with a list of values | `sweep` |
| vi-like editor with help | command line with completion, help and history |
| operation without console | every view runs alone; `ui --dump` |

## Deliberate differences

| difference | reason |
|---|---|
| the terminal replaces X11 and Tk | a station is reached over ssh or has only a text console |
| views send frames to a compositor and never draw | several processes cannot share a terminal; a faulty view must not damage the screen |
| the raw output is saved before it is changed | SAVORS saves transformed data; a mistake in a directive then cannot be corrected afterwards |
| sessions are saved whole | SAVORS saves the commands of views; here groups, cursor and sources belong to the session |
| the console does not schedule acquisition | in SAVORS data flow when the console says so; measuring must go on while nobody looks or the display is paused |
| a view that joins gets the stream from its beginning | otherwise two views of the same data would differ by when they were opened |
| seeking back, by replay from the beginning | statistics depend on all earlier data |
| a small language with an instruction limit replaces Perl expressions | no dependency, and a program cannot stop a station |
| gaps are records and are drawn | the absence of a measurement is a result of its own |
| one host | walls of several displays are not a use of this program; streams from other hosts come through `!ssh host ...` |

## Not reproduced

Word clouds, graphs of nodes and edges, display walls, geolocation and
anonymization of addresses, colour legends shared by several views.
