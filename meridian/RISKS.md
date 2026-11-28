# MERIDIAN — Risks, mitigations and scope

Each risk has:
- likelihood (L) and impact (I) on a 1-3 scale;
- the **early signal** that shows it is happening;
- the **mitigation** built into the plan;
- the **fallback** if the mitigation is not enough;
- the WP that owns it.

The four risks the brief named come first: R1 to R4.

| ID | Risk | L | I | Owner |
|---|---|---|---|---|
| R1 | COS accuracy limits | 2 | 2 | WP-03, WP-15, WP-19 |
| R2 | The square-root impact law may not appear in the simulator | 3 | 2 | WP-11, WP-17 |
| R3 | Lock-free / SPSC / gateway concurrency bugs | 2 | 3 | WP-01, WP-10 |
| R4 | 7 GB RAM: build and test OOM | 3 | 2 | all, B-00 |
| R5 | Determinism breaks (FP, reductions, unordered containers) | 2 | 3 | all, WP-20 |
| R6 | Unverified research numbers leak into hard tests | 3 | 2 | all |
| R7 | ITCH / MoldUDP64 layout errors (spec recalled, no real file) | 2 | 2 | WP-08 |
| R8 | Parallel-agent coordination: interface drift and collisions | 2 | 3 | B-00, WP-05, leads |
| R9 | Simulator realism: experiment results are artefacts | 3 | 2 | WP-11, WP-13, WP-16-18 |
| R10 | Bench noise and false regressions | 2 | 1 | WP-01, WP-20 |
| R11 | Flaky network and timing tests | 2 | 2 | WP-10, WP-20 |
| R12 | Size and compile-time creep (TU and template bloat) | 2 | 2 | all |
| R13 | Legacy repos broken by the migration | 1 | 3 | B-00, the WPs that move code |

---

## R1 — COS accuracy limits

**What can go wrong.**
- COS accuracy depends on the truncation range [a, b], chosen from cumulants (L = 10 to 12 in the c1/c2/c4 rule),
  and on N.
- Problems appear in these regimes:
  - very short maturities, where the density is concentrated and needs a large N;
  - very long maturities;
  - deep OTM strikes, where a call price below 1e-8 drowns in the truncation error;
  - fat or heavy-tailed CFs, such as CGMY with Y close to 2 or VG with a small T;
  - Heston with Feller badly violated.
- The cumulant c2 for Heston has a well-known misprint in some sources. We use the corrected term θ(4e^{−κT} − 5),
  with c1 = −0.0142898930 and c2 = 0.0315711520 for the FO parameters, but a wrong c2 produces a range that is
  silently too narrow.
- Calls priced directly by COS lose accuracy for large S/K, because of the exponential growth of the payoff
  coefficients.
- Rough Heston feeds COS a CF computed by Adams. That CF has its own error, and COS cannot be more accurate than its
  input.

**Early signal.**
- The COS-vs-Lewis differential (D-6) drifts beyond rel 1e-7 on some strikes.
- Put-call parity (P-13) fails at rel 1e-9.
- The error table in H1 plateaus above 1e-10.

