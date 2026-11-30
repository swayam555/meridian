# Meridian

### A quantitative-trading platform in C++20: an exchange you can connect to, the market data it publishes, a crash-safe event log, risk and portfolio maths, and option pricing — each piece checked against closed forms, published numbers, or an independent reference.

**Status: all 20 planned work packages are published and passing.** The end-to-end demo (`mer_demo`, with the result tables in
`meridian/results/`) and the plan are in [`meridian/DEMO.md`](meridian/DEMO.md) and [`meridian/WORKPLAN.md`](meridian/WORKPLAN.md).
Nothing here is a trading system and nothing is investment advice.

```
 simulated crowd ──▶ ┌────────────────────┐ ──▶ ITCH-style feed ──▶ order-book rebuilder
 (Hawkes, latent     │  matching engine   │
  liquidity)         │  limit/market/IOC/ │ ──▶ crash-safe journal ──▶ deterministic replay
                     │  FOK/stop/iceberg/ │
 TCP clients ──────▶ │  peg + auctions    │ ──▶ TCP gateway replies
 (binary protocol)   └────────────────────┘
                                   pricing · risk · portfolio · evaluation (separate libraries)
```

## What is built (all with tests; release, UBSan and TSan builds are green)

| Library | What it does | Checked against |
|---|---|---|
| `core` | lock-free SPSC ring, CRC32C, state hashing, arenas, in-repo fuzz and benchmark harness | RFC 3720 CRC vectors, FNV reference values, slicing-by-8 vs bitwise on 10,000 random inputs |
| `numerics` | two QP solvers (ADMM, active-set), eigen solver, Levenberg–Marquardt, quadrature, special functions | quadprog textbook example exactly, 200 random QPs, AS241 normal quantile to 1e-15 |
| `pricing` | Black–Scholes, Heston / Variance-Gamma / CGMY / Merton by the COS and Lewis methods, SABR, SVI/SSVI with no-arbitrage checks, Dupire local volatility, calibration, forward-mode Greeks, rough Bergomi, American options (finite differences, Longstaff–Schwartz Monte Carlo), Bermudan max-call, rough Heston | Fang–Oosterlee benchmark prices (Heston 5.785155434), put–call parity, closed-form Greeks to 1e-12, independent 40-digit checks for SVI, American put 6.09005 vs the published 6.090, rough Heston against its classical Heston limit |
| `journal` | memory-mapped write-ahead log with crash recovery and replay | 500 torn-tail cuts, bit-flip detection, 20 SIGKILL runs, snapshot+tail replay hashes |
| `exchange` | multi-symbol matching engine: limit, market, IOC, FOK, stop, iceberg, pegged, post-only, self-trade prevention, opening/closing auctions | a second, deliberately simple reference engine: 40M+ random commands with zero mismatches; hand-worked scenarios |
| `feed` | ITCH 5.0 encoder/decoder, MoldUDP64, L3 book rebuilt from the feed | all 23 message lengths vs the Nasdaq spec; rebuilt book equals the engine's through auctions, icebergs, stops and pegs |
| `gateway` | TCP server and client with a binary protocol, sessions, a sequencer that journals every command | 16 clients × 50,000 orders: no lost or duplicated replies; journal replay equals the live state hash |
| `risk` | VaR / expected shortfall, GARCH, EWMA, extreme-value tails, Ledoit–Wolf shrinkage, Kupiec / Christoffersen tests | closed-form normal VaR/ES, exact Kupiec table, Marchenko–Pastur edges |
| `portfolio` | min-variance, max-Sharpe, Black–Litterman, risk parity, hierarchical risk parity, Kelly | closed forms to 1e-8, numpy/scipy reference values |
| `eval` | probabilistic and deflated Sharpe, probability of backtest overfitting, purged / combinatorial cross-validation | worked deflated-Sharpe example, brute-force overfitting probability |
| `backtest` | event-driven backtester: simulated venue and ITCH-replay venue, latency, fees, queue-position fill models (risk-averse, probabilistic, exact L3 FIFO), parameter sweeps | no look-ahead proven over 10^4 events, idle strategy leaves the simulator hash unchanged, hand-computed fees/ledger/queue cases, bit-identical on 1/4/16 threads |
| `ml` | ridge, elastic net, logistic regression, gradient-boosted trees, small MLP, fractional differentiation, triple-barrier labels, purged CV | closed forms and independent solves to 1e-8..1e-10, backprop gradients vs numerical to 1e-6, GBT bit-identical on 1/4/16 threads |
| `exec` | Almgren–Chriss, Obizhaeva–Wang, transient-impact propagator, TWAP/VWAP/POV/implementation-shortfall, pre-registered impact experiment | closed forms, optimiser vs Obizhaeva–Wang within 1% |
| `alpha` | ADF, Engle–Granger, Johansen, Ornstein–Uhlenbeck thresholds, Kalman pairs trading, order-flow ML signal | statsmodels reference values to 1e-8, ADF size and power by simulation |
| `mm` | Avellaneda–Stoikov and GLFT market making (closed form and exact), volatility and fill-intensity estimators, a quoting strategy, Sharpe/PBO helpers | closed forms, exact GLFT vs closed form, hand-checked strategy cases |
| integration tests | ten cross-library scenarios: journal replay, gateway with a market maker, simulator vs replayed fills, execution vs market maker, pricing surface, risk and portfolio, signal pipeline, crash recovery | identical state hashes after replay; simulator and replay fills agree exactly on runs the test order did not disturb |
| `flow` | Hawkes order-flow simulation and fitting, latent-liquidity crowd, order-flow imbalance, micro-price | stationary rate within statistical error; residual KS test |

