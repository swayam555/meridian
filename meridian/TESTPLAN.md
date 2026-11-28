# MERIDIAN — Test plan

This file is normative for every WP. ARCHITECTURE.md gives the interfaces and WORKPLAN.md gives the per-WP
acceptance tables. This file gives the test classes, the harness rules, the oracles policy, the determinism matrix
(§5), the fuzz targets (§6), the sanitizer matrix (§7), the integration scenarios (§8) and the bench rules (§9).
Where a WP table and this file disagree on a *tolerance*, the looser one wins and the coder records it in LIMITS.md.
Where they disagree on *process* (labels, seeds, budgets), this file wins.

---

## 0. Principles

1. **Every hard check has a provable oracle.** A hard tolerance (`CHECK`, `REQUIRE`) must be one of these:
   - a closed form;
   - an exact identity (put-call parity, Σ slices = X);
   - a second independent implementation (a differential test);
   - a textbook value converged to more digits than the tolerance;
   - a value this repo reproduces with two methods.
   Such oracles are tagged **[H]** in WORKPLAN.
2. **Soft numbers never become hard checks.** A number that comes from the research notes with a tag
   [UNVERIFIED]/[LOW]/[MED]/[?]/[K], or that is an implementation detail (iteration counts, convergence rates,
   timings), is tagged **[S]**. It may be:
   - printed;
   - written to a CSV;
   - checked with a `soft_*` helper (§2.2), which logs with `MESSAGE` and never fails;
   - checked against a hard *backstop band* at least 5× wider than the claim (3× where WORKPLAN says so).
   The backstop exists to catch a gross bug (a wrong sign, a factor of 2), not to validate the number.
3. **Seeded, not random.** Every test that draws random numbers uses `core::make_stream(seed, stream_id,
   RngPurpose::TestData)` with literal seeds. A test may never read the time or `std::random_device`. A stat test
   that fails is a bug or a mis-specified tolerance. It is never fixed by changing the seed. If a seed change is
   ever needed, the old and new seeds and the reason go in LIMITS.md.
4. **Outputs are reported, not tuned.** Experiments (WP-16 MM, WP-17 impact, WP-18 alpha) assert mechanisms and
   determinism only. Which model "wins" is never a pass/fail condition.
5. **Budgets are part of correctness.**
   - Non-slow tests total ≤ 60 s per library in release.
   - One slow test takes ≤ 120 s.
   - No test allocates more than 1 GB.
   - Slow-test peak RSS ≤ 1.5 GB.
   - The full ctest at `QC_JOBS=4` must fit in 7 GB (4 × 1.5 GB plus the OS).

---

## 1. Test classes and labels

Test names are `mer.<lib>.<file-stem>`, registered via `meridian_add_test(<lib> <stem> LABELS ...)`. Every test has
exactly one primary label from the first column, plus `parallel` if it exercises threads.

| Label | What it is | Typical size | Runs in |
|---|---|---|---|
| `unit` | Deterministic example and oracle tests. | ms | release, ubsan, (tsan if also `parallel`) |
| `stat` | Statistical tests with a fixed seed and a tolerance in standard errors (§2.3). | ≤ 5 s | release, ubsan |
| `diff` | Differential tests: two independent implementations on the same seeded inputs (§3). | ≤ 10 s | release, ubsan |
| `prop` | Seeded property-based tests: generated inputs plus an invariant (§4). | ≤ 10 s | release, ubsan |
| `fuzz` | In-repo mutational fuzz smoke at a fixed iteration count (§6). | ≤ 20 s | release, ubsan |
| `slow` | Any of the above at full size; file stem ends in `_slow`. | ≤ 120 s | release only |
| `parallel` | A secondary label: the test uses threads (SPSC, gateway, `parallel_blocks`). | — | adds tsan |
| `integration` | Cross-library scenarios I-1 … I-10 in `meridian/tests/integration` (§8). | ≤ 120 s | release, ubsan (non-slow ones) |
| `bench` | `mer_bench_<lib>` registered for `tools/bench_all.sh` (§9). | ≤ 60 s | bench_all only |

Build presets (from `./build.sh`, all with `QC_JOBS=4`):

| Preset | ctest selection | Purpose |
|---|---|---|
| `release --test` | everything except `bench` | full functional run including slow and integration |
| `ubsan --test` | everything except `slow` and `bench` | UB in parsers, shifts, signed overflow, misaligned loads |
| `tsan --test` | `-L parallel` only | data races in SPSC, gateway, parallel_blocks users |

