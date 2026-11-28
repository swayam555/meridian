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

## WP-19

pricing-III: the 1-D PDE handles constant-coefficient Black-Scholes only (no local vol PDE). American exercise uses
a penalty method, accurate to about 1e-3 at practical grids, and the 1e-6 European accuracy quoted in some notes is
not claimed. LSM is low-biased (sub-optimal exercise from a finite basis). Prices come with MC standard errors and
are checked against literature intervals, not point values. Rough Heston uses the fractional Adams scheme, whose
error is O(N^{−(1+α)}) at best and is often worse near t = 0 because of the singular kernel. The rates printed are
those of this implementation.

Discovered while implementing:

- **PDE needs payoff smoothing to meet the 400 x 200 oracle.** With the nodal payoff and the ln 4 half-width of
  `S_max_mult = 4` the ATM European put error at 400 x 200 is 1.1e-3 (prototype), just outside the 1e-3 check, almost all
  of it spatial. `pde_price_1d` therefore starts from the cell-averaged payoff (Pooley-Vetzal-Forsyth): error 8.1e-5,
  errors 1.31e-3 / 3.24e-4 / 8.07e-5 on (100,50)/(200,100)/(400,200), ratios 4.05 / 4.01. The research figure 1e-6 on
  this grid is not reached (soft check logs FAIL by design). The grid half-width is
  max(ln S_max_mult, 6 sigma sqrt(T)) + |r - q - sigma^2/2| T, i.e. it grows beyond `S_max_mult` when needed.
- **PDE under-resolves boundary layers when 2|r - q| / sigma^2 is large.** American put S = K = 100, T = 5, r = 0.15,
  sigma = 0.05: 0.235 at nS = 400 against 0.304 (CRR n = 8000); nS = 800 / 1600 / 3200 give 0.282 / 0.303 / 0.3045.
  Refine nS in such cases; nothing warns about it.
- **Penalty iteration.** P = 1e8. Nodes with zero payoff are never penalised; a node within 1e-12 relative of the
  payoff counts as active (otherwise it flips for ever, the penalised violation being below one ulp). The active set can
  move one node per iteration, so the iteration cap is nS + 100.
- American PDE S = K = 100: 6.09005 at 800 x 400 (CRR n = 8000: 6.09028).
- **LSM put grid** (20 points, degree 3, 1e5 + 1e5 antithetic paths, 50 dates per year, seed 1): all within
  3 se + 0.02; worst -0.023 (S = 36, sigma = 0.2, T = 1: 4.4637 against 4.487), which relies on the 0.02 allowance (se
  0.006). 4 of 20 miss the soft 2 se band, all on the low side. The reference is the continuous-exercise value, so part
  of the gap is the 50-date approximation.
- **Bermudan max-call with the specified basis is visibly low**: 8.012 / 13.857 / 21.229 (se 0.035 / 0.042 / 0.045)
  against 8.075 / 13.902 / 21.345. All are inside the hard band [AB_lo - 3 se - 0.03, AB_hi + 3 se] but **below the
  Andersen-Broadie intervals** (soft checks log FAIL). With 4e5 paths the same basis gives 8.040 / 13.870 / 21.287. A
  throw-away experiment with an ordered basis (powers of max, min, max*min, (max - min)^3) and 4e5 paths gave
  8.065 / 13.906 / 21.317, so the shortfall is mostly the basis (plus sampling noise), not the engine.
  `cfg.basis_degree` and `cfg.steps` are ignored for the max-call.
- The LSM standard error is that of the pricing sample only (not the variability of the fitted policy). Regression uses
  Givens QR (no normal equations). Immediate exercise at t = 0 (put only) is one yes/no comparison with the estimate;
  the Bermudan max-call has no t = 0 exercise. Regression paths are stored (paths x dates x assets doubles).
- **Rough Heston stability.** The explicit predictor-corrector blows up when dt^alpha / Gamma(alpha + 2) |dF/dh|
  exceeds a threshold that was as low as 0.43 in a parameter sweep (alpha = 1; 0.6 to 1.2 for smaller alpha).
  `phi(u)` therefore raises the step count for large |u| until that number is <= 0.3, up to
  max(8 * adams_steps, 1600); beyond that it returns 0 only if |phi| < 1e-10 at a smaller resolvable argument on the
  same ray (this assumes |phi| keeps decaying) and throws otherwise. So `adams_steps` is a minimum, and large-u
  evaluations can cost 64 times more or beyond.
- **Cumulants** c1, c2, c4 (COS interval only) come from a 16-point Cauchy integral of ln phi with radius
  min(0.5, 0.2 / sqrt(max(theta, v0) T)); there is no closed form for c4. Moment explosion is not detected beyond the
  non-finite check.
- **The martingale check is weak**: at u = -i the Riccati forcing is exactly 0, so h = 0 and phi(-i) = e^{(r-q)T} holds
  by construction. Stronger checks: the nu = 0 Gaussian CF, a fractional power-series solution of the full Riccati
  (alpha = 0.62, T = 0.1: 5.5e-9 to 1.5e-6) and the alpha = 1 Heston limit.
- **nu = 0 tolerance depends on |a|**: error at N = 800 is 4e-8 / 1e-7 / 7e-7 for a = 0.5 / 1 / 3 (the tested range) and
  about 7e-6 at a = 10 (|h| = 39); the 1e-6 check is not true for all arguments.
- Mittag-Leffler test errors for N = 50..800: 3.71e-5, 1.09e-5, 3.23e-6, 9.60e-7, 2.86e-7 (matches research/02).
- alpha = 1, 2000 steps: Heston COS price differs by -2.8e-7 (N = 500: 5.7851551554 against 5.7851554340); 500 steps
  give -4.5e-6.
- alpha = 0.62 prices (the parameters of `mer_rough`): successive step doublings 200 -> 1600 shrink the change by about
  3.1 each (order 1.64; 1 + alpha = 1.62 predicts 3.07). At 200 steps the price error is of order 2e-4 for T = 0.5 and
  4e-4 for T = 2. No independent (Monte Carlo) price check of the alpha < 1 case exists here.
- Bench rows `pde_cn_400x400`, `pde_american_400x400`, `lsm_1e5`, `rough_heston_cos_n256_s200` were appended to
  `bench/baseline.csv` from a run on a loaded machine (load average about 4 to 5); the older rows were not re-measured.
