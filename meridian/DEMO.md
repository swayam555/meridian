# MERIDIAN — Demo and headline results

One command shows the whole platform: `meridian/tools/run_demo.sh`, which needs a release build.
- It runs the nine acts below in order, writes every number to `meridian/results/`, and prints a final table of
  the 10 headline results.
- Budget: ≤ 15 min wall time and ≤ 3 GB peak RSS on this machine (16 cores, 7 GB RAM). The script measures both
  with `/usr/bin/time -v` and fails if either is exceeded.

**Honesty rules for this file.**
1. Every headline is a measured number produced by a named, seeded command. Nothing is quoted from a paper as if
   Meridian produced it.
2. Each headline states, before it is run, what range is expected and *why*, and what will be reported if the
   expectation fails. Several headlines can come out "negative". Those are shipped as they are.
3. The **Result** fields are filled in by WP-20 with the measured value and the CSV path, and nothing else. If a
   result misses its expectation, the Result field says so in words. The expectation text is not edited
   afterwards.
4. Every market is simulated. No headline is a claim about real markets, real exchanges or live trading.
5. Timings are from one machine, batch-timed (TESTPLAN §9), and include the machine name and date in the CSV.

---

## 1. The showcase: nine acts

`mer_demo <act> [--quick]` runs one act. `run_demo.sh` runs all nine with fixed seeds. `--quick` gives a 1-minute
smoke version, which is what I-9 uses.

| Act | Command (inside run_demo.sh) | What the viewer sees | Libraries | Budget |
|---|---|---|---|---|
| 1 Price | `mer_demo price` | Heston, VG, CGMY and BS via COS: convergence table vs N, COS vs Lewis differential, IV smile, SSVI fit and arbitrage report, Dupire local vol, LV-MC re-pricing | pricing, numerics | 90 s |
| 2 Book | `mer_demo book` | a scripted walk through every order type and STP mode with the event list; then 10⁶ random commands vs the reference engine, 0 mismatches; then an opening auction uncross | exchange | 60 s |
| 3 Wire | `mer_demo wire` | engine → ITCH 5.0 bytes → MoldUDP64 → L3 book builder; depth equal at every step; decode throughput | feed, exchange | 45 s |
| 4 Gateway | `mer_demo gateway` | `mer_gateway_server` on loopback, 16 crowd clients and one AS market maker over TCP for 60 s; RTT histogram; stop; `mer_replay` twice gives the same hash; kill -9 mid-run, recover, replay | gateway, journal, mm, flow | 120 s |
| 5 Sim | `mer_demo sim` | latent-liquidity crowd market: stylised facts (spread, depth profile, return autocorrelation, Hawkes fit of order arrivals, OFI → Δmid regression) | flow, numerics | 60 s |
| 6 Backtest + MM | `mer_demo mm` | Symmetric vs AS vs GLFT market makers in SimVenue over 20 seeds; ReplayVenue on the recorded ITCH for comparison; DSR across the parameter grid | backtest, mm, eval | 120 s |
| 7 Execution | `mer_demo exec` | AC frontier and OW schedule; then the pre-registered metaorder impact experiment (6 sizes × 200 seeds, parallel) with the fitted exponent and CI | exec, flow, eval | 150 s |
| 8 Alpha | `mer_demo alpha` | cointegration screen → OU → Kalman pairs strategy; and OFI/microprice features → purged-CV GBT signal; both with DSR and PBO; plus a pure-noise control | alpha, ml, eval, backtest | 120 s |
| 9 Risk + portfolio | `mer_demo risk` | GARCH-t returns → Ledoit-Wolf → min-var, ERC, HRP, max-Sharpe, BL, Kelly → VaR/ES (hist, normal, EVT) → Kupiec, Christoffersen and Basel traffic light; plus American PDE and LSM, Bermudan vs Andersen-Broadie, and rough Heston | risk, portfolio, pricing | 120 s |

The serial budget is about 14.75 min, which leaves little margin. `run_demo.sh` therefore runs act 7's parallel part
with `threads = 12`, and runs the act 1 and act 9 pricing work in the background while act 2 runs. Determinism
makes the output independent of this scheduling. If the
budget is still missed, the script uses the documented reduced sizes (`--sizes reduced`, about 60%) and says so in
the summary.