`parallel` tests that are also `slow` must shrink themselves under tsan. They detect tsan through the
`MERIDIAN_TSAN` compile definition, which B-00 sets in the tsan preset, and use the reduced size given in the WP
(for example SPSC 2·10⁶ items, gateway 4 clients × 2000 orders).

---

## 2. Oracles, tolerances and the soft helpers

### 2.1 Oracle tags

| Tag | Meaning | Allowed checks |
|---|---|---|
| [H] | exact, closed form, independent second method, or a reference converged past the tolerance | `CHECK` at the stated tolerance |
| [S] | research-tagged, implementation-specific, or a design target | `soft_*` plus an optional hard backstop ≥ 5× wider |
| [H-stat] | correct in expectation; the test checks a seeded estimate within k standard errors | `CHECK` at k = 4 se (§2.3) |

When WORKPLAN writes "[S → hard X, soft Y]", the soft check is at Y and the hard backstop is at X.

### 2.2 Soft-check helpers (header added by B-00)

B-00 creates `meridian/testing/include/meridian/testing/soft.hpp`. It is header-only, about 80 lines, and is
linked into every `meridian_add_test` target. It is test-only code, not a library.

```cpp
namespace meridian::testing {
// Logs a MESSAGE "SOFT PASS/FAIL <name>: got=… want=… tol=…" and appends a row to $MERIDIAN_SOFT_CSV
// (default build/<preset>/soft_checks.csv). Never fails the test. Returns whether it passed.
bool soft_near(std::string_view name, double got, double want, double abs_tol, double rel_tol = 0);
bool soft_in(std::string_view name, double got, double lo, double hi);
bool soft_true(std::string_view name, bool cond, std::string_view detail = {});
}
```

- `tools/bench_all.sh` (WP-20) prints a summary of soft failures from `soft_checks.csv`.
- A soft failure is information. It goes in the WP hand-off notes and, if persistent, in LIMITS.md.
- Using `CHECK` on a value WORKPLAN tags [S] is a review-blocking defect.

### 2.3 Statistical tests

- The tolerance is `k · se`, where the standard error comes from the same run (sample sd / √n), or from theory
  when theory provides it.
  - Use k = 4 for hard stat checks, which is a false-fail rate of about 6e-5 per check.
  - Use k = 3 for soft checks.
- The seed is fixed, so the outcome is deterministic. k = 4 also gives margin for legitimate code changes that
  alter the random stream: refactors that reorder draws.
- MC price tests check `|price − ref| ≤ 4·se + ref_tol`, where ref_tol is the reference's own stated accuracy.
  - For interval references (Andersen-Broadie Bermudan bounds), the hard band is the one in WP-19,
    `[AB_lo − 3 se − 0.03, AB_hi + 3 se]`, and "inside the AB interval" is the soft check.
- Goodness-of-fit (Hawkes residuals ~ Exp(1), PIT uniformity) uses a KS statistic.
  - The hard check is `D·√n < 1.95`, the 0.1% critical value.
  - A soft check at 1.36 (5%) is optional.
- Never test a p-value against 0.05 as a hard check.

### 2.4 Floating-point rules for tests

- Compare doubles with `qc::test::close(got, want, abs, rel)`. Never use `==` on computed doubles, except in
  determinism tests (§5), where bitwise equality is the point.
- Tolerances are written as `abs X` or `rel X`, with a one-line reason in a comment, copied from WORKPLAN.
- Fast-math is forbidden in Meridian targets. B-00's helper adds `-fno-fast-math -ffp-contract=off`, so
  `zig c++` cannot fuse multiply-adds differently across call sites, and §5 bitwise equality is meaningful.

---

## 3. Differential tests

A differential test runs two implementations that share no code beyond the public types on the same seeded
inputs, and requires equal outputs: exact for integer and discrete state, toleranced for floats.

