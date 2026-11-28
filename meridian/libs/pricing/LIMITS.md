# pricing: known limits

## WP-03

pricing-I: COS prices European payoffs only. Accuracy depends on N and on the truncation width L·√c2, and COS is
poor for very short maturities with heavy tails (VG at T ≤ 0.1 needs N ≥ 2048). Calls are priced by put-call
parity on purpose. The Heston c2 used for truncation is the corrected expression: the term printed in Fang-Oosterlee
2008 is inexact. That affects only the interval, not the price, once N is large. Lewis quadrature is unreliable for
VG (about 3e-7 error observed), so VG oracles use COS only. CRR converges at O(1/n) with odd/even oscillation. The
rBergomi code is moved unchanged from roughvol, including its known limits (hybrid scheme κ=1, MC error bars).

Discovered while implementing:

- **The interval needs c4 for the published oracles.** With `use_c4 = false` (the `CosConfig` default) and L = 12 the
  Heston FO price converges, independently of N, to 5.78511596 (4.0e-5 below 5.785155434): the left tail of the
  Heston log-return beyond 12·√c2 still carries about 5e-7 of probability. The oracle at N = 500, L = 12 needs the
  Fang-Oosterlee eq. 49 interval `L·√(c2 + √c4)` (`use_c4 = true`): that gives 5.78515543395 (4e-11 from the
  converged value). Heston c4 has no closed form (FO call it "involved"), so `heston_cf` computes it numerically
  (5-point stencil of ln φ at 0 with one Richardson step; 0.0074864884 against the independently computed
  0.0074867822, a relative difference of 4e-5, which only moves the interval). Without c4 you need L ≈ 30 (5.7851554344
  at N = 2000).
- **VG oracle: N = 2048, L = 10 is not enough for 1e-8.** The COS error is truncation-limited, not N-limited:
  L = 10 converges (N = 2048…20000) to 10.99370311 (7.6e-8 low); N = 2048, L = 10 with c4 gives 10.9937031376
  (4.9e-8 low), and without c4 3.1e-4 low. The test reproduces 10.993703187 to 1e-8 with N = 8192, L = 16, c4
  (error about 2e-9). N = 4096 at the same L is within 3e-9. At T ≤ 0.1 treat VG as needing N ≥ 4096 and L ≥ 14 with c4.
- **CRR at n = 2000 is 1.000e-3 below the closed form (10.449584 against 10.450584),** so the stated check
  `|CRR − 10.4506| ≤ 1e-3` misses by 1.6e-5. The O(1/n) constant is 2.0 (error·n ≈ −2.0). The hard check is
  therefore `|error| ≤ 2.5/n`; the WORKPLAN check is logged as a soft check. The American put at n = 8000 gives 6.090277
  against 6.090 ± 0.001 as specified.
- **CGMY**: Y = 0.5, 1.5 and 1.98 reproduce the FO values to better than 1e-9 at N = 4096, L = 10 (c4 in the
  interval; Y = 0.5 is 2e-9 off without c4). Y = 1 is a pole of Γ(−Y): `cgmy_cf` nudges |Y − 1| < 1e-9 to 1 + 1e-9, and
  because the exponent is a difference of two O(1e9) terms there, accuracy near Y = 1 is limited to about 1e-6.
  Y = 0 is rejected.
- **Lewis** uses a composite Gauss-Legendre quadrature (`numerics::gauss_legendre(32)` nodes on panels of width 1,
  stopped when three consecutive panels are below tol/100, at most 4000 panels). It does not use
  `integrate_semi_infinite`. For VG (T = 0.1) it agrees with COS to 1e-7 here, not the 3e-7
  quoted in research; the claim in the WORKPLAN text is still the safe rule (VG oracles use COS only). Lewis needs the
  CF to be analytic on Im u = −1/2 (Heston with E[S_T^{3/2}] finite; CGMY needs M > 3/2).
- **COS puts far in the money** carry truncation error K·(tail mass outside the interval), about 1e-7 for K = 1000
  at S = 100 (Heston). `cos_price` never clamps negative values (deep OTM puts can be −1e-16).
- **Heston σ < 1e-6** switches to the deterministic-variance limit (BS with the mean integrated variance), where
  ρ no longer matters.