RSS budget: act 7 holds 1200 runs' summary rows only, not paths, and stays under 1 GB. Act 4 keeps the journal on
disk. The largest single allocation is the LSM path matrix: 10⁵ paths × 50 dates × 8 B = 40 MB. The 3 GB cap leaves
margin for the parallel acts.

---

## 2. Headline results (10)

Each headline has: **Claim** (the template sentence that will be printed), **Experiment** (exact command, seeds,
sizes), **Measured as**, **Expected** (pre-declared range and reasoning), **If not** (what is reported instead),
**Result** (filled by WP-20) and **CSV**.

### H1 — Heston COS prices to 1e-8 with N = 500 terms, and converges exponentially

- **Claim:** "Heston call (Fang-Oosterlee parameters) = 5.785155434 at N = 500, |error| < 1e-8 vs our N = 4096
  reference; the error-vs-N table shows the convergence rate down to the double-precision floor."
- **Experiment:** `mer_price cos-convergence --model heston --params fo2008 --N 32,64,96,128,160,192,256,384,500,4096`.
- **Measured as:** the absolute difference to the N = 4096 value, and the time per price (bench row
  `cos_heston_n256`).
- **Expected:** price at N = 500 equals 5.785155434 within abs 1e-8. This is [H]: two independent integration
  methods (COS and Lewis, D-6) agree on it. The convergence values N = 64 ≈ 5.77236 and N = 160 ≈ 5.7851329 are [S]
  and are printed next to ours. Exponential decay of the error (roughly a constant factor per +64 terms) is expected but [S]: the table shows
  it, nothing asserts it. Time per price ≤ 50 µs at N = 256 [S target].
- **If not:** the published 5.785155450 differs from our value by 1.6e-8. We report our converged digits, never
  the published ones. If the convergence is not exponential for some N (truncation range L too small), the table
  shows the plateau, and LIMITS.md gets the L used.
- **Result:** Price at N = 500 is 5.785155433953; |error| 4.72e-11 against 5.785155434 (met, abs 1e-8) and 2.98e-12 against our
  N = 4096 value 5.785155433956. |error vs N = 4096| for N = 32/64/96/128/160/192/256/384: 2.5e-1, 6.2e-3, 3.3e-3, 4.1e-4,
  7.5e-6, 1.3e-5, 6.1e-8, 5.2e-10. The decay is roughly exponential but not monotone (N = 192 is worse than N = 160). Our
  N = 64 and N = 160 prices (5.778911, 5.785163) differ from the [S] values 5.77236 and 5.7851329. Time per price at
  N = 256: 66 us, **target of 50 us missed**. Command used: `mer_demo price`. AMD Ryzen 7 5700U, 16 hardware threads, 2026-11-28, shared desktop (load average about 6-11).
  CSV: `results/h1_cos_convergence.csv`
- **CSV:** `results/h1_cos_convergence.csv`

### H2 — Matching engine and feed throughput

- **Claim:** "The matching engine processes X M commands/s (60% add, 30% cancel, 10% marketable, 1 symbol) and the
  ITCH decoder Y M msg/s, single core."
- **Experiment:** `mer_bench_engine` (rows `engine_mix_1sym`, `engine_mix_8sym`, `engine_deep_1e6`) and
  `mer_bench_feed` (`itch_decode_mix`). Median of 3 runs via `tools/bench_all.sh`.
- **Measured as:** Mops/s = 1e3 / ns_p50 per op.
- **Expected:** engine ≥ 4 Mops/s, ITCH decode ≥ 50 M msg/s. Both are [S] design targets. The basis: orderflow-lab
  measured 8.66 Mops/s on a simpler book, and Meridian does more per operation (STP, modify, queue_seq, hashing
  hooks). A result between 2 and 4 Mops/s would be unremarkable.
- **If not:** report the number as it is, with a `perf record`-free breakdown from the 3 bench rows (deep book vs
  shallow), and note which target was missed. No optimisation is done to make the headline.
- **Result:** Median of 3 runs: engine mix 4.75 M commands/s (1 symbol), 4.63 (8 symbols), **3.69 with 10^6 resting orders (below
  4: missed for the deep book)**; ITCH decode **48.1 M msg/s, target of 50 missed** (a separate `bench_all.sh` run: 49.1).
  Targets met for the 1- and 8-symbol mixes only. AMD Ryzen 7 5700U, 16 hardware threads, 2026-11-28, shared desktop (load average about 6-11).
  CSV: `results/h2_throughput.csv`
