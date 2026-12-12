# Statistics

What is computed, under which assumptions, and against what it was checked. Functions can
be called alone: `radscope calc` lists them.

## Model

Pulses are a Poisson process: independent, with a rate that is constant over the interval
considered. Dead time, drift and bursts violate this; `char` tests for them
(`doc/accept.md`). All intervals below express counting uncertainty only. Error of the
sensitivity, energy dependence, geometry and contamination of the tube are not included and
cannot be derived from counts.

Rates are pooled: the sum of pulses over the sum of measured time. Per-second rates are
never averaged.

## Interval for a rate

Garwood limits for n counts at two-sided confidence c, with a = 1 - c: the lower limit is
the mean m at which n or more counts have probability a/2 (0 for n = 0), the upper the mean
at which n or fewer have a/2. Equivalently chi2(a/2; 2n)/2 and chi2(1-a/2; 2n+2)/2. Coverage
is at least c for every mean; because counts are integers it is often more.

Checked: 2.996 as one-sided 95 % limit for 0 counts, which is -ln 0.05; 4.80 and 18.39 for
10 counts; the chi-square relation through a separate function; exact coverage for many
means.

## Comparison with a background

n counts in t against n0 in t0. Given the total n + n0, under equal rates n is binomial with
probability t/(t+t0). The p-value is the probability of n or more (`pratio`). The test is
exact and includes the uncertainty of the background. It is Formula 20.56 of MARLAP; its
examples 20.10 and 20.11 are part of the test suite.

Decision threshold and detection limit of the net rate, with r0 = n0/t0 and normal quantiles k:

	y* = k(1-alpha) sqrt(r0/t + r0/t0)
	y# = y* + k(1-beta) sqrt((y# + r0)/t + r0/t0)

The second is solved for y#. These are normal approximations, poor for few background counts.
They are used only to answer whether a measurement was long enough, never to declare an
elevation. Sources:

- MARLAP, *Multi-Agency Radiological Laboratory Analytical Protocols Manual*, chapter 20, EPA
  402-B-04-001C, 2004: equations 20.11, 20.27, 20.28. Examples 20.1 (14.8 counts) and 20.5
  (32.3 and 28.2 counts) are reproduced by the test suite.
- The table of L. A. Currie, Anal. Chem. 40, 586-593 (1968), as reprinted in NIST Special
  Publication 958, pages 164-166: 2.33, 4.65, 1.64 and 3.29 times sigma. The paper itself
  was not available.

ISO 11929 was not available. The expressions have the form commonly attributed to it, but
nothing here was compared with the standard and no conformity is claimed.

## Verdicts

| verdict | condition |
|---|---|
| `elevated` | p-value of the exact test below alpha (0.001 by default) |
| `background` | otherwise, if the measurement could have detected a doubling: y# <= r0 at beta = 0.05 |
| `insufficient` | otherwise, or without a background |
| `confirmed` | map cells only: elevated on different days, see `doc/map.md` |

`elevated` means a higher counting rate than the background measured with the same
instrument. It is not a statement about risk. With alpha = 0.001 and one window a minute,
about 1.4 windows a day are `elevated` by chance alone; the sequential detectors have
a stated false alarm rate and should be used for alarms.

## Baseline

Blocks of 60 s. The first 3600 s (`-L`) are learned: starting from the median of the blocks,
blocks whose two-sided p-value is below 0.001 are left out until nothing changes. After that a
window of 24 h (`-W`) is tracked. Blocks are compared with the baseline singly and in groups
of ten; those that differ (p < 0.001) are not admitted.

| state | meaning |
|---|---|
| `learning` | no baseline yet, no verdicts |
| `ok` | tracking |
| `held` | recent data differ; the baseline stays as it was, however long that lasts |
| `drift` | admitted data have moved away from the learned rate (p < 1e-6); the learned value is used |

A lasting change of the true background therefore keeps the state `held` or `drift` until a
person starts anew. That is intended: no anomaly is absorbed silently. A source present
while learning becomes part of the baseline; this cannot be detected from the data. Use
`-b counts:seconds` from a separate measurement where that matters.

## Sequential detectors

For each interval with n pulses in t seconds the log likelihood ratio between q r0 and r0 is
added: n ln q - r0 (q-1) t.

- CUSUM: the sum is set to 0 whenever it is 0 or below; alarm at h.
- SPRT: the sum restarts at 0 at ln(beta) or below; alarm at h.

After an alarm both start again. The threshold h follows from the wanted rate of false alarms
per day. The mean time between false alarms (average run length) is computed with a Markov chain
whose grid is a whole fraction of the drift per interval, pulses being divided between
neighbouring nodes so that the mean is exact.

Assumptions: r0 is known, the rate constant, the intervals equal. An estimated baseline has an
error, and then the real false alarm rate differs: with 1800 pulses learned the rate is known
to 2.4 %. If the true background is above the estimate there are more false alarms. The
configured rate holds for each detector; with both the sum is at most twice that.

`radscope detect -K alarms -r rate` measures false alarm rate, average run length, delay and
probability of detection by simulation. `test/validate.sh` does so for a range of rates,
ratios and intervals; the results are in `doc/report.md`.

## Dead time

`sdt` records, only on request (`-d`): r/(1 - r tau), or for a paralyzable detector the smaller
solution of r = x exp(-x tau). The counter of the device is uncompensated, so this is applied
once. The instantaneous rate reported by the device is compensated by the device; it is
recorded and never used. A dead time reported by the device is an upper bound from the shortest
interval it has seen, and is labelled `bound`.

## Dose rate

Counting rate divided by the sensitivity that the device reports, always labelled an
estimate. It holds for the photon energy at which that sensitivity was determined, usually
Cs-137. Without a sensitivity the record says `unavailable`.

## Map cells

Gamma-Poisson estimate, see `doc/map.md`. It serves drawing; verdicts use the exact test.
