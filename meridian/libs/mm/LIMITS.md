# mm: known limits

## WP-16

mm: AS and GLFT assume Brownian mid prices and Poisson fills with exponential intensity in depth. The simulated
crowd is not exactly that, so model parameters (A, k, σ) are estimated, and model optimality does not carry over.
The GLFT closed form is Guéant's asymptotic approximation. Results are for one simulated market. Whether AS/GLFT
beat a symmetric quoter on PnL depends on the market. In orderflow-lab, AS reduced inventory risk but lost PnL.

Discovered while implementing:

- **Experiment (H7), checks written down before the experiment ran; no parameter was changed after seeing a result.**
  The declaration was not blind: before writing it I had seen one-seed smoke runs on this market (seed 11 in
  `test_mm_strategy`, seed 1 for 600 s in `mer_mm`, with placeholder A = 0.3, k = 0.5 in the former), which already
  showed the Symmetric quoter earning more than AS. The parameters are the defaults used in those runs. The test was
  later re-run (and edited for tsan only); runs are deterministic. Setting (also in the
  header of `test_mm_experiment_slow.cpp`): latent crowd + NoiseTaker defaults, SimVenue with lognormal latency (entry
  200 us, data 300 us, floor 100 us), zero fees, seeds 1..20 with common random numbers across models, 1800 s burn-in,
  3600 s strategy, γ = 0.1 per tick, size 1, max_inv 10, horizon H = 60 s (Symmetric and AS), σ EWMA half-life 300 s,
  requote 100 ms. A and k come from the depth probe on calibration seeds 101-104 (A = 0.177 /s per resting order,
  k = 0.605 /tick, se 0.041), not from the evaluation seeds. Hard check: mean sd(q) of AS < Symmetric. Soft: GLFT sd(q)
  < Symmetric, AS sd(q) <= 0.8 Symmetric, and the sign of the AS - Symmetric PnL against A8.
  Result (ticks per hour, mean +- se over 20 seeds): Symmetric PnL 826.0 +- 14.7, sd(q) 3.53 +- 0.22, 396 fills/h;
  AS PnL 348.5 +- 10.2, sd(q) 0.646 +- 0.006, 294 fills/h; GLFT PnL 504.6 +- 6.5, sd(q) 0.785 +- 0.004, 363 fills/h.
  Paired against Symmetric: AS -477.5 +- 16.6 PnL and -2.88 +- 0.22 sd(q) (ratio 0.18); GLFT -321.4 +- 13.4 PnL and
  -2.74 +- 0.22 sd(q) (ratio 0.22). So inventory control worked as the mechanism says and, as in orderflow-lab A8, it
  cost PnL, by a much larger margin than A8's -15.4 +- 2.0 (a different market, different units and a different
  strategy; the magnitudes are not comparable). Per-minute Sharpe (iid, per seed, mean): Symmetric 1.39, AS 1.48,
  GLFT 1.88, so on a risk-adjusted view GLFT came out ahead although it earned less. One-second markout per lot:
  1.69 / 0.70 / 1.01. These are properties of one simulated market and one parameter point, not evidence about real
  markets. Why Symmetric earns so much here (mean |q| 4.4 lots held, fills at the touch of a thin, mean-reverting
  latent book) was not investigated further.
- **Grid sweep** (`mer_mm --sweep=1 --models=sym,as,glft --gamma=0.03,0.1,0.3 --kscale=0.5,1,2 --seeds=20`, 27 configs,
  540 runs, about 3 minutes on 4 threads; run after the experiment above, grid chosen before running; the
  first run dropped the Symmetric quoter's k-scale variants and so paired AS / GLFT at k scale 1 and 2 against a
  Symmetric quoter with a different k, which showed spurious PnL gains up to +368; fixed and re-run, same grid): every AS and
  GLFT cell has lower sd(q) than the Symmetric quoter with the same γ and k (paired differences -1.3 to -3.4, each
  more than 7 se). PnL against Symmetric: AS lower in 7 of 9 cells (+26 +- 18 and +7 +- 17 at k scale 0.5 are within
  1.5 se of zero), GLFT lower in 8 of 9 (two of those, -27 +- 17 and -4 +- 22, are within noise; the one
  positive cell is +54 +- 23 at γ 0.3, k scale 0.5, 2.4 se); the cells
  with a k scale of 1 and 2 lose 240 to 600 ticks an hour. `kscale` multiplies the calibrated k fed to the
  strategies; the market is the same. The best configuration by Sharpe was GLFT γ 0.03, k scale 2 (per-minute SR
  2.14), and `mer_mm` printed DSR = 1.000 over 27 trials and PBO = 0.000. Those two numbers say only that the best
  cell beats the grid's selection-bias threshold (E[max SR] = 1.03 for var 0.259) and that the winner in one half of
  the pooled series wins in the other half; with iid per-minute increments pooled over seeds, 27 strongly
  correlated configs and Sharpe ratios this large, they are not evidence of profitability anywhere else.
- **Units.** Prices are ticks, time seconds, sigma ticks per sqrt(second), k per tick, A per second per resting
  order. Inventory q for the models is position / size (order-size units, Δ = 1 in GLFT); `max_inv` is in lots, so
  the bound is |position| <= max_inv exactly (one order per side, a side is quoted only if a full fill stays inside).