- **CSV:** `results/h2_throughput.csv`

### H3 — Correctness by volume: differential, property and fuzz

- **Claim:** "N₁ M engine commands checked bit-for-bit against an independent reference engine, N₂ QPs
  cross-checked between two solvers, N₃ M fuzz executions across 6 targets: 0 mismatches, 0 crashes, 0 UB reports."
- **Experiment:** the release run of `-L diff`, `-L prop` and `-L fuzz` (including slow), plus a 10⁷-iteration run
  per fuzz target with seed 1. WP-20's `run_demo.sh --with-fuzz-long` is optional, and its default is to read the
  WP hand-off counts from `results/fuzz_long.csv`.
- **Measured as:** counts summed from each test's printed `DIFF-COUNT` / `FUZZ-COUNT` lines.
- **Expected:** at least 4·10⁷ engine commands (D-1 slow: 20 × 2·10⁶), 200 QPs, and more than 6·10⁷ fuzz executions.
  0 failures is the only acceptable outcome, because any failure blocks the WP.
- **If not:** not applicable. A failure is a bug and is fixed before the demo ships. The headline states
  explicitly that the fuzzer is blind mutational (not coverage-guided) and that "0 crashes" is evidence of
  robustness, not proof.
- **Result:** 51.0 M engine commands checked against the reference engine (4e7 plain flow + 1e7 every order type + 1e6 in act 2;
  expected >= 4e7: met), 200 QPs cross-checked (met), 60.47 M fuzz executions across 6 targets (1e7 each with seed 1 plus
  the short ctest-sized runs; expected > 6e7: met): 0 mismatches, 0 crashes. UBSan suite 223/223 with no UB report; the
  long fuzz runs themselves had no sanitizer. The fuzzer is blind mutational, not coverage-guided: "0 crashes" is evidence
  of robustness, not proof. 2026-11-28.
  CSV: `results/h3_correctness_counts.csv` (long runs: `results/fuzz_long.csv`)
- **CSV:** `results/h3_correctness_counts.csv`

### H4 — The journal is the truth: replay and crash recovery

- **Claim:** "A 60 s live gateway session (16 clients, nondeterministic arrival) replays to the identical engine
  state hash twice, and snapshot + tail equals full replay. Under 5 SIGKILLs and 7 torn writes, recovery always
  returned a committed prefix whose replay matched the recorded checkpoint hash. Replay speed: X M records/s."
- **Experiment:** act 4 plus I-1 and I-10 at demo size. `mer_replay --journal results/gw/ --twice --snapshots
  5`.
- **Measured as:** exact hash equality (boolean, 64-bit digests printed) and records/s from bench row
  `replay_1e6`.
- **Expected:** equality always. That is [H]: replay is a pure function of the journal. Replay is faster than
  1 M records/s [S].
- **If not:** a hash mismatch is a release-blocking bug. Out of scope, and stated in the claim's footnote:
  durability across power loss (no fsync-ordering guarantees are tested on real hardware), and disks other than
  this one.
- **Result:** Live session (60 s, 16 ZI clients + 1 AS maker over TCP): 7268 commands; two full replays and 5 snapshot-plus-tail
  reconstructions all equal the live engine hash (met); client fill ledgers equal the journal's. Kill -9 mid-run during a
  4-client flood: 358183 records recovered, replayed twice and from 2 snapshots to the same hash (a self-consistency check:
  a killed server leaves no checkpoint to compare with). The recorded-checkpoint claim is I-10: 5 SIGKILLs and 7 truncated
  segments, 896 checkpoint hashes matched. Engine replay 5.3 M records/s on the 7269-record live journal (4.7 in an earlier
  run; met, > 1 M); `replay_1e6` (10.6 M records/s) replays a key-value state machine, not the engine. No power-loss claim.
  AMD Ryzen 7 5700U, 16 hardware threads, 2026-11-28, shared desktop (load average about 6-11).
  CSV: `results/h4_replay.csv`
- **CSV:** `results/h4_replay.csv`

### H5 — Gateway loopback round trip