- **IV round trip**: the input price carries rounding noise of about 1.1e-16·price, which moves σ by 1.1e-16·price/vega
  (this covers the time value of in-the-money inputs and prices within rounding of their upper bound). The 2000-point test
  skips points where that alone exceeds 1e-11 (9 points) and points with vega ≤ 1e-8 as specified (32 points); the other
  1959 round-trip to 1e-10 in σ.
- `implied_vol(price, S, K, T, r, q, call)` returns `nullopt` for prices below intrinsic or above the maximum, for T ≤ 0,
  (the moved rv solver reports NoConvergence for prices a few ulps from their upper bound although the last iterate is
  exact: the wrapper accepts it if repricing matches to 1e-13 relative)
  and when Newton does not converge; a price exactly at intrinsic returns 0.
- Dependencies: `pricing` has `DEPS numerics` (added with WP-06). Lewis takes its nodes from numerics; all pricing
  tests pass at their unchanged tolerances.
- Port notes: rv `test_kernel`, `test_paths`, `test_pricer` and `test_skew` are merged into `test_rbergomi_port.cpp`;
  `test_skew_slow` is `test_rbergomi_slow.cpp`. rv `lm`/`calibration` stay out (WP-02 and WP-15). The rv Black-Scholes
  forward API (`bs_price<T>(OptType, F, K, s)`, `implied_vol(OptType, price, F, K, T)`) is kept next to the new spot API;
  the overloads differ in arity.

## WP-15

pricing-II: the Hagan SABR formula is an asymptotic expansion. It is inaccurate for long maturities and low
strikes, can imply negative densities, and no exact published benchmark is used: SABR is checked only by limits
and Monte Carlo. The SSVI no-arbitrage conditions implemented are the Gatheral-Jacquier *sufficient* conditions,
not necessary ones. Raw-SVI butterfly checks are done numerically on a grid (finite k range). Dupire local vol is
computed from the fitted total variance surface with linear interpolation in T between slices, and is noisy where
∂w/∂T is small. Heston calibration recovers synthetic parameters, but κ and θ are weakly identified on real data.

Discovered while implementing:

- **Heston c4 (WP-03 constant) was wrong by 4e-5 relative; the research value is right.** An independent 60-digit
  mpmath Taylor expansion of ln φ (FO parameters, T = 1, r = q = 0) gives c4 = 0.00748678221455, which equals research/02's
  0.0074867822 (c1 = -0.0142898930, c2 = 0.0315711520 also match). The old `heston_cf` stencil (5-point central difference
  of ln φ with one Richardson step) returned 0.0074864884. `cf_bs_heston.cpp` now takes c4 = 4! [u^4] ln φ from a 64-point
  trapezoid Cauchy integral on |u| = 0.1/sqrt(c2) and returns 0.0074867822 to rounding. It only moves the COS interval;
  all pricing-I oracles are unchanged (5.7851554340 at N = 500, L = 12, c4).
- **SSVI power-law family needs γ ≤ 1/2, not "any γ in (0,1)".** research/02 §2.2 says eq. (4.5) is arbitrage-free for every
  γ in (0,1) when η(1+|ρ|) ≤ 2. Numerically it is not: with η(1+|ρ|) = 1.99 and γ = 0.7 the Durrleman g reaches -2.7 to -3.4
  at small θ (θ φ² ~ η² θ^(1-2γ) diverges as θ → 0), for γ = 0.95 about -240, whereas γ ∈ {0.25, 0.5} gives g ≥ 0.21 for
  θ ∈ [1e-4, 1e3], |k| ≤ 60. `ssvi_sufficient_no_arb` is therefore η(1+|ρ|) ≤ 2 **and** 0 < γ ≤ 1/2 (Thm 4.2 applied to
  the family). The tests pin the η(1+|ρ|) = 1.99 / 2.01 boundary for γ ≤ 1/2 and assert that γ = 0.7 has g < 0.
- **"g ≥ 0 iff θφ² ≤ 4" (research/02 oracle for ρ = 0) is not an iff.** Thm 4.2 is sufficient: at θ = 1, ρ = 0 the slice with
  θφ² = 4.5 still has g ≥ 0 (min g 0.18); the research flip at 4.009 occurs only where θ = 4, i.e. at the slope bound
  θφ = 4 (Lee). `ssvi_butterfly_condition` is tested as an exact boolean at 3.99 / 4.01 (as the WP asks), and a
  parameter set failing the family condition but with numerically g ≥ 0 everywhere (ρ = -0.7, η = 1.3, γ = 0.5, η(1+|ρ|) = 2.21,
  min g 0.23) is printed in `test_ssvi`.