| ID | WP | Implementation A | Implementation B (oracle) | Inputs | Equality |
|---|---|---|---|---|---|
| D-1 | 05/07 | `exchange::Engine` (intrusive lists, dense ladders) | `exchange::ReferenceEngine` (vector of orders, O(n) scan) | 50 seeds × 2·10⁴ commands (slow: 20 × 2·10⁶), 3 symbols, 5 owners, 3 STP groups, all types, 10% invalid | event streams byte-equal; depth snapshot and `check_invariants()` after every command |
| D-2 | 07 | Engine auction uncross | brute-force uncross: try every price in the book's range, maximise volume, then the tie-break rules from ARCH §6.4 | 2000 random call books | equal price and volume, equal fills |
| D-3 | 08 | ItchPublisher → bytes → L3BookBuilder | Engine depth and `queue_ahead` | 30 seeds × 5·10⁴ commands | depth equal after every command |
| D-4 | 02 | ADMM + polish | Goldfarb-Idnani active set | 200 random strictly convex QPs | x abs 1e-6·(1+‖x‖), objective rel 1e-8 |
| D-5 | 02 | slicing-by-8 CRC32C | bitwise CRC32C written in the test | 10⁴ random buffers 0..4096 B | exact |
| D-6 | 03 | COS (N=512) | Lewis / Carr-Madan integral via adaptive Gauss-Legendre | Heston, VG, CGMY, BS, strikes 80..120 | rel 1e-7 where both converge (BS also vs closed form at abs 1e-10) |
| D-7 | 03 | BS closed form | COS with the BS characteristic function | 50 (S, K, T, σ, r) | abs 1e-9 |
| D-8 | 15 | Dupire local vol from an SSVI surface | re-pricing by local-vol MC | 5 strikes × 2 maturities | within 4 MC se + 2e-3 (WP-15); the research 1e-5 is soft |
| D-9 | 19 | PDE European (Crank-Nicolson with Rannacher start) | BS closed form | 20 cases | abs 1e-3 (the stated PDE accuracy); refinement ratio ∈ [3, 5] |
| D-10 | 19 | Rough Heston Adams with α = 1 | classic Heston COS (WP-03) | FO parameters | abs 1e-6 at 2000 Adams steps |
| D-11 | 19 | PDE American put (penalty) | LSM American put (MC) | the K = 40 LSM grid points | \|PDE − LSM\| ≤ 3 se + 0.02 (LSM low bias); the PDE vs the literal 6.090 is in WP-19 |
| D-12 | 17 | O(M) PropagatorState | direct O(n²) convolution | 100 random sum-exp kernels | rel 1e-12 |
| D-13 | 17 | propagator QP (exp kernel) | Obizhaeva-Wang closed form | N = 400 | 1% (O(1/N) discretisation) |
| D-14 | 16 | GLFT exact (expm) at large T − t | GLFT closed form | q ∈ {−1, 0, 1} | soft 2%; hard only monotonicity and stationarity |
| D-15 | 13 | `run_sim` with a do-nothing strategy | bare `flow::MarketSim` | 5 seeds | equal `state_hash`, so the venue adds nothing when idle |
| D-16 | 13 | `run_replay` with QueueModel L3Fifo | `run_sim` on the same market when the strategy is passive and small enough to never be filled | 3 seeds | equal (zero) fills and equal BookView sequences |
| D-17 | 06 | historical VaR on a sample | `numerics::quantile_type7` directly | 100 samples | exact |
| D-18 | 14 | GBT predict (flattened trees) | recursive tree walk written in the test | 10⁴ rows | bitwise |
| D-19 | 18 | Kalman β recursion with δ → 0 | full-sample OLS (`qc::ols`) | 3 long series | abs 1e-3 (WP-18) |
| D-20 | 04 | `journal::replay` on segments | in-memory command vector applied directly | 10⁵ commands | equal state_hash |
| D-21 | 01, ported | ofl / rv ported tests | the legacy assertions | unchanged | as in legacy |

Rules:
- The oracle implementation lives in `tests/` or as a `detail::reference_*` in `src/`. It is never "optimised".
- When a differential test fails, the harness prints the seed, the command index and both outputs for the
  first mismatching item, then stops. Do not print the whole stream.
- Differential counts, summed over all D-tests in the release run, are printed by WP-20 as DEMO headline H3.

---

## 4. Seeded property-based tests

No third-party property framework is used. The pattern below is a 60-line helper in `soft.hpp`'s sibling,
`meridian/testing/prop.hpp`, also created by B-00.

