# risk: known limits

## WP-06

risk: VaR and ES are reported as positive loss numbers. Historical VaR uses the Hyndman-Fan type 7 quantile, and
other conventions shift results by up to one order statistic. GARCH is Gaussian QMLE for (1,1) only, with no
leverage or Student-t innovations, and parameter recovery is about ±5-15% at 10⁵ observations. POT/GPD accuracy
depends on the threshold choice (fixed quantile, no automatic selection). Ledoit-Wolf follows sklearn's
LedoitWolf convention (shrink toward μI), not OAS or the nonlinear variant. sklearn equality is claimed only once
the reference literals are in the test. Christoffersen tests are asymptotic χ². Small samples (under 250) have
poor size.

Discovered while implementing:

- **sklearn agreement is NOT claimed.** scikit-learn was not available, so no reference literals are in
  `test_ledoit_wolf.cpp`. The hard check there is a differential one (vectorised code against naive loops of the
  LW 2004 formula). There is no `soft_*` literal check either, because there are no literals to compare with.
- **Ledoit-Wolf δ → 0 needs a truth that is not μI.** If the true covariance is a multiple of the identity the target is
  exact and δ stays large (often 1) at any sample size. The T ≫ p test therefore uses unequal variances.
- **Kupiec table, x = 1.** The research table prints 1.177; the formula gives 1.176491135321076 (50-digit check), which
  is 5.09e-4 away and rounds to 1.176. The test checks x = 1 against the computed value (1e-11) and the other table
  entries x = 0, 2..7 against the printed numbers at 5e-4.
- **POT on t4** (1e6 draws, u at 0.95): VaR(0.999) = 7.277 vs 7.173 (+1.45%), but the fitted ξ is 0.198 against the
  asymptotic 0.25. A good VaR does not imply a good shape estimate at this threshold.
- **GPD MLE** maximises the profile likelihood over θ·mean(excess) in (support edge, 60]. The GPD likelihood is
  unbounded for ξ < −1, so very short tails (ξ near or below −1) are unreliable.
- **GARCH optimiser** is Nelder-Mead with three starts and restarts on unit-variance data; the "LM polish" mentioned in
  ARCHITECTURE §6.15 is not implemented (the likelihood is not a least-squares residual). No standard errors. A fit
  of 2500 observations takes about 22 ms. `converged` refers to the best start's last accepted Nelder-Mead run.
  `h_0` is the sample mean of r².
- **Cornish-Fisher** is not checked for monotonicity; for large skew or kurtosis the quantile is meaningless.
- **Monte Carlo VaR** is linear-portfolio Gaussian only and holds all path P&L in memory (8 bytes per path, plus
  copies inside `historical`). `cov` must be strictly positive definite.
- **RNG.** risk may depend only on numerics, so it builds `qc::RngStream` directly with purpose 5 (= core
  `RngPurpose::MonteCarlo`) instead of calling `core::make_stream`.
- **clip_eigenvalues** uses the σ² = 1 Marchenko-Pastur edge (no fit of σ² to the bulk).
- **Tests.** `test_rmt_slow.cpp` was added beyond the WP file list: the 1000 × 1000 Jacobi spectrum takes about
  57 s, over the non-slow budget, so it does not run under ubsan.