- **Claim:** "Order → ack round trip over loopback TCP through the full path (parse, session, SPSC hop, WAL
  append, match, SPSC hop, send): p50 = X µs, p99 = Y µs; Z k orders/s sustained with 16 clients; 0 lost or
  duplicated acks."
- **Experiment:** `mer_bench_gateway` row `loopback_rtt` (1000 pings × batches), plus act 4's 16-client run.
- **Measured as:** per-ping RTT, client-side `qc::now_ns`. A single RTT is about 20× the 1.4 µs timer floor, so it
  is timed per ping, not batched. Throughput = acks / wall time.
- **Expected:** p50 ≤ 50 µs [S target], with the p99 expected at several times p50 (no CPU pinning, no busy-poll
  tuning). Ack loss = 0 [H]: tested in WP-10 and I-2.
- **If not:** report the numbers. The WAL append without fsync per message is part of the path; the headline says
  which fsync policy was used (batch). The claim never compares itself to a real exchange.
- **Result:** Single order, full path with the journal on: p50 32.9 us, p99 48.8 us over 10000 pings (met, p50 <= 50). Journal off
  (`mer_bench_gateway`): p50 31.6 us, p99 39.5 us. **The p99 is only about 1.5 times the p50, not "several times".**
  16-client flood (window 64, journal on): 349 k order replies/s (497 k commands/s), RTT p50 2.2 ms, p99 4.8 ms
  (queueing), 0 lost or duplicated acks. Paced 60 s live session (about 75 orders/s): p50 282 us, p99 580 us. Fsync policy:
  none per message and no batched fsync (mapped file; `msync(MS_ASYNC)` only at server stop). AMD Ryzen 7 5700U, 16 hardware threads, 2026-11-28, shared desktop (load average about 6-11).
  CSV: `results/h5_gateway_rtt.csv`, `results/h5_gateway_bench.csv`
- **CSV:** `results/h5_gateway_rtt.csv`

### H6 — Square-root impact: reproduced or not (pre-registered)

- **Claim (one of two, chosen by the data):**
  - (a) "In Meridian's latent-liquidity simulator, metaorder impact scales as (Q/V)^δ with δ = X [CI lo, hi]: a
    concave, square-root-like law."
  - (b) "In Meridian's latent-liquidity simulator, impact was linear: δ = X [CI lo, hi] includes 1. The sqrt law
    was **not** reproduced."
- **Experiment:** `mer_impact --config default --sizes 0.0025,0.005,0.01,0.02,0.04,0.08 --seeds 200 --threads
  12`. This is exactly the WP-17 pre-registered design: TWAP market children, impact in units of σ, OLS on log-log
  bucket means, and a stationary-bootstrap CI over seeds.
- **Measured as:** δ, its 95% CI, R² of the log-log fit, the decay ratio after 2× duration, and the
  latent-liquidity parameters (also in the CSV header).
- **Expected:** (a) needs δ ∈ [0.4, 0.7] with the CI excluding 1.
  - Theory (Donier-Bonart-Mastromatteo-Bouchaud) predicts δ ≈ 0.5 for a latent book with linear density.
  - The precedent cuts the other way: orderflow-lab A9, with a simpler crowd, found δ = 0.997. **We do not know
    in advance which happens.** RISKS R2 explains why it may fail: the memory time and the reveal band have to be
    in the right regime relative to the metaorder duration.
- **If not:** outcome (b) is reported, with the parameters and the A9 precedent. A δ in (0.7, 1) with the CI
  excluding 1 is reported as "concave but steeper than sqrt". The parameters are never re-tuned after seeing the
  result. Any later re-run with different parameters is a new, separately labelled experiment.
- **Result:** **Outcome (b): the square-root law was NOT reproduced.** delta = 1.36, 95% CI [0.71, 6.72], R2 0.91, 5 of 6 buckets
  positive (the pass band [0.4, 0.7] is missed; the CI includes 1). Secondary NLS delta 1.21 [0.91, 1.58]. Decay ratio
  0.10. Paired impact in sigma units for Q/V = 0.0025 to 0.08: -0.021, 0.019, 0.032, 0.044, 0.375, 0.641: indistinguishable
  from zero up to 0.02, so the data do not establish linear impact either. Latent parameters: density slope 20, reveal 5
  ticks, memory 600 s, fundamental vol 0.1; 200 seeds. Nothing was re-tuned.
  CSV: `results/h6_impact.csv`