- **The published Gatheral-Jacquier arbitrage-free SVI parameter set was not available to check**, so the "g ≥ 0" test uses an
  own slice (a, b, ρ, m, σ) = (0.04, 0.4, -0.4, 0, 0.1), verified independently (mpmath 40 digits: min g = 0.0812002560 at
  k = -0.38344). The Vogt example (a = -0.0410, b = 0.1331, ρ = 0.3060, m = 0.3586, σ = 0.4153) has min g = -0.0328635735 at
  k = 0.8792625416 in the same independent calculation, which the test reproduces to 1e-8.
- **The Dupire denominator is exactly Durrleman's g**, so `dupire_local_var` returns NaN wherever g ≤ 0 (butterfly arbitrage)
  and the local-vol MC floors those points at 1e-8 and caps local variance at 25. Beyond the last slice the surface extends
  the last segment linearly in T; before the first slice it scales the first slice by T/T_0.
- **Dupire repricing**: local-vol MC (2e5 paths, 200 log-Euler steps, common paths for the strip) reprices an SSVI surface
  (ρ = -0.3, η = 1, γ = 0.5, 20% ATM vol) at 5 strikes × T ∈ {0.5, 1} within 0.7 to 1.3 standard errors (se 1.1e-4 to 3.8e-4), all
  errors positive (+0.8e-4 to +3.8e-4, i.e. common-random-number sampling noise). The research figure 1e-5 is not reachable at this
  path count (se is 10 to 40 times larger); the `soft_dupire_reprice_*` checks against 1e-5 therefore log FAIL by design. The hard
  band is 4 se + 2e-3.
- **SVI calibration**: the Zeliade inner problem is solved exactly by `numerics::qp_active_set` on the Zeliade polytope
  (0 ≤ a ≤ max w, |d| ≤ c ≤ 4σ, |d| ≤ 4σ - c). It therefore needs a ≥ 0 and cannot fit slices with negative a (e.g. the Vogt
  slice); the final 5-parameter LM polish keeps its result only if it stays in the raw-SVI domain and lowers the RMSE. Noise-free
  slices are recovered to RMSE ~ 3e-17 (needs the outer Nelder-Mead at ftol 1e-22 plus the polish).
- **SABR**: Hagan's z/x(z) factor uses its Taylor series for |z| < 1e-5 so that K → F is continuous to ~1e-8 relative.
  Obloj's formula is identical to Hagan's at β = 1 (the tests pin 1e-13) and differs by about 0.035 vol points at β = 0.5, K = 0.6F.
  The Euler MC (absorbing at 0, β = 0.5, T = 1, 2e5 × 200) sits 0.05 to 0.08 vol points above Hagan at 3 strikes (soft limit 0.5);
  most of that is Euler discretisation, not a Hagan error, and nothing here can separate the two.
- **Heston calibration** converges in 10 LM iterations (76 evaluations, 0.2 s) to price RMSE 1e-14 from (2, 0.05, 0.3, -0.3, 0.03),
  parameters to the printed 5 digits (the test asserts 1e-4) on noise-free 5 × 8 data. This is the easy case: data and model share the COS settings (N = 256, L = 12, c4),
  there is no noise, and the grid is dense in T; on real quotes κ-θ and v0-θ trade off (flat valley), so do not read the
  noise-free recovery as identifiability. No Feller constraint is imposed (the FO set itself has 2κθ/σ² = 0.38 < 1).
- **SSVI calibration** (`ssvi_calibrate`, not in the WP list but used by `mer_surface` and TESTPLAN I-5) takes the slice thetas as
  inputs and fits (ρ, η, γ) by LM; it does not enforce the sufficient condition, so check `ssvi_sufficient_no_arb` and the grid
  checks on its output.
- Port notes: rv `calibration` is `pricing/rough/rbergomi_calibration` with `numerics::levenberg_marquardt` (rv lm is already in
  numerics); `test_calibration` and `test_calibration_slow` are `test_rbergomi_calibration(_slow).cpp` with only the namespace
  and header changed. Same-seed slow test: 7 iterations, cost 5e-17; different seed: 8 iterations, params within 0.01.
