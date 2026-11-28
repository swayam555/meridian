# eval: known limits

## WP-09

eval: PSR, DSR and MinTRL assume iid returns with the given skew and kurtosis (kurtosis is non-excess: normal = 3).
Serial correlation is not corrected. DSR needs an honest count of trials and their SR variance, and the library
cannot know how many trials you really ran. PBO (CSCV) needs an even S and equal-length strategy series, and it
estimates the probability of overfitting for the *selection procedure*, not for one strategy. Purged CV assumes
label intervals are known exactly.

Discovered while implementing:

- **DSR table reproduced.** SR0 = 1.634 annualised, DSR(2.0 / 2.5 / 1.6) = 0.766 / 0.957 / 0.473 and MinTRL 684 days
  (684.15) were re-derived independently from research/03 section 2.8 before the test was written, so they are hard
  checks. The research note's simulated draw (best noise Sharpe, its DSR) is seed-specific and only soft.
- **Conventions.** Sharpe uses the n - 1 standard deviation, skew and kurtosis the 1/n moments. A constant series
  has Sharpe 0 (it is undefined). `expected_max_sr` returns 0 for one trial, where the formula diverges. The
  Euler-gamma expression is an approximation to the expected maximum and is poor for very small N.
- **PBO.** S is capped at 20. When S does not divide T the blocks differ in length by one row. Out-of-sample ties
  take the average rank, so identical strategies give logit 0 and count as overfit (PBO = 1). In-sample ties pick
  the lowest column. `prob_loss` counts a strictly negative out-of-sample Sharpe. A subset whose variance is below
  1e-14 of its mean square about the column's first value is treated as flat (Sharpe 0).
- **PBO is noisy on one data set.** The research expectation "PBO < 0.2 with one SR 1.5/yr strategy among 5 noise
  ones" (tag K, not simulated there) does not hold draw by draw: seed 20250903 gave 0.364, and over 100 CLI seeds the
  mean was 0.17 with only 65% of draws below 0.2. The soft check therefore uses a 20-seed mean. A single noise-only
  draw also strays far from 0.5 (`mer_eval dsr`, seed 1: 0.31) although the 20-seed mean is 0.48.
- **Purge and embargo.** Labels must be sorted by start. The purge removes everything overlapping the whole time
  range of each contiguous test run, which is conservative when a run's labels leave gaps. The embargo is counted
  from the end of that range (as in AFML), not from the last test index, so with overlapping labels more than
  ceil(embargo T) samples after a test block are removed in total. Purging also drops overlapping training labels
  *before* a block. `max_drawdown` is in equity units, not a fraction.
- **CPCV** is capped at 60 groups and 100000 splits. The path assignment (the j-th split testing a group goes to
  path j) is one valid choice; paths share training data and are not independent samples.
- **Bootstrap** takes the mean block length as given; there is no automatic (Politis-White) choice. The unbiasedness
  test uses 4 standard errors (TESTPLAN 2.3) where the WP table says 3 (the looser one wins).
- **Test names.** The determinism row of TESTPLAN 5.2 (`test_bootstrap_determinism`) is implemented as
  `test_bootstrap_parallel`, the name in the WORKPLAN file list. The purged-CV-on-noise AUC test belongs to WP-14.
- **Bench.** `bench/baseline.csv` comes from one release run with the build lock held; the machine was not
  otherwise idle.