- **CSV:** `results/h6_impact.csv` (per-seed rows plus the fit)

### H7 — Market making: inventory control vs PnL (no winner assumed)

- **Claim:** "Over 20 seeds in the simulated market, AS and GLFT cut inventory sd by X% and Y% vs a symmetric
  quoter; mean PnL per hour was A ± se (Sym), B ± se (AS), C ± se (GLFT). Best-of-grid Sharpe deflated by DSR over
  K configurations = D."
- **Experiment:** `mer_mm --sweep --models symmetric,as,glft --seeds 20 --grid gamma=…,k_est=…` in SimVenue (act 6);
  the same strategies on the ITCH recording in ReplayVenue for comparison.
- **Measured as:** sd(q), PnL mean ± se, fills, adverse-selection markout at 1 s and 10 s; eval DSR using the
  grid's trial count and SR variance; PBO over the grid.
- **Expected:**
  - sd(q)_AS < sd(q)_Symmetric. This is the only hard check: inventory control is the mechanism.
  - PnL ranking: no expectation. The precedent, orderflow-lab A8, found AS halved sd(q) but lost PnL: −15.4 ± 2.0.
    The same could happen here, because the crowd is not the model's Poisson/Brownian world.
  - DSR of the best config: below 0.95 is likely with only 20 seeds and a grid of more than 10 [S].
  - The SimVenue vs ReplayVenue gap shows the cost of ignoring impact and the queue model. Its sign is expected
    (replay looks better), but its size is not predicted.
- **If not:** if sd(q)_AS ≥ sd(q)_Sym, that is a bug in the AS implementation or the estimators and blocks the
  demo. Every PnL outcome is shipped as measured.
- **Result:** gamma 0.1, 20 seeds, ticks per hour: Symmetric PnL 826 +- 15, sd(q) 3.53; AS 348 +- 10, sd(q) 0.65 (paired ratio 0.18);
  GLFT 505 +- 7, sd(q) 0.79 (ratio 0.22). sd(q)_AS < sd(q)_Sym (met). **The inventory-aware quoters earn less than the
  symmetric one** (AS -478 +- 17, GLFT -321 +- 13). Grid of 27: DSR 1.000 per seed on average over 20 seeds, PBO
  0.034 +- 0.011: **the expectation "DSR below 0.95" is missed**; with strongly correlated configs and iid-assumed minute
  returns this is not evidence of profitability. ReplayVenue on the recorded strategy-free market: Symmetric 1066, AS 835,
  GLFT 894, i.e. replay looks better by 240 / 487 / 389 ticks (sign as expected).
  Command used: `mer_demo mm`.
  CSV: `results/h7_mm.csv`, `results/h7_mm_grid.csv`
- **CSV:** `results/h7_mm.csv`

### H8 — Alpha with the overfitting tax shown

- **Claim:** "Pairs strategy on a planted cointegrated pair: SR = X, DSR = Y over K configs, PBO = Z. ML (GBT on
  OFI and microprice, purged CV): out-of-sample AUC = A ± se, strategy DSR = B. Pure-noise control: PBO = C,
  DSR = D."
- **Experiment:** `mer_pairs --grid 3x3x3 --seeds 11` and `mer_signal --grid 12 --cv purged:k=5,embargo=0.01` (act
  8). The control runs the same grid on 50 iid N(0,1) series (and labels shuffled for the ML).
- **Measured as:** eval sharpe_stats, DSR with the honest trial count (every config tried), PBO by CSCV with S = 16,
  and purged-CV AUC.
- **Expected:**
  - Planted pair: DSR > 0.95 and PBO < 0.1, because the edge is planted and strong, as in the WP-09 "real edge"
    test [S].
  - Noise control: PBO ∈ [0.35, 0.65] (hard backstop), soft [0.45, 0.55]. DSR of best noise config < 0.95 [S].
  - ML AUC on simulated OFI: weakly above 0.5 is plausible, because OFI has a contemporaneous, not predictive, link
    to Δmid. We expect 0.50-0.56 [S]. AUC on shuffled labels: 0.5, soft ±0.01, hard ±0.03 (the WP-14 purged-CV band).