```cpp
namespace meridian::testing {
// Runs `cases` generated inputs. gen(rng, size) builds input i with size growing linearly from 1 to max_size.
// On the first failure it shrinks by retrying with sizes size/2, size/4, ... using the same case stream, keeping the
// smallest failing size, then reports "PROP FAIL <name> seed=S case=i size=n" and the printable input. Fails via CHECK.
template <class In> void for_all(std::string_view name, std::uint64_t seed, int cases, int max_size,
                                 const std::function<In(qc::RngStream&, int size)>& gen,
                                 const std::function<bool(const In&, std::string& why)>& prop,
                                 const std::function<std::string(const In&)>& show);
}
```

- Case i uses the stream `make_stream(seed, i, RngPurpose::TestData)`, so any single case can be re-run alone
  with `--prop-case=i`.
- Shrinking means only "same stream, smaller size". That is enough for command sequences and byte streams. It is
  not real minimisation.
- `prop.hpp` is a header with one template. Each test instantiates it for its own input type, so there is no
  template metaprogramming beyond that.

Property catalogue (minimum set; WPs may add more):

| ID | WP | Property |
|---|---|---|
| P-1 | 01 | SPSC FIFO: any interleaving of try_push/try_pop on one thread keeps order; size ≤ capacity |
| P-2 | 01 | DeterministicMerger output is independent of the push interleaving |
| P-3 | 01 | bytes: store_beN then load_beN is the identity at any offset |
| P-4 | 04 | journal: any prefix truncation of a segment file recovers exactly a prefix of the records written |
| P-5 | 04 | snapshot at any seq k, plus the tail, gives the same hash as a full replay |
| P-6 | 05 | engine invariants after any command sequence: no crossed book outside auctions, level qty = Σ leaves, every resting order indexable, FIFO by queue_seq |
| P-7 | 05 | conservation: Σ filled buy = Σ filled sell per symbol; leaves + filled + cancelled = original qty per order |
| P-8 | 05 | codec: decode(encode(x)) = x for any Command or Event; every strict prefix decodes to nullopt |
| P-9 | 08 | ITCH: every message type round trips; every strict prefix → Truncated |
| P-10 | 10 | gateway parser: any chunking of a byte stream yields the same frame sequence |
| P-11 | 10 | session: seq numbers out are strictly consecutive; resend returns exactly the requested range |
| P-12 | 02 | simplex projection: Σw = 1, w ≥ 0, and it is the nearest point |
| P-13 | 03 | put-call parity holds for every model through COS at rel 1e-9 |
| P-14 | 03 | call prices are decreasing and convex in strike, with slope in [−e^{−rT}, 0] |
| P-15 | 15 | a calibrated SVI slice has no butterfly arbitrage (g(k) ≥ 0 on a grid); SSVI passes the Gatheral-Jacquier calendar condition |
| P-16 | 06 | VaR is monotone in the confidence level; ES ≥ VaR |
| P-17 | 12 | optimiser outputs satisfy their constraints: Σw = 1, bounds within 1e-9; ERC risk contributions are equal to rel 1e-8 |
| P-18 | 13 | Ledger: cash + position·mark is conserved through any fill sequence at fixed mark, net of fees |
| P-19 | 09 | purged k-fold: no train index lies inside any test label's [start, end + embargo] |
| P-20 | 17 | VWAP largest remainder: Σ slices = X, each slice within 1 of ideal, for any profile |

---

## 5. Determinism matrix

Same seed ⇒ bit-identical results on any thread count. ARCHITECTURE §7 is the mechanism; this section is the test.

### 5.1 Pattern

```
for threads in {1, 4, 16}:
    out[threads] = run(seed = 12345, threads)
CHECK(out[1].digest == out[4].digest == out[16].digest)        // StateHasher FNV-1a 64
CHECK(memcmp(doubles[1], doubles[4]) == 0 && memcmp(doubles[1], doubles[16]) == 0)   // bitwise
```

- `digest` uses `StateHasher` over every output field. Doubles go in by bit pattern, so +0.0 and −0.0 differ
  (WP-01 hash test).
- Running 16 threads on 16 cores under `QC_JOBS=4` oversubscribes the machine. That is intended: it shakes out
  scheduling-dependent bugs. Keep these runs small (≤ 5 s each).
- The determinism test is labelled `parallel`, so tsan also runs it at the reduced size.

### 5.2 Matrix

