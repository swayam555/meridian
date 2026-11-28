# exec: known limits

## WP-17

exec: AC and OW are optimal only under their own models (linear temporary impact; exponential resilience). The
propagator QP assumes linear instantaneous impact f. Nonlinear f is supported in cost evaluation only, not in the
optimiser. The impact experiment measures impact in *our simulator*. Whatever exponent it finds is a property of
the latent-liquidity model and its parameters, not evidence about real markets. orderflow-lab's earlier simulator
gave a linear exponent (0.997), and this experiment may too. Its result is reported, not tuned.

### Pre-registered impact experiment: RESULT (full design, 200 seeds x 6 sizes, 1 h burn-in, threads 4)

The square-root law was NOT reproduced. Outcome sentence: "linear impact (sqrt law not reproduced)".

- Primary (paired with the same seed's no-metaorder control, OLS of log mean I on log Q/V): delta = 1.36, bootstrap
  se 1.89 (OLS se 0.25), 95% bootstrap CI [0.71, 6.72], R2 0.91, 5 of 6 buckets had a positive mean (Q/V = 0.0025 was
  negative and was dropped by the pre-declared rule), 97 of 2000 bootstrap fits had fewer than 3 positive buckets.
  The CI includes 1 and the pass band [0.4, 0.7] is missed.
- Secondary (added after one 60-seed reduced run and before the full run; it never classified the outcome): least
  squares power law on all six bucket means, delta = 1.21, bootstrap se 0.17, CI [0.91, 1.58]. Unpaired: delta 0.96.
- Shape: paired I/sigma is indistinguishable from 0 for Q/V <= 0.02 (-0.021, 0.019, 0.032, 0.044; se 0.04 to 0.05) and
  then rises (0.375 +- 0.051 at 0.04, 0.641 +- 0.054 at 0.08). Read plainly: "linear" is the label the pre-declared rule
  gives (CI includes 1); the data do not establish linear impact either. The curve looks like a threshold (convex at
  small sizes), and the exponent is poorly determined: the log-log fit depends on near-zero buckets, hence the very wide
  CI. A likely but UNTESTED explanation is that the crowd's wide spread (about 5.8 ticks in `mer_flow_sim`) and
  depleted near book absorb small metaorders (5 to 40 lots) without moving the mid.
- The WP-11 smoke (48 seeds, 30 min burn-in) had an impact ratio of 2.45 for 4x size (se roughly 1.5). The full design
  gives about 11.6 on the point estimates between the same two sizes, so the smoke's apparent mild concavity did not
  survive. Decay: paired impact 2 durations after the end is 0.10 of the end value (largest size).
- Parameters were the flow defaults (density slope 20, reveal 5 ticks, memory 600 s, fundamental vol 0.1 tick/sqrt(s),
  unit 5, 60 ticks; NoiseTaker rate 0.2/s), fixed before any run. They were not tuned. Mean V = 2169 lots in the
  burn-in hour (hourly, not daily, volume), sigma = 1.545 ticks per 120 s. All metaorders filled completely.
- Raw data and header: `results/impact_full.csv` (+ `results/impact_full.txt`). The orderflow-lab A9 precedent was
  exponent 0.997.

### Discovered while implementing
- Deviation: exec may not depend on eval (ARCHITECTURE 3), so the "eval stationary bootstrap" is a local iid bootstrap
  over seeds (a stationary bootstrap with mean block 1, as independent seeds have no serial dependence), streams
  make_stream(boot_seed, rep, Bootstrap), independent of the thread count.
- The primary estimator is paired with a control (WORKPLAN gives only I = side (mid_end - mid_start) / sigma); the
  unpaired I is reported as a sensitivity. Children are injected into MarketSim as market IOC orders (no latency, no
  SimVenue) so a 1 h burn-in plus 400 s costs about 0.7 s per run; `ExecStrategy` itself is tested on SimVenue.
  sigma is the sd of the mid change over one metaorder duration (pooled over seeds); it does not affect delta.
- The slow test runs a reduced design (6 seeds x 10 min for determinism at threads 1, 4, 16; 60 seeds x 30 min for
  the t > 5 check) because the full design takes minutes. Under tsan only the determinism part runs, smaller.
- Sum-exp fit: the rate grid must extend below 1/t_max (tail) or the fit is poor (18% max relative error with rates
  in [1/t_max, 1/t_min]). The default [0.3/t_max, 1/t_min] gives 0.2% for the power kernel gamma = 0.4 on [1e-3, 1e3] with
  M = 12 (9 positive terms), soft target 1%, hard 5%. The default was chosen on that case.
- OW cost closed form X^2 / (rho T + 2) was derived here (cost of blocks x0, xT and rate rho x0); a trapezoid grid of
  the same schedule converges at second order (error ratio 4 per doubling), not first.
- The AC discrete-vs-continuous error is O(1/N) because eta~ = eta - gamma tau / 2 differs from eta (needs gamma > 0).
- propagator_optimal computes the full symmetric eigendecomposition (Jacobi) to test convexity: about 1 s at N = 401.
- ExecStrategy: POV volume excludes the strategy's own owner (default 9000); passive children (limit_offset_ticks > 0)
  are cancel/replaced each slot; the end-crossing tries at most 3 times. Extra ExecConfig fields: volume_profile,
  ac_sigma / ac_eta / ac_gamma, ow_rho, own_owner. IsBreakdown opportunity cost uses (end - decision) on the unfilled part.
- No bench: WP-17 lists none.
- ExecStrategy "completes by end": the end-of-horizon crossing order is sent AT `end`, so its fills land one
  latency after `end`. PropagatorState is checked at rel 1e-12 of the L1 sum of terms (signed sums can cancel).
- The pre-declared text was in the source before the first execution. The first execution was a 3-seed timing run
  (seed0 = 900000), then the 60-seed reduced run of the slow test; neither changed a parameter, size, band or the
  primary estimator.