**Mitigation.**
- Price puts and get calls by parity (FO's recommendation). The truncation range comes from the cumulants, with a
  configurable L (`CosConfig::L`, default 12) and the optional c4 term (`use_c4`).
- The test grid covers short T (0.05), long T (5), and K/S in [0.6, 1.6].
- The hard 1e-8 check is only at the FO benchmark point. Elsewhere the oracle is the independent Lewis integral
  (D-6), not a published digit.
- The published 5.785155450 is not asserted: our converged value 5.785155434 is.
- The N = 64 and N = 160 convergence values are [S].
- LIMITS.md for pricing-I states the tested domain.

**Fallback.** Outside the tested domain, `mer_price` prints a warning when the truncation half-width L·√c2 is below
8 cumulant sd, or when the price is below 1e-6·K. The `cos_price` API is unchanged. Callers needing deep-OTM
accuracy use the Lewis integral, which is the D-6 oracle and is already in pricing-I.

## R2 — The square-root impact law may not appear

**What can go wrong.**
- orderflow-lab's simulator (A9) produced linear impact, with exponent 0.997.
- The latent-liquidity mechanism (Donier et al.) predicts concave √Q impact only in a specific regime:
  - latent liquidity is revealed near the price;
  - the memory time (1/refresh_rate) is long compared with the metaorder duration;
  - the order flow is diffusive.
- With badly chosen parameters, impact will be linear, or dominated by tick and spread effects at small Q.
- At large Q (8% of V), the book can be exhausted, giving a convex tail.
- 200 seeds per size may not be enough to separate δ = 0.5 from 0.7 when the noise is large at small Q/V.

**Early signal.** The WP-11 concavity smoke test (impact ratio at Q/V 0.04 vs 0.01 is < 2) fails as a soft check.

**Mitigation.**
- The experiment is **pre-registered** in WP-17: sizes, seeds, estimator, CI method and both outcome sentences are
  fixed before it is run. The demo ships whichever outcome happens (DEMO H6).
- WP-11 builds the crowd from the latent-liquidity model specifically, rather than a ZI crowd, and documents the
  regime the default parameters are meant to be in.
- The latent parameters are written into the CSV header.
- The test asserts only determinism, a positive mean impact at the largest size, and that the fit is finite.

**Fallback.** The default outcome is to report "linear (sqrt law not reproduced)". A parameter study across
memory time and reveal band is optional extra work after the demo, with every run labelled as exploratory. It never
replaces the pre-registered result. The claim never extends to real markets.

## R3 — Lock-free and concurrency correctness

**What can go wrong.**
- The SPSC ring relies on acquire/release ordering of head and tail, with cached indices. A wrong memory order
  passes on x86-64 (TSO) and fails only on weaker hardware, which we do not have.
- False sharing affects only performance.
- The gateway has 2 threads plus clients. Possible faults:
  - races on shutdown (stop while the epoll thread is mid-write);
  - an ack delivered after a session is closed;
  - a use-after-free of session buffers.
- tsan does not model all fence semantics, and it finds only races that actually occur in the executions run.
- There is no ASan preset in build.sh, so heap use-after-free and overflow are not caught directly.

**Early signal.**
- `test_spsc_stress` fails with a non-consecutive value.
- tsan reports in `test_server_*`.
- A lost ack in I-2 reconciliation.
- Intermittent hangs at stop.

**Mitigation.**
- One SPSC design with exactly two atomics. The ordering rules are written in the header, and the code follows the
  Rigtorp / folly ProducerConsumerQueue pattern. There is no MPMC anywhere.
- `static_assert(is_always_lock_free)`.
- A stress test with 5·10⁷ items and consecutive-value checks, at 3 capacities (2, 1024, 65536). Capacity 2
  maximises wrap contention.
- Every `parallel` test runs under tsan. No suppression file is allowed.
- The gateway threading is deliberately simple:
  - one epoll thread and one engine thread, connected only by two SPSC rings;
  - sessions are owned by the epoll thread only;
  - shutdown is a 3-phase drain: stop accepting, drain the inbound ring, join.
- `MERIDIAN_DCHECK` on every ring, pool and ladder index in ubsan and tsan builds.
- Fuzzing of the parser and session runs single-threaded, so these are tested without concurrency noise.

**Fallback.** If a race resists diagnosis, the gateway gets a `--single-thread` mode: epoll and the engine run in
one thread, with no rings. Tests and the demo use it, and LIMITS.md records the limitation. Determinism and the
journal story are unaffected. RTT is reported for whichever mode shipped. Formal verification (model checking the
ring) is out of scope.

## R4 — 7 GB RAM

**What can go wrong.**
- Each `zig c++` compile of a heavy TU (doctest plus templates) can use 0.5-1.5 GB. QC_JOBS=4 plus the linker plus
  the OS can exceed 7 GB, and the OOM killer then takes the build or the desktop.
- Tests run in parallel by ctest (`-j4`). Each slow test may use up to 1.5 GB, and four of them together cause
  swap.
- The demo's parallel acts (impact with 12 threads, LSM, GBT) could peak together.

**Early signal.** `dmesg` OOM messages, compile times climbing sharply (swap), `/usr/bin/time -v` max RSS rising
over 1 GB in tests.

**Mitigation.**
- TU limits: each .cpp ≤ 600 lines and each header ≤ 300. Templates are explicitly instantiated in one .cpp.
  There is no heavy template metaprogramming, no `<ranges>`-heavy code in headers, and no `<regex>`.
- The doctest main is compiled once per library (the qc pattern).
- Memory budgets are part of acceptance:
  - each test allocates ≤ 1 GB;
  - slow-test RSS ≤ 1.5 GB;
  - demo peak ≤ 3 GB, enforced by `/usr/bin/time -v` in `run_demo.sh`.
- Big data is streamed, not materialised. Experiments keep summary rows only. The journal, ITCH and recordings
  live on disk.
- `ml::Gbt` uses uint8 histogram bins, not double copies. LSM keeps only the current date's regression matrix, and
  paths are regenerated from Philox counters for the pricing pass instead of stored.
- `QC_JOBS=4` is fixed in every instruction. Agents must not raise it.

**Fallback.**
- If a WP's TU still OOMs, split it. The 600-line rule makes this easy.
- If ctest swaps, slow tests get the ctest property `RESOURCE_LOCK mer_bigmem`, which serialises them. B-00's
  helper sets this for every `slow` test from the start.
- `run_demo.sh --sizes reduced` is the documented reduced-size mode.

## R5 — Determinism breaks

**What can go wrong.**
- Parallel reductions that sum in completion order.
- `std::unordered_map` iteration order feeding outputs.
- `std::sort` on equal keys: it is unstable.
- Different FMA contraction between TUs.
- libm differences. Within one build they are the same, but they matter if someone compares across builds.
- Uninitialised struct padding hashed by mistake.
- Thread-count-dependent block sizes.

**Mitigation.**
- Every parallelism goes through `qc::parallel_blocks` with block → stream id and results by index, followed by a
  serial reduction in index order.
- StateHasher hashes fields, never struct bytes.
- `-ffp-contract=off -fno-fast-math` on all Meridian targets.
- Stable sorts, or total-order keys with tie-breakers, everywhere an order reaches an output.
- No unordered containers in any output path. This is a review rule, and WP-20's I-9 test is the backstop.
- The determinism matrix (TESTPLAN §5), with 1/4/16 threads and bitwise equality, runs for every threaded API.

**Scope of the claim.** The claim is the same binary on this machine. Cross-compiler or cross-libm bit-equality is
*not* claimed. ARCHITECTURE §7 and LIMITS.md say so.

## R6 — Unverified research numbers in hard tests

**What can go wrong.** Notes recalled from memory or low-confidence sources can be wrong in the 3rd to 8th digit.
Examples:
- the published Heston digits;
- CRC32C RFC vectors recalled rather than derived;
- the DSR table (0.766 / 0.957 / 0.473, MinTRL 684);
- Ledoit-Wolf vs sklearn literals not yet supplied;
- Adams convergence rates;
- the PBO band;
- POT and GARCH recovery within 3% / 5%.

A hard test built on a wrong number either fails forever, or gets "fixed" by bending the implementation to match a
wrong value.

**Mitigation.**
- The [H]/[S] tagging in WORKPLAN.
- `soft_*` helpers that cannot fail a test (TESTPLAN §2.2).
- Hard backstops ≥ 5× wider: POT 3% soft / 10% hard, GARCH 5% / 15%, PBO [.45, .55] / [.35, .65].
- A "reproduce first" rule for DSR: hard only if reproduced from the formula to 3 decimals.
- The CRC vectors are checked against an in-test bitwise reference, and the reference wins.
- LIMITS.md records every number that was demoted.
- Code review rejects any `CHECK` on an [S] number.

## R7 — ITCH and MoldUDP64 layout errors

**What can go wrong.** The ITCH 5.0 message lengths and field offsets are written from the public spec as recalled,
and there is no real NASDAQ sample file in the repo, because none may be redistributed. A wrong offset gives
self-consistent round trips but non-standard bytes.

**Mitigation.**
- A length table test: the sum of field sizes equals the message length for all 23 types.
- Golden bytes hand-assembled big-endian.
- LIMITS.md states "layout follows the ITCH 5.0 spec as transcribed; not validated against a NASDAQ sample file".
- `mer_itch_tool` gets a `validate <file>` subcommand (WP-08), which a user with a licensed sample can run
  locally. It prints counts per type and the first decode error. It never asserts.

**Fallback.** If a user's real file disagrees, it is a one-table fix in `itch_layout.cpp`, because the field layouts
live in `itch_types.hpp` and the codec files only.

## R8 — Parallel-agent coordination

**What can go wrong.**
- Three agents per wave edit overlapping files. The likeliest collisions are the shared CMake, the `pricing`
  library and `exchange/types.hpp`.
- WP-08 codes against types that WP-07 changes.
- A WP silently adds a forbidden dependency.

**Mitigation.**
- Path ownership (WORKPLAN rule 1).
- B-00 is the only edit to the root CMakeLists.
- Each library has its own CMakeLists, picked up by `if(EXISTS)`.
- WP-05 **freezes** `exchange/types.hpp` (all order types are declared, and the unimplemented ones return
  `Unsupported`), so WP-07 and WP-08 can work in parallel.
- The three pricing WPs are in three different waves.
- `meridian_check_deps` (Kahn plus the allowed table) and `mer.lint.includes` make an illegal edge a configure
  error.
- Missing helpers go into a local `detail::`, with a LIMITS entry, instead of editing another library.

**Fallback.** A lead resolves interface changes between waves only, by editing ARCHITECTURE.md first.

## R9 — Simulator realism

**Risk.** Every strategy result (MM PnL, impact exponent, alpha) is a property of Meridian's own simulator.
Results can be artefacts of the crowd design, the latency model or the queue model.

**Mitigation.**
- Every experiment has a control. Examples:
  - the noise control in H8;
  - SimVenue vs ReplayVenue in H7;
  - the A8/A9 precedents printed side by side.
- DSR and PBO accompany every strategy result.
- Claims are worded "in Meridian's simulator".
- No experiment parameter is tuned after seeing its headline result.

## R10 — Bench noise

**Mitigation.**
- Baselines come from an idle machine.
- The median of 3 runs.
- A 1.5× ratio, or 2.0× for rows marked `@noisy`.
- The absolute targets are [S] and never gate.

**Fallback.** Re-baseline with a note. A real 1.5× regression must be explained in the WP notes.

## R11 — Flaky network and timing tests

**Mitigation.**
- Port 0 (ephemeral) everywhere.
- All session logic is tested on a ManualClock. Wall-clock timeouts are used only in the loopback tests, and those
  are generous (≥ 10× expected).
- Tests assert counts and reconciliation, never latencies.
- I-2 under tsan is shrunk.

**Fallback.** A flaky test is a bug. It may not be retried in CI and may not be disabled without a LIMITS entry.

## R12 — Size creep

The plan is about 20 WPs × 2.5 k lines ≈ 55 k lines. The mitigations are the WP line estimates, the TU and header
limits, and LIMITS-driven scope cuts. A WP that would exceed 3500 lines splits its optional items into "deferred"
in LIMITS.md, instead of growing.

## R13 — Legacy breakage

Moved code is copied, not moved out. ofl, rv and common stay frozen and green. Every WP's done checklist includes
"all legacy tests green". B-00 makes the only shared-file edit.

---

## Out of scope (explicit)

- **Real exchange connectivity.** No FIX, no OUCH, no SBE/iLink, no real venue session logic, no market-data
  licences. The gateway protocol is Meridian's own.
- **Real market data.** None is shipped or downloaded. The ITCH reader can read a user-supplied file, unvalidated.
- **Live or paper trading**, broker APIs, or any claim of production readiness or certification.
- **Fully hidden (non-displayed) orders, minimum-quantity and odd-lot orders**; trade-reporting rules; Reg NMS
  order protection; multi-venue routing. (Auctions, IOC, FOK, post-only, modify, STP, stop/stop-limit, peg and
  iceberg *are* in scope, in WP-05 and WP-07.)
- **Durability against power loss or OS crash.** Crash recovery covers process kill and torn writes only. fsync
  ordering on real hardware is not verified.
- **Kernel-bypass networking**, NIC timestamping, CPU pinning, huge pages, SIMD intrinsics, GPU computation.
- **Distributed operation**: replication, failover, consensus, multi-host sequencing.
- **Cross-platform bit-identical determinism** (other compilers, libm or architectures). The claim is the same
  binary on this machine.
- **ASan / MSan / coverage-guided fuzzing (libFuzzer, AFL).** Only ubsan, tsan and the in-repo blind mutational
  fuzzer are used.
- **Formal verification** of the lock-free ring or the matching engine.
- **Sparse price ladders** (symbols spanning ≥ 2²⁰ ticks), multi-currency, corporate actions, calendars and day
  counts beyond ACT/365 year fractions.
- **Interest-rate, credit and FX derivatives**; exotic options beyond American, Bermudan max-call and European
  (for example no barriers or Asians); stochastic-local vol; jump calibration to market quotes.
- **Deep learning.** ml covers linear, logistic, ridge and GBT only, with no third-party ML library.
- **Any third-party dependency** beyond the vendored doctest. That excludes Eigen, Boost, OSQP and sklearn, apart
  from literal reference numbers.
- **GUIs and web dashboards.** Outputs are CLI tables and CSV.
