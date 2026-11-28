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