- **If not:** a noise-control DSR > 0.95 or a PBO outside the band is a bug (evaluation leakage). Any ML AUC is
  shipped as measured, including "no edge".
- **Result:** All figures are means over seeds +- se. Planted pair (11 seeds): Engle-Granger rejects in 11/11; best-config SR 0.181 +-
  0.021 per 10 s sample; **DSR 0.61 +- 0.11 (expected > 0.95: missed); PBO 0.145 +- 0.040 (expected < 0.1: missed)**. ML
  (11 seeds, purged CV): AUC logistic 0.751, ridge 0.751, GBT 0.737 (+- 0.007), **far above the expected 0.50-0.56
  (missed)**; it reflects the mechanics of the zero-intelligence simulator. **The signal loses money after the spread**:
  best of 12 configs -1508 +- 62 tick-lots, DSR 0.000, PBO 0.012 (low only because "higher threshold loses less" is
  stable). Shuffled labels: AUC 0.505, 0.505, 0.504 +- 0.008 (inside the soft band). Noise control (50 series, 20 seeds):
  PBO 0.557 +- 0.044 (inside the hard band [0.35, 0.65]; **outside the soft [0.45, 0.55]**), DSR 0.50 +- 0.04 (< 0.95, met).
  Command used: `mer_demo alpha`.
  CSV: `results/h8_alpha.csv`
- **CSV:** `results/h8_alpha.csv`

### H9 — American and Bermudan prices inside the literature bounds

- **Claim:** "American put (S = K = 100, σ = 0.2, r = 0.05, T = 1): PDE 6.09x vs converged binomial 6.09028;
  LSM American puts on the 20-point Longstaff-Schwartz grid within 3 se + 0.02 of the FD references; Bermudan
  max-call LSM lower bounds 3/3 inside or just below the Andersen-Broadie intervals; rough Heston with α = 1
  reproduces Heston to 1e-6."
- **Experiment:** `mer_american pde --grid 800x400`, `mer_american lsm --paths 100000 --pricing-paths 100000`,
  `mer_american bermudan --paths 200000`, `mer_rough --alpha 1 --steps 2000` (act 9).
- **Measured as:** absolute error vs the references; MC se; count inside AB intervals.
- **Expected:** PDE within 2e-3 of 6.090 [H]. LSM within 3 se + 0.02 [H-stat]: LSM is low-biased, so most points
  sit slightly below. Bermudan: inside [AB_lo − 3 se − 0.03, AB_hi + 3 se] hard. Inside the AB interval itself is
  soft: an LSM lower bound may sit just below. α = 1 → Heston abs 1e-6 [H].
- **If not:** an LSM point below the hard band means a bad basis or ITM filter (a bug). A point inside the hard band
  but outside AB is reported as "low-biased by X".
- **Result:** PDE 800 x 400: 6.09005 against CRR n = 8000 6.09028 (difference -2.3e-4; met). LSM put grid: 20/20 within 3 se + 0.02
  (met), 16/20 within 2 se, 16/20 below the reference, worst -0.0233. Bermudan max-call S0 = 90/100/110: 8.021 / 13.853 /
  21.272 (se 0.025 / 0.029 / 0.032): 3/3 inside the hard band, **0/3 inside the Andersen-Broadie intervals (all low-biased,
  below)**. Rough Heston at alpha = 1, 2000 Adams steps: 5.785155217, |difference| 2.2e-7 from Heston (met, 1e-6).
  Command used: `mer_demo american`.
  CSV: `results/h9_american.csv`
- **CSV:** `results/h9_american.csv`

### H10 — VaR backtesting catches the fat-tail mistake

- **Claim:** "On 2750 out-of-sample days of GARCH-t4 returns, 99% 1-day VaR exceptions: normal-parametric X
  (expected 27.5; Kupiec LR = …, p = …), historical Y, EVT-POT Z; Basel traffic light per 250-day window."
- **Experiment:** `mer_risk backtest --dgp garch-t4 --days 3000 --window 250 --models normal,hist,evt --seed 5`
  (act 9).
- **Measured as:** exception count, Kupiec LR_uc, Christoffersen LR_ind and LR_cc, and the fraction of 250-day
  windows in each Basel zone.