| Component | WP | Test | What must be bit-identical |
|---|---|---|---|
| `qc::parallel_blocks` MC (risk) | 06 | `test_var_mc` determinism case | VaR/ES estimates, se |
| `backtest::sweep` | 13 | `test_sweep_determinism` | every BacktestResult.hash and equity vector |
| `ml::Gbt` fit | 14 | `test_gbt_determinism` | the serialised model bytes and predictions |
| `eval` bootstrap / PBO | 09 | `test_bootstrap_determinism` | CI endpoints, PBO logits |
| LSM / Bermudan | 19 | `test_lsm_determinism` | price, se, regression coefficients |
| Local-vol MC | 15 | `test_lv_mc_determinism` | prices |
| Impact experiment | 17 | `test_impact_experiment_slow` | per-seed impacts, δ, CI |
| MM experiment | 16 | `test_mm_experiment_slow` | per-seed PnL and sd(q) |
| Alpha grid | 18 | `test_alpha_grid_determinism` | the strategy-return matrix fed to PBO |
| End-to-end | 20 | `test_determinism_matrix` (I-9) | all of the above, plus the demo act digests in one run |

Items that are single-threaded by design (Engine, MarketSim, COS, PDE, journal replay) are covered by
"run twice, equal hash" tests in their own WPs.

### 5.3 What is excluded

The gateway live run is not deterministic: TCP arrival order varies. Its determinism claim is that replaying the
journal it wrote is deterministic (I-1, I-2, I-10). Timing outputs (bench numbers, `elapsed_ms` columns) are
excluded from digests and CSV hashes by name. Every column ending in `_ns` or `_ms` is skipped by the CSV digest
helper in I-9.

---

## 6. Fuzz harness

### 6.1 Harness (WP-01, `core/fuzz.hpp`)

The full spec is in WORKPLAN WP-01. In summary:
- Philox-driven mutations `(seed, i, RngPurpose::Fuzz)`: bit flip, interesting bytes, random byte, insert,
  delete, duplicate, splice, and 2/4/8-byte interesting integers.
- 1-8 mutations per iteration.
- The target sets `fuzz_accept()` feedback, and accepted inputs join an in-memory corpus capped at 4096 entries.
- `crash_dir/last_input.bin` is written every 1000 iterations, or on every input with `--trace`. `--replay FILE`
  reruns one input.
- `FuzzReport{iters, accepted, corpus_hash}` is deterministic for a given seed.

This is not libFuzzer and not coverage-guided. Its job is to find shallow bugs in parsing and bounds handling,
which is where the attack surface is. LIMITS.md says so.

### 6.2 Target contract

Each fuzz target is a function `void target(std::span<const std::byte>)` built as `mer_fuzz_<name>` via
`meridian_add_fuzz`. The ctest entry `mer.<lib>.fuzz_<name>` runs `--iters N --seed 1 --corpus fuzz/corpus/<name>`.
A target must:
1. Never read outside the span. Load fields only via `core::load_be*` after explicit length checks.
2. Check its invariants with `MERIDIAN_FUZZ_ASSERT(cond)`. On failure this prints and then calls `std::abort()`,
   so it is a crash for the harness, and under ubsan the abort is reported.
3. Terminate in bounded time per input: no unbounded loops on attacker-controlled lengths. Every loop is bounded
   by the input size or a hard cap.
4. Keep every allocation under 1 MB per input. Length fields are clamped before `reserve`.

### 6.3 Targets

| Target | WP | Input | Invariants checked | ctest iters | Seed corpus (checked in, small) |
|---|---|---|---|---|---|
| `fuzz_itch` | 08 | a byte stream of concatenated ITCH messages | `decode_one` never reads past the end; Truncated or Unknown are reported, not crashed; the L3 builder fed the decoded messages keeps: shares ≥ 0, no crossed book outside auctions, `order_count` = index size, unknown refs counted and not applied | 1·10⁵ | 1 message of each of the 23 types; a 200-message engine-generated stream |
| `fuzz_mold` | 08 | a MoldUDP64 packet | header length vs count consistency; message lengths summed ≤ packet; gap tracker never reports a negative gap | 5·10⁴ | 0, 1 and 50 messages; heartbeat; end of session |
| `fuzz_parser` | 10 | a gateway frame stream, fed in random chunk sizes drawn from the same Philox stream | no crash; `buffered() ≤ max_buffer`; every returned frame has a valid CRC32C and a length ≤ the max frame; after an error the parser is in the documented state | 2·10⁵ | one frame of each message type; a 50-frame logon → orders → logout session |
| `fuzz_session` | 10 | a valid session's frames with mutated seq, type and payload, run against Session + Sequencer on a ManualClock | no crash; out seqs strictly consecutive; no order is accepted before logon; duplicate cl_id rejected; the engine's `check_invariants().ok` after every delivered command | 5·10⁴ | 3 recorded sessions |
| `fuzz_codec` | 05 | random bytes → `decode_command` | if it decodes, `submit` keeps the engine invariants; re-encoding a decoded command gives the same bytes | 5·10⁴ | one encoded command of each type |
| `fuzz_segment` | 04 | a mutated 3-record journal segment file, written to a temp dir | recover + read never crashes; the recovered records are a prefix of the original records; CRC mismatches truncate, never yield garbage | 2·10⁴ | 1 valid segment |