Selected measured numbers (one machine, noisy, see each library's `bench/baseline.csv`): matching engine about 4.8–4.9 M operations/s
(p50 ~180 ns); ITCH decode ~48–50 M messages/s; journal append 64 B in ~100 ns; gateway loopback round trip p50 about 30 µs.

## Honest limits

- **Square-root impact law: not reproduced.** Pre-registered experiment (200 seeds, 6 order sizes, pass band 0.4–0.7 written into the
  source before running, no parameter tuning): fitted exponent 1.36 with a 95% interval of 0.71 to 6.72. The rule labels this
  "linear", but the exponent is poorly determined: impact is near zero for small orders and jumps for the largest ones. Raw output is
  in `meridian/libs/exec/results/`.
- **The ML signal does not make money.** Purged cross-validation AUC is about 0.75–0.77 on simulated data, yet all 12 configurations
  lose after crossing the spread.
- **Market making:** over 20 seeds the inventory-controlled quoters (Avellaneda–Stoikov, GLFT) cut inventory spread by about 80% but
  earned less than the symmetric quoter (349 and 505 against 826 ticks per hour). No fees or liquidation costs are modelled.
- **Bermudan max-call prices fall below the published intervals** (8.012 / 13.857 / 21.229); the regression basis limits the
  Monte Carlo estimate. The check is logged as a soft failure.
- The American-option finite-difference solver can **under-resolve without warning** at low volatility and high rates
  (0.235 instead of 0.304 in one case). Rough Heston with roughness below 1 has no Monte Carlo cross-check.
- Simulator and replayed fills agree exactly only when the test order does not change how the other agents behave (61 of
  96 runs). That condition was added after the first version of the test failed.
- Some speed targets are missed: ITCH decode 48.1 M/s against 50 M, a Heston COS price 66 µs against 50 µs.
- scikit-learn agreement is not claimed for the Ledoit–Wolf estimator.
- The matching engine and its reference engine were written by the same author, so they can share a misreading of a rule. One such
  bug (fill-or-kill vs self-trade prevention) was found and fixed.
- The journal survives a process crash but has **no power-loss durability**, and a full disk crashes the process.
- The ITCH codec was verified against the Nasdaq specification, not against real exchange capture files.
- A research-note claim about SSVI no-arbitrage (any γ in (0,1)) turned out to be wrong and was corrected in code; the Heston fourth-cumulant constant in the note was right and an early numerical value in the code was wrong. Both are logged in `LIMITS.md`.
- Some benchmark targets are marginal or missed (e.g. 1M-deep book 3.95 M ops/s against a 4 M soft target); see the `LIMITS.md` in each library.
- Every library has a `LIMITS.md` listing deviations from the plan and open issues.

## Build and run

No system compiler is needed: the toolchain is `zig c++` installed from PyPI.

```bash
uv venv .toolchain/.venv
uv pip install --python .toolchain/.venv/bin/python ziglang cmake ninja

QC_JOBS=4 ./build.sh release --test     # build + all tests (about 4 minutes)
./build.sh ubsan --test                 # undefined-behaviour sanitizer
./build.sh tsan --test                  # thread sanitizer (parallel tests)
```

Run the demo acts with `mer_demo <act>` or `meridian/tools/run_demo.sh` (about 8 minutes). Examples (after a release build): `build/release/meridian/libs/exchange/mer_book --scenario auction`,
`mer_price --model heston --convergence`, `mer_american`, `mer_rough`, `mer_itch_tool`, `mer_gateway_server`, `mer_journal_tool`, `mer_risk`, `mer_eval`.
(Use `QC_JOBS=4` on small machines.)

## Design and research

- [`meridian/ARCHITECTURE.md`](meridian/ARCHITECTURE.md) — modules, dependency graph, interfaces
- [`meridian/WORKPLAN.md`](meridian/WORKPLAN.md), [`TESTPLAN.md`](meridian/TESTPLAN.md), [`DEMO.md`](meridian/DEMO.md), [`RISKS.md`](meridian/RISKS.md)
- [`research/`](research/) — three research notes (microstructure & backtesting; pricing, volatility & risk; stat-arb, ML & platform
  engineering). Citations, benchmark numbers and formulas were checked against sources; items that could not be confirmed are tagged
  as unverified in the notes.

Related, separate projects: [orderflow-lab](https://github.com/swayam555/orderflow-lab) and [roughvol](https://github.com/swayam555/roughvol).
