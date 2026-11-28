# ml: known limits

## WP-14

ml: small dense models only (data must fit in RAM as double matrices). GBT uses quantile bins (<= 256), no
missing-value handling, no categorical splits. MLP is a teaching-size network trained on CPU, with no GPU and no
autodiff beyond hand-coded backprop. Models trained on simulated order flow say nothing about real markets.
Purged CV assumes label spans are correct.

Discovered while implementing:

- **Conventions.** `ridge` minimises RSS + lambda |w|^2. `elastic_net` uses the glmnet scaling (1/2n) RSS + lambda
  (a |w|_1 + (1-a)/2 |w|^2), so `elastic_net(l1_ratio = 0)` equals `ridge(n * lambda)`; columns need not be
  standardised and the intercept is never penalised. `Standardizer` uses the population sd (1/n); a constant column
  gets sd = 1. `Rls` starts from P0 = delta I (a ridge prior of 1/delta) and has no intercept (add a ones column).
- **Logistic IRLS** minimises the mean negative log-likelihood; the l2 term is (l2/2n)|w|^2, intercept free. On
  separable data with l2 = 0 the MLE does not exist; `converged` is forced to false when the fit separates every
  training row strictly (the gradient underflows to 0 there, which would otherwise look like convergence).
- **GBT.** Quantile thresholds are the sample values at ranks k n / max_bins (de-duplicated); a feature with at
  most `max_bins` distinct values gets one bin per value. Trees grow level by level and stop at `max_depth`,
  `min_child` rows per child, or when gain - gamma <= 0. A logistic `predict` returns the probability, `raw_row` the
  margin. `model_hash` is FNV-1a 64 (a local copy: core is not an ml dependency) over every node's bit pattern, so it
  is thread-count independent. Histograms are built one feature per parallel block (disjoint outputs), so there is no
  cross-block floating-point merge at all; the architecture's "merged in block-index order" holds trivially.
  Subsampling is Bernoulli per row, stream (seed, tree, 7). No histogram-subtraction trick: every node re-scans its
  rows (fine for the sizes here, 3.8 ms per 1e5 x 20 pass).
- **MLP** loss is the mean squared error (or mean logloss on the output logit) plus 0.5 l2 |W|^2; init streams use
  purpose ids 8 (init) and 7 (shuffle) directly from `qc::RngStream` (core's registry is not an ml dependency).
- **FFD** `ffd_apply` returns only fully-windowed outputs (length n - L + 1, aligned to x[L-1:]); there is no NaN
  prefix. `ffd_weights` stops before the first weight below the threshold (or before the first exact zero when the
  threshold is 0; capped at 1e5 weights).
- **Triple barrier** barriers are fractional returns from the event price; a vertical-barrier expiry is label 0;
  events whose window runs past the end of the path are also label 0 with the span cut at n-1, so drop the last
  `max_hold` events if that matters. When one bar crosses both barriers the upper wins.
- **Purged-CV noise test.** Logistic regression (l2 = 1) on 5 iid noise features, T = 10000, 20 seeds, 5 folds,
  embargo 0.01: purged AUC 0.5025 (soft band +-0.01 passes, hard +-0.03 passes). With iid features the unpurged
  contiguous K-fold gives the same 0.5027: contiguous folds leak only at the 20 boundary samples and a linear model
  cannot exploit it, so that number alone does not show the leak. The leak demonstration is a separate printed case:
  a depth-6 GBT on AR(0.995) noise features scores AUC 0.88 under shuffled K-fold and 0.53 under purged CV.
- **Not implemented:** missing values, categorical features, feature subsampling per tree, early stopping, GBT
  serialisation (the model hash stands in for "the serialised model bytes" of TESTPLAN 5.2), RF.