### 6.4 Long runs and crash handling

- Long runs happen outside ctest, on demand: `build/release/meridian/libs/feed/mer_fuzz_itch --iters 10000000
  --seed 7 --corpus ... --crash-dir /tmp/fz`.
  - A long run takes about 1-5 min. Expect over 20 M exec/s for itch and much less for session.
  - Each WP that owns a target runs 10⁷ iterations once, with seeds 1-3, before hand-off, and records the
    accepted count in LIMITS.md.
- A crash found by any run is minimised by hand (`--replay`, then trim bytes). It is checked in as
  `fuzz/corpus/<name>/regress_<n>.bin`, and a `unit` test that replays it is added. The regression corpus only
  grows.
- Fuzz targets are also built and run under ubsan. That is where most findings appear: shifts, signed overflow,
  misaligned loads.

---

## 7. Sanitizer matrix

| Preset | Flags (B-00 / build.sh) | Runs | Must be clean | Known exclusions |
|---|---|---|---|---|
| release | `-O2 -DNDEBUG` | all except bench | all tests green | — |
| ubsan | `-fsanitize=undefined -fno-sanitize-recover=all`, `-O1 -g` | all except slow and bench | no UB report (any report aborts) | none. A UB report is always a bug. |
| tsan | `-fsanitize=thread`, `-O1 -g`, `MERIDIAN_TSAN` defined | `-L parallel` | no race report | the `qc::parallel_blocks` worker pool is assumed clean (tested in common/). No suppression file is allowed in Meridian. |

There is no ASan preset, because `build.sh` has none and adding one would edit a shared file. Bounds checks are
covered by three things instead:
- ubsan's `-fsanitize=bounds` (part of undefined) for arrays of known size;
- explicit length checks enforced by the fuzz targets;
- a debug assertion macro `MERIDIAN_DCHECK`, active in ubsan and tsan builds (`!NDEBUG`), used on every index
  into a dense ladder, ring or pool.

RISKS R3 records ASan's absence as a known gap.

Tests labelled `parallel` (each must be tsan-clean):
- core: `test_spsc_stress`.
- gateway: `test_server_loopback`, `test_server_stress`.
- Each determinism test in §5.2.
- `test_impact_experiment_slow` and `test_mm_experiment_slow`, at their tsan size.
- integration: I-2 and I-9, at reduced size.

---

## 8. Integration scenarios

These live in `meridian/tests/integration/`, are owned by WP-20 and are labelled `integration` (plus `slow` or
`parallel` where noted). Each scenario writes its digest(s) to `results/integration/<id>.csv`.

