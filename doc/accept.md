# Acceptance thresholds

`build.sh` generates the thresholds compiled into `char` and `verify` from the table
below, so this file is their only source. A change needs an entry in `doc/decisions.md`
with the reason.

A p-value here is the probability, if the null hypothesis were true, of
a statistic at least as extreme as the one found. With a threshold of 0.001 a
healthy instrument fails one test in a thousand by chance. A full `char` run makes
about fifteen such comparisons, so about 1.5 % of healthy runs show one FAIL. A
repeatable FAIL is a finding; a single one is a reason to repeat the run.

| id | value | unit | reason |
|---|---|---|---|
| disp_p | 0.001 | two-sided p | index of dispersion against Poisson, chi-square with k-1 degrees of freedom. Both tails: over-dispersion means drift or bursts, under-dispersion means dead time, smoothing or a faulty pipeline |
| disp_bins | 20 | bins | fewer bins have no power; result is SKIP |
| disp_mean | 5 | counts | the usual lower bound for the expected count at which the chi-square approximation to the Poisson dispersion statistic is usable; shorter intervals are SKIP |
| ia_p | 0.001 | p | distance between interarrival times and the exponential distribution, p-value by Monte Carlo because the mean is estimated from the same data |
| ia_min | 200 | intervals | below this the test has little power; SKIP |
| sc_p | 0.001 | two-sided p | lag-1 correlation of interarrival times; a renewal process has none |
| dead_slack | 2 | us | the shortest interval seen by the host may not be shorter than the bound reported by the device, apart from one tick of rounding at either end |
| allan_p | 0.001 | upper p | Allan variance of the rate against the value expected from counting statistics alone; only an excess is a failure |
| allan_pairs | 10 | pairs | SKIP below |
| jit_rel | 0.1 | periods | 99th percentile of the deviation of poll spacing from the nominal period. Increments are divided by measured, not nominal, time, so jitter costs resolution and not accuracy; one tenth keeps bins comparable |
| loss_frac | 0.001 | fraction | polls without a valid response. The counter is cumulative so no pulses are lost, but more than one in a thousand indicates a bad link |
| dup_max | 0 | records | duplicated sequence numbers would mean a defective pipeline |
| order_max | 0 | records | streams are sorted by definition |
| bad_max | 0 | lines | an undamaged archive has no malformed lines |
| dlog_tol | 2 | s | a datalog entry has a resolution of 1 s and the host knows device time to 1 s |
| dlog_bad | 0 | entries | after allowing dlog_tol, every counter value in the device log must lie between the host's counter values around that time. It is the same counter, so there is no statistical excuse |
| dlog_min | 10 | entries | SKIP below |
| live_frac | 0.99 | fraction | live time over elapsed time for a background run |
| day_s | 82080 | s | 95 % of a day; a shorter run does not cover the diurnal cycle of radon progeny and is not accepted as the 24-hour background run |
| elev_p | 0.001 | one-sided p | exact conditional test of two Poisson rates (potassium chloride against background; altitude) |
| same_p | 0.001 | p | homogeneity of rates measured at one location on several days. A FAIL is not necessarily a fault: natural background varies with weather. It must be explained, not ignored |
| far_lo | 0.8 | ratio | measured over configured false alarm rate in simulation. Detector thresholds come from a discretised Markov chain; the validation runs are sized to resolve about 5 %, and 20 % is immaterial for choosing an alarm rate |
| far_hi | 1.25 | ratio | reciprocal of the above |
| delay_rel | 0.1 | fraction | measured mean detection delay against the Markov chain value |
| pdet_abs | 0.03 | probability | measured against computed probability of detection within a fixed time |
| cover_slack | 0.002 | probability | Garwood intervals guarantee coverage of at least the nominal level; the slack is simulation noise |

## Power checks

A test that cannot fail is worthless. The suite therefore also requires, on
simulated data: the dispersion test fails on an injected drift; the interarrival
test fails on regular pulses; the datalog comparison fails on a shifted log; the
loss test fails with injected timeouts.

## Assumptions

- Dispersion, Allan and interarrival tests take a constant true rate as null
  hypothesis. Natural background is not exactly constant: radon progeny washed out
  by rain can raise it by tens of percent for hours. A dispersion FAIL at interval
  lengths of 10 minutes and more, with PASS at short ones, on a real run is
  therefore compatible with a healthy instrument.
- Dead time lowers the variance of counts by about a factor (1 - r tau)^2. At
  background (r below 1/s) and tau below 1 ms this is below 0.2 % and ignored.
  `char` refuses the dispersion test (SKIP) when the expected effect exceeds 2 %.