- **Symmetric** is the AS spread (same γ, σ, k, H) centred on the mid. It is not the ofl "time-average spread"; the
  only difference between Symmetric and AS in the experiment is the reservation-price skew. H (`horizon_s`) is held
  fixed (the spread would vanish at T otherwise; the research notes name this weakness). H, σ0 (prior vol) and the
  re-quote throttle are additions to `MmConfig` with defaults.
- **GLFT in the strategy** uses the closed form with σ from the EWMA estimate and Q = max_inv / size; the exact
  solution (`glft_solve`) is a library function and is not used by the strategy (it would need a matrix exponential per
  σ update). Closed form versus exact (T - t = 100/η): within 1% for γ = 0.1 and 0.05 at q = 0, ±1, but 4.0% off at
  q = 0 (about 10% on the bid at q = -1) for γ = 0.5, σ = 0.5, k = 1, A = 0.5, Q = 10 (`soft_glft_exact_vs_closed_*` FAIL there, by design a soft check).
  The γ -> 0 hard checks are c1 -> 1/k (abs 1e-6) and c2 -> σ sqrt(eγ/(2kA)) (rel 1e-6), which is 0; the WP's "half-spread
  -> 1/k abs 1e-6" holds for σ = 0.01 (c2/2 = 6e-7). The exact solution is computed on M - λ_min I (so nothing
  overflows) and only ratios of v are meaningful; v(T) = 1 gives quotes exactly c1 (hard check).
- **Intensity estimator.** `fit_intensity` is the WP's log-linear least squares (se from residuals). I added
  `fit_intensity_counts` (weighted, Var ln rate = 1/fills), whose se is shown honest over 200 replications, and a
  `DepthProbe` strategy (post-only one-lot probes at depth 1..8 ticks, cycling every 2 s; exposure from ack to cancel or
  fill) used to calibrate A and k on the simulated market. The probes see fills at the touch of a crowd that is not
  Poisson, so the exponential law is a poor description: on seeds 101-104 depth 0.76: 0.118 /s, 1.78: 0.092, 2.78:
  0.049, 3.76: 0.015, 4.79: 0.003, deeper: no fills. Depths with fewer than 5 pooled fills are dropped from the fit.
  Probe depth is from the mid the strategy last heard of, and exposure starts at the ack the strategy hears of, so it
  is slightly short (a latency of 0.3 ms against 2 s).
- **eval is not a dependency of mm** (cmake/allowed_deps.cmake), so `mer_mm`'s DSR and PBO come from a local copy
  (`grid_stats.{hpp,cpp}`: sharpe_stats, psr, expected_max_sr, dsr, pbo_cscv) checked against the same oracles eval's own
  test_dsr uses (expected max SR 3.2551, sr0 0.10294, DSR 0.766 / 0.957 / 0.473). The `mer_mm` Sharpe uses per-minute
  PnL increments pooled over seeds (iid assumed, as in eval), and PBO uses 8 blocks of the pooled series, so a block
  can straddle two seeds. With a grid of a few dozen strongly correlated configs, DSR and PBO are rough.
- **Strategy mechanics.** Re-quoting uses `modify` (price change, total remaining quantity) at most once per
  `requote_ns`; a modify or cancel that races a fill is answered with UnknownOrder, which is counted separately
  (`unknown_order_rejects`) from post-only and other rejects. In the experiment `other_rejects` is 0 for every run and
  post-only rejects average 0 (Symmetric), 0.65 (AS) and 0.85 (GLFT) per run; UnknownOrder rejects are about 35-38 per
  run-hour. This **deviates from the WP smoke row** ("without rejects except post-only"): the smoke test checks that
  every reject is post-only or UnknownOrder. A dedicated test shows the cause: with market data faster than the ack
  (100 us vs 300 us) there were 144 UnknownOrder rejects on 242 fills, with the ack first there were 0. A partial fill of a
  size > 1 order followed by a modify would resend the pre-fill remaining size; with size 1 (the experiment) this
  cannot happen. The ledger is checked against the venue's fills (position equal, bound respected, bound reached).
- Extra files beyond the WORKPLAN list: `grid_stats.{hpp,cpp}`, `mm_experiment.{hpp,cpp}` (run rig and batch
  runner shared by `mer_mm` and the slow test) and `test_grid_stats.cpp`. The AS port keeps the ofl functions
  (`as_quotes`, `as_own_model`) bit-identical (ofl test numbers reproduce: 64.8889 / 6.48613 / 2.91706 ...).
- PnL is marked to mid at the end with no liquidation cost and no fees; a zero-fee, mark-to-mid world flatters any
  strategy that ends with inventory or trades often.
- `mer_mm` takes `--key=value` only (`qc::Args`), so the sweep is `--sweep=1 --models=sym,as,glft`, not the
  space-separated form sketched in DEMO H7. The ReplayVenue comparison and DEMO's `results/h7_mm.csv` are not done
  here (WP-20); `mer_mm --out=FILE` writes the per-run rows.
- **Bench:** none (the WP lists none).