| ID | File | Scenario | Pass criteria |
|---|---|---|---|
| I-1 | `test_journal_replay` | 2·10⁵ seeded commands (2 symbols, every type incl. auctions) through `gateway::Sequencer` with a journal (segment roll forced at 1 MB). Then: (a) replay into a fresh Engine; (b) replay again; (c) snapshot at seq k ∈ {1, 10³, 5·10⁴, 1.5·10⁵, last} plus the tail; (d) replay [k1, k2] after loading snapshot k1. | (a) = (b) = live `state_hash`; every (c) = full; (d) equals the live hash recorded at k2 by the test. All exact. |
| I-2 | `test_gateway_mm_crowd` (parallel) | `gateway::Server` on port 0 with 1 symbol. Crowd: 8 `Client` threads, each running a `flow::ZiAgent` policy fed by its own Philox stream and by the market-data messages the server sends to every session. One MM client runs `mm::MmStrategy` (AS) through a test-local adapter (`tests/integration/gateway_sink.hpp`, owned by WP-20) that implements `backtest::OrderSink` over `gateway::Client`. Runs 20 s wall time (tsan: 4 crowd × 3 s). | every order gets exactly one Ack or Reject; no lost or duplicate acks or fills (client-side ledgers reconcile with the engine's fills per owner exactly); the MM's inventory stays within ±max_inv; after stop, replaying the journal equals `engine_state_hash()`; replaying twice gives the same hash; no tsan report. PnL is printed, never asserted. |
| I-3 | `test_itch_roundtrip_backtest` | MarketSim (latent crowd, seed 7, 30 simulated min) → ItchPublisher → `.itch` file → `run_replay` with a passive MM strategy using the L3Fifo queue model. | the L3 builder's depth equals the engine's depth at every publish point (as D-3); the replay backtest is deterministic (hash equal over 2 runs); every replay fill has a price on the book at that time. |
| I-4 | `test_sim_replay_consistency` | the same market and the same strategy, run (a) in SimVenue at small size (1 lot, far from touch) and (b) in ReplayVenue on the ITCH recording of the strategy-free market. | (a) and (b) agree on the timestamps of every fill whose queue position is unambiguous (L3Fifo). The PnL difference is printed as the "impact + queue model" gap [S]. The exact fill set is not asserted to be equal (it would be in only the zero-impact limit). |
| I-5 | `test_pricing_surface_pipeline` | Heston (FO parameters) → COS prices on 5 maturities × 15 strikes → implied vol → SSVI fit → arbitrage checks → Dupire LV → LV MC re-pricing (parallel, 4 threads). | IV inversion recovers COS prices to rel 1e-10; SSVI fit RMSE ≤ 1e-3 vol [S → hard 5e-3]; no butterfly or calendar arbitrage flags; LV MC re-prices the input within 4 MC se + 2e-3 (the WP-15 band). |
| I-6 | `test_risk_portfolio_pipeline` | seeded t4-GARCH returns for 20 assets × 3000 days → Ledoit-Wolf Σ → min-var, ERC, HRP, max-Sharpe → 1-day 99% VaR (hist, param, EVT) on a rolling 250-day window → Kupiec, Christoffersen and Basel zone. | constraints hold (P-17); the min-var portfolio has the lowest in-sample variance of the 4 portfolios (a hard property); the Kupiec LR is computed and the table values in WP-06 match the formula; zone = green for EVT on t4 data [S]; deterministic. |
| I-7 | `test_alpha_pipeline` | a simulated cointegrated pair plus 8 noise series → EG/Johansen screening → OU fit → Kalman β → pairs strategy over a 3×3×3 parameter grid via `backtest::sweep` → eval DSR and PBO. | the true pair is selected: the EG statistic is below the 5% critical value −3.34. This is a hard check because the design (spread half-life 5 days, n = 2000) puts the statistic far below it.; noise pairs are not reported as cointegrated beyond 2× the nominal rate [S]; PBO and DSR computed and finite; deterministic across threads. |
| I-8 | `test_exec_vs_mm_same_market` | one MarketSim seed. Run (a) MM alone, (b) a TWAP sell metaorder alone, (c) both together. | the event logs of (a) and (b) are reproducible; in (c) the MM's inventory moves against the metaorder side on average (sign check, t > 3 over 20 seeds) [H-stat]; the metaorder's IS in (c) is printed vs (b) [S]. |
| I-9 | `test_determinism_matrix` (parallel, slow) | every §5.2 component at small size, plus the demo acts 1, 4, 6 and 7 at mini size, with threads ∈ {1, 4, 16}. | all digests and doubles are bitwise-identical; CSVs are equal after skipping `_ns`/`_ms` columns. |
| I-10 | `test_crash_recovery` | a child process (`fork`) runs Sequencer + journal over 10⁵ commands and is killed with SIGKILL at 5 seeded points (also: torn-write simulation by truncating the last segment at 7 random byte offsets). | recovery yields a prefix of the commands; replaying the recovered prefix equals the hash the child recorded at that seq (the child writes seq → hash checkpoints every 1000 commands to a side file with fsync); no corrupt record is ever applied. Power loss is out of scope (RISKS). |

The integration tests run in the release preset. I-1, I-3, I-5, I-6, I-7 and I-10 are non-slow and also run
under ubsan. I-2 and I-9 run under tsan at reduced size. Total integration time in release must be ≤ 6 min.

---

## 9. Bench harness and regression thresholds

### 9.1 Harness

- `core::bench_batched` (WP-01): warmup batches, then timed batches of size B with one `qc::now_ns` pair per
  batch.
- CSV columns: `name,ns_p50,ns_p90,ns_p99,mops,batches,batch_size`.
- Batch size is chosen so each batch takes at least 100 µs, about 70× the 1.4 µs timer floor.
- Benches are single binaries per library, `mer_bench_<lib>`. They write `build/release/bench/<lib>.csv` and
  take `--quick`, which runs 1/10 of the batches.

### 9.2 Regression rule

- `mer_benchcmp baseline.csv current.csv` fails (exit 1) if any row has `ns_p50 > 1.5 × baseline ns_p50`.
- New rows are reported, not failed.
- Rows faster than 0.5× baseline are reported as "baseline stale" with exit 0.
- Each WP writes `libs/<lib>/bench/baseline.csv` from one release run on this machine. The machine should be
  idle, with no other builds running.
- `tools/bench_all.sh` runs every bench 3 times, takes the per-row median of p50, and compares. A single noisy
  run cannot fail it.
- Baselines are updated only intentionally. The WP notes say why (for example "engine: +12% from STP check").
- The 1.5× ratio is the only gate. The absolute targets in ARCHITECTURE §8 are [S]: printed and written to
  `results/bench_targets.csv` with a met/missed column, never failed.

### 9.3 Bench catalogue (rows that must exist)

| Lib | Rows | Target [S] (ARCH §8) |
|---|---|---|
| core | `spsc_hop_b64`, `crc32c_4k`, `pool_acq_rel`, `merge_pop`, `fnv_64b` | SPSC p50 ≤ 200 ns |
| numerics | `admm_n50_m60`, `active_set_n20`, `jacobi_50`, `chol_200` | — |
| pricing | `cos_heston_n256`, `cos_vg_n256`, `bs_iv`, `ssvi_fit`, `pde_cn_400x400`, `lsm_1e5` | COS Heston ≤ 50 µs |
| journal | `append_64b`, `append_fsync_batch`, `replay_1e6` | — |
| exchange | `engine_mix_1sym`, `engine_mix_8sym`, `engine_deep_1e6` | ≥ 4 Mops/s |
| risk | `garch_fit_2500`, `var_hist_250`, `evt_pot_fit` | — |
| feed | `itch_decode_mix`, `itch_encode_mix`, `l3_apply` | ≥ 50 M msg/s decode |
| gateway | `parser_frames`, `loopback_rtt` | RTT p50 ≤ 50 µs |
| flow | `sim_events`, `hawkes_sim_1e6` | — |
| backtest | `sim_venue_events`, `replay_venue_events`, `queue_model_apply` | — |
| eval | `dsr`, `pbo_cscv_16`, `purged_kfold` | — |
| ml | `gbt_hist_1e5x20`, `gbt_predict_200x4`, `logistic_fit` | ≤ 20 ms; ≤ 5 µs/row |
| alpha | `adf_1000`, `kalman_step`, `johansen_4` | ≤ 1 ms; ≤ 50 ns |
| mm, exec, portfolio | one row per closed-form or solver call | — |

Rows that are inherently multi-threaded (`spsc_hop`, `loopback_rtt`) get a looser rule. They are compared at 2.0×
instead of 1.5×, marked in the baseline CSV with a `name` suffix `@noisy`, which `mer_benchcmp` recognises.

---

## 10. Per-WP "done" checklist (copy into the hand-off)

1. `./build.sh release --test`, `./build.sh ubsan --test` and (if any `parallel` test exists)
   `./build.sh tsan --test` are green at `QC_JOBS=4`. All legacy ofl, rv and common tests are still green.
2. Every hard tolerance cites an [H] oracle in a comment. Every [S] number uses `soft_*` or a ≥ 5× backstop.
3. Seeds are literals. No test reads the wall clock for logic.
4. The library's non-slow test time is ≤ 60 s. Slow tests take ≤ 120 s and ≤ 1.5 GB RSS each, measured with
   `/usr/bin/time -v` once and noted.
5. The determinism test exists for every `threads` parameter (§5).
6. Fuzz targets: ctest smoke passes, a 10⁷-iteration run was done with the accepted count recorded, and
   regression inputs are checked in.
7. The bench exists, `baseline.csv` is written, and `mer_benchcmp` against itself exits 0.
8. The LIMITS.md section is appended verbatim from WORKPLAN, plus any discoveries.
9. `mer.lint.includes` and `meridian_check_deps` pass: no forbidden edges.
