# Decisions

Choices that the code alone does not explain, each with its reason.

1. Rad Pro is pinned to tag `3.2`, commit `6aada779c235f75c181651506a5ec5ef2dedb467`, the
   newest release when it was pinned. The emulator, `doc/device.md` and
   `firmware/pulselog.patch` refer to that tree.
2. Derived records come from one function, which `derive` also uses. The driver writes each
   raw exchange first and derives `count`, `dpc` and the others from that record alone, so an
   archive can prove its own derivation.
3. `build.sh` generates the thresholds from `doc/accept.md`, so document and code cannot
   disagree.
4. Variables in the language hold numbers only, and arrays are global. Strings are values of
   expressions. Memory stays bounded without a garbage collector.
5. Stateful built-ins take an explicit instance number instead of keeping state at the call
   site, so that calls in loops and functions mean what they say.
6. The average run length of the detectors is computed on a grid that divides the drift per
   interval exactly. Rounding each step to the nearest of 300 cells adds up, since the drift is
   the same in every step: simulated false alarm rates were then between 0.6 and 1.2 times the
   computed ones. The limits in `doc/accept.md` stayed as they were.
7. Worked examples come from MARLAP, because neither Currie (1968) nor ISO 11929 could be
   obtained.
8. Seeking back replays the stream from its beginning instead of restoring checkpoints. A
   filter may be any command, and the state of a command cannot be saved.
9. The console keeps streams in an unlinked temporary file, not in memory. Memory stays
   bounded, and a slow view needs no queue.
10. Acquisition and evaluation of a station are separate process groups joined by a socket. A
    fault in evaluation cannot stop the archive.
11. The alert hook runs only for live sources. Replaying an archive would otherwise send old
    alerts.
12. After a jump of the clock there is one heartbeat, not one for each missed hour. Boards
    without a battery-backed clock start in 1970.
13. There is no Sixel or Kitty graphics. No terminal that supports them could be checked, and
    no view needs them.
14. The simple screen turns yellow at 2 times the usual level, red at 10 times, and says lower
    at half. 2 is also the default ratio of the detectors and leaves everyday variation in the
    green. These are choices for a display, not medical limits; `-D high=`, `-D much=` and
    `-D low=` change them.
15. A colour of the simple screen changes back only at 1/1.4 of its limit. With simulated data at
    constant levels between 0 and 30 times the usual one this gave at most 2.4 changes a day
    (`doc/report.md`); an earlier setting gave 40 a day at 1.5 times.
16. `serve` sends the newest `session` record of each source even when its history no longer
    holds it. Without it a reader that attaches hours later cannot tell that data are simulated.
17. Licence headers are the only comments in source. C, shell, layout, language and HTML files
    begin with the copyright and an SPDX identifier of GPL-3.0-only; layouts have it after the
    line `# radscope layout`, which `ui` needs first. `test/t_docs.sh` checks that every such
    file has the header, that no other file has one, and that C and shell have no other comment.
18. Markdown documents have no header. `build.sh` reads `doc/accept.md`, and the tests compare
    `readme.md` and `doc/records.md` with the program. `readme.md` and `NOTICE` state the
    licence of the documents.
19. Data and foreign files have no header: `test/gold/*`, which the tests compare byte for byte,
    `doc/*.tsv`, `share/world.rmap`, `share/world.sha256`, `.gitignore`, and
    `firmware/pulselog.patch`, whose origin `NOTICE` gives. `prog/*.rad` have a header, since
    the language has comments.