- **Expected:** the normal model under-reserves for t4 tails.
  - Arithmetic: a unit-variance t4 has its 99% quantile at 3.746947/√2 ≈ 2.649 vs the normal 2.326, so the normal
    VaR's exceedance rate is about 1.5%. The figure is from the t4 tail at 2.326·√2 ≈ 3.29; this reasoning is [S].
    It predicts about 40 exceptions vs 27.5, and a Kupiec rejection at 5% is likely but not certain.
  - EVT and historical should be close to 27.5 [S].
  - GARCH filtering moves all three. Our expectation is directional only.
  - The Kupiec formula and its table are [H] (WP-06). The counts are measured.
- **If not:** if the normal model is *not* rejected, report that. 2750 days may be too few at this fat-tail
  strength, and the per-window Basel zones carry the story instead.
- **Result:** 2750 out-of-sample days, seed 5, expected 27.5: normal 63 exceptions (Kupiec LR 33.9, p < 1e-4; rejected as expected, but
  far above the "about 40"), historical 44 (LR 8.5, p 0.0036), EVT 38 (LR 3.6, p 0.057). **"Historical and EVT close to
  27.5" is missed**: historical is rejected too. Christoffersen LR_ind 8.7 / 11.9 / 5.8: exceptions cluster, because the
  three models ignore volatility clustering. Basel 250-day windows green/yellow/red: normal 0.55/0.27/0.18, historical and
  EVT 0.73/0.18/0.09. GARCH-filtered normal 40 and historical 34 exceptions. Over 20 further seeds: normal 55.4 +- 1.6
  (Kupiec rejects 20/20), historical 42.8 (70%), EVT 39.5 (55%).
  CSV: `results/h10_var_backtest.csv`
- **CSV:** `results/h10_var_backtest.csv`

---

## 3. What the demo deliberately does not claim

- No claim of profitability. Every strategy result is in a simulator Meridian wrote, with costs and latency
  Meridian chose.
- No claim of exchange conformance. The ITCH 5.0 encoder and decoder follow the public spec layout, but the
  golden bytes are hand-assembled in-repo (RISKS R7). No real NASDAQ file is used or redistributed.
- No latency claim beyond loopback on this machine.
- No claim that the sqrt law holds or fails in real markets. H6 is about the simulator.
- Benchmarks are p50s of batch-timed loops, not hardware-timestamped tail latencies.

## 4. Results index (filled by WP-20)

| ID | One-line result | Expected met? | CSV |
|---|---|---|---|
| H1 | 5.785155434 reproduced (4.7e-11); 66 us per price at N=256 | Price yes; 50 us target missed | results/h1_cos_convergence.csv |
| H2 | engine 4.75 M/s (1 sym), 3.69 M/s (deep); ITCH 48.1 M msg/s | Partly: deep book and ITCH targets missed | results/h2_throughput.csv |
| H3 | 51.0 M diff commands, 200 QPs, 60.47 M fuzz executions: 0 mismatches, 0 crashes | Yes | results/h3_correctness_counts.csv |
| H4 | replay and recovery hashes identical; 896 checkpoints; 5.3 M records/s | Yes | results/h4_replay.csv |
| H5 | ping p50 32.9 us, p99 48.8 us (journal on); 349 k replies/s; 0 lost | p50 and acks yes; p99/p50 smaller than expected | results/h5_gateway_rtt.csv |
| H6 | sqrt law NOT reproduced: delta 1.36, CI [0.71, 6.72] | No: outcome (b) | results/h6_impact.csv |
| H7 | AS/GLFT cut sd(q) by 82%/78% but earn less than symmetric | sd(q) yes; DSR expectation missed | results/h7_mm.csv |
| H8 | pair DSR 0.61, PBO 0.145; ML AUC 0.75 but loses money; noise PBO 0.56 | No: pair DSR/PBO and ML AUC missed | results/h8_alpha.csv |
| H9 | PDE 6.09005; LSM 20/20; Bermudan 3/3 in hard band, all below AB; rough-Heston limit 2.2e-7 | Hard yes; Bermudan inside AB missed | results/h9_american.csv |
| H10 | exceptions normal 63, hist 44, EVT 38 (expected 27.5) | Normal rejected yes; hist/EVT near 27.5 missed | results/h10_var_backtest.csv |
