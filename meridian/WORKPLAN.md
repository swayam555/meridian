# MERIDIAN — Work plan

There are 20 work packages (WPs) plus a tiny bootstrap (B-00), arranged in 7 waves of at most 3 parallel agents.
Each WP is 1500-3500 lines including tests. A coder implements one WP from this file plus ARCHITECTURE.md (the
interfaces) and TESTPLAN.md (the test classes and harness rules). Nothing else is needed.

## Rules for every WP (read first)

1. **Only touch your own paths**: `meridian/libs/<lib>/**` for the libraries the WP owns, plus the files it is
   explicitly given. Never edit another library, `common/`, `orderflow-lab/` or `roughvol/`. If you need something
   from another library that does not exist, write it locally in `src/` as `detail::`, and record that in LIMITS.md.
2. **Build**: run `./build.sh release --test`, then `./build.sh ubsan --test`. If the WP has `parallel`-labelled
   tests, also run `./build.sh tsan --test`. All three must be green with `QC_JOBS=4`. A WP is not done while any
   legacy test fails.
3. **Size and RAM**: each `.cpp` ≤ 600 lines, each header ≤ 300 lines. Templates are explicitly instantiated.
   No test allocates more than 1 GB. A slow test takes ≤ 120 s in release. Non-slow tests total ≤ 60 s per library
   in release.
4. **Tolerances**: every hard tolerance in a test must come from an oracle tagged **[H]** below: closed forms, exact
   identities, values reproduced independently, or textbook numbers converged to more digits than the tolerance.
   Numbers tagged **[S]** (soft: research-tagged [UNVERIFIED]/[LOW]/[MED]/[?]/[K], or implementation-specific) may
   only be **printed and written to CSV**, or checked against a band at least 5× wider than the claimed accuracy,
   with the check named `soft_*`. A failed soft check is logged with `MESSAGE`, never `CHECK`. **Never tighten a
   soft number into a hard check.**
5. **Determinism**: use `core::make_stream` / `qc::RngStream` only. Any API that takes `threads` gets a test proving
   that `threads ∈ {1, 4, 16}` gives bit-identical outputs (label `parallel`).
6. **LIMITS.md**: append a `## WP-xx` section to `libs/<lib>/LIMITS.md` with the exact text given for the WP, plus
   anything discovered while implementing.
7. **Bench**: if the WP lists a bench, also write `bench/baseline.csv` from one release run on this machine.
8. **No git**: the user commits. Do not run git.

Tolerance notation: `abs 1e-9` means `|got − want| ≤ 1e-9`. `rel 1e-6` means `|got − want| ≤ 1e-6·|want|`. Each
tolerance is followed by the reason it is that tight and not tighter.

---

## B-00 Bootstrap (≈ 120 lines, done by the wave-1 lead before the 3 agents start)

Files:
- `meridian/CMakeLists.txt`: `include(cmake/meridian.cmake)`, then `foreach(lib core journal numerics exchange feed
  gateway flow backtest eval ml mm exec alpha pricing risk portfolio)` doing `if(EXISTS libs/${lib}/CMakeLists.txt)
  add_subdirectory`, then optional `apps/` and `tests/integration/`, and last `meridian_check_deps()`.
- `meridian/cmake/meridian.cmake`: the helpers in ARCHITECTURE §1.1.
- `meridian/cmake/allowed_deps.cmake`: one `set(MERIDIAN_ALLOWED_<lib> ...)` per library, exactly as in ARCHITECTURE §3.
- `meridian/cmake/lint_includes.cmake`: registered as ctest `mer.lint.includes` with label `unit`.
- `meridian/testing/include/meridian/testing/{soft.hpp,prop.hpp}`: header-only test helpers (TESTPLAN §2.2, §4),
  an INTERFACE target linked into every `meridian_add_test`. The helper also adds `-fno-fast-math
  -ffp-contract=off` to all Meridian targets and defines `MERIDIAN_TSAN` in the tsan preset (TESTPLAN §1, §2.4).
  Every `slow` test gets the ctest property `RESOURCE_LOCK mer_bigmem`, so two slow tests never run at once
  (RISKS R4).
- Root `CMakeLists.txt`: add `add_subdirectory(meridian)` after roughvol. This is the only edit to a shared file
  in the whole plan.

Acceptance: `./build.sh release --test` is still green (no libs yet). `meridian_deps.dot` is generated. A deliberate
bad edge (temporarily added locally, then removed) produces FATAL_ERROR.

---

## Wave 1: foundations (WP-01, WP-02, WP-03 in parallel)

Demo after wave 1:
- `mer_price --model heston --convergence` prints the COS convergence table for the Fang-Oosterlee Heston case and
  the error against the oracle 5.785155434.
- `mer_price --model vg|cgmy|bs` prices the standard cases.
- `mer_bench_core` prints the SPSC ring hop latency and throughput.
- `mer_numerics_demo qp` solves the quadprog example exactly.

### WP-01 core (≈ 2400 lines)

**Scope.** Everything in ARCHITECTURE §6.1: types, Arena, Pool, SpscRing, DeterministicMerger, crc32c
(slicing-by-8, tables generated at compile time with constexpr), StateHasher (FNV-1a 64: offset 0xcbf29ce484222325,
prime 0x100000001b3), Clock/ManualClock, RngPurpose + make_stream, byte loads/stores, Registry, Config, bench
harness, fuzz harness, the `mer_benchcmp` CLI.

**Files.**
```
libs/core/CMakeLists.txt
libs/core/include/meridian/core/{types,arena,pool,spsc_ring,merge,crc32c,hash,clock,rng_purpose,bytes,registry,config,bench,fuzz}.hpp
libs/core/src/{arena,crc32c,hash,config,bench,fuzz,rng_purpose}.cpp
libs/core/tests/{test_arena_pool,test_spsc,test_spsc_stress,test_merge,test_crc32c,test_hash,test_bytes,test_config_registry,test_fuzz_harness,test_bench_harness}.cpp
libs/core/bench/{bench_core.cpp,baseline.csv}
libs/core/apps/mer_benchcmp.cpp
libs/core/LIMITS.md
```
Deps: qc.

**Fuzz harness spec** (other WPs depend on it exactly).
- Inputs:
  - The corpus comes from `corpus_dir` (all files, sorted by name). If that is empty, the corpus is a single empty
    input.
  - Iteration i picks a corpus entry with `uniform_int`. It then applies 1-8 mutations from a Philox stream
    `(seed, i, RngPurpose::Fuzz)`.
- Mutations:
  - bit flip
  - byte set to one of {0x00, 0xFF, 0x7F, 0x80}
  - random byte
  - insert random bytes (1-16)
  - delete a range (1-16)
  - duplicate a range
  - splice with another corpus entry
  - overwrite a 2/4/8-byte field with an interesting integer: 0, 1, −1, INT_MAX, INT_MIN, a length ± 1
- Output and control:
  - Truncate to `max_len`.
  - The target must not crash, hit UB or loop. Under ubsan, UB aborts.
  - Before each exec, the harness writes the current input to `crash_dir/last_input.bin` once every 1000 iterations,
    and also for every input when `--trace` is given. After a crash, the user replays it with `--replay`.
  - Inputs the target accepts (via a `fuzz_accept()` thread-local flag the target sets) are added to an in-memory
    corpus, capped at 4096 entries.
  - `FuzzReport.corpus_hash` hashes the accepted inputs in order, so the same seed gives the same report (tested).

**Bench harness spec.**
- `bench_batched` runs `warmup_batches`, then `batches` timed calls of `run_batch(batch_size)`.
- Each batch is timed with one `qc::now_ns` pair. Per-op time is batch_ns/batch_size, and the percentiles are taken
  across batches.
- The CSV columns are `name,ns_p50,ns_p90,ns_p99,mops,batches,batch_size`.
- `bench_compare` exits 1 if any row in current has `ns_p50 > 1.5 × baseline.ns_p50`. Rows missing from the baseline
  are reported, not failed.

**Acceptance tests.**
| Test | Check | Tolerance / why |
|---|---|---|
| crc32c | `crc32c("123456789") == 0xE3069283` | exact [H]: the standard CRC-32C check value |
| crc32c RFC 3720 B.4 | 32×0x00 → 0x8A9136AA, 32×0xFF → 0x62A8AB43, bytes 0..31 → 0x46DD794E | exact. These values were recalled, not re-derived. First verify them with a bitwise reference implementation written inside the test (reflected poly 0x82F63B78, init/xorout 0xFFFFFFFF). The test then compares slicing-by-8 against the bitwise version for 10 000 random lengths 0-4096. If a recalled constant disagrees with the bitwise reference, the bitwise reference wins and the constant is recorded in LIMITS. |
| crc32c incremental | `crc32c(b, crc32c(a)) == crc32c(a‖b)` for random splits | exact [H] |
| hash | FNV-1a 64 of "" = 0xcbf29ce484222325, of "a" = 0xaf63dc4c8601ec8c | exact [H] (FNV reference vectors) |
| hash f64 | +0.0 and −0.0 give different digests; NaN payloads are hashed by bits | exact (documented choice) |
| spsc single-thread | push to capacity, try_push fails, pop gives FIFO order, wraps 10⁶ times | exact |
| spsc stress (label parallel, slow) | producer pushes 0..5·10⁷ while the consumer checks strictly consecutive values; sizes 2, 1024, 65536 | exact. Must pass tsan (the tsan preset runs `-L parallel`); under tsan use 2·10⁶ items. |
| merger | 3 sources with interleaved timestamps, including equal ts: output sorted by (ts, source_id, seq); identical for any push interleaving (100 random interleavings) | exact |
| pool | acquire to capacity then kNull; release/reacquire is LIFO; in_use counts | exact |
| arena | alignment honoured for 1, 8, 64; reset reuses blocks (bytes_reserved unchanged) | exact |
| bytes | be48 round trip of 0xFFFFFFFFFFFF; loads at misaligned offsets 1..7 (ubsan clean) | exact |
| config | parse `a=1\n# c\nb = x y\n`; dump sorted; missing key returns the default | exact |
| registry | duplicate name throws; names() sorted | exact |
| fuzz harness | a target that sets accept on inputs starting with 'M' and aborts on "MER!" is found within 2·10⁵ iters for seed 1. Two runs with the same seed give equal FuzzReport. | exact (seeded) |
| bench harness | `bench_compare` on fabricated CSVs: 1.49× passes, 1.51× fails | exact |

**Bench** (`mer_bench_core`): SPSC hop (2 threads, batch 64), crc32c GB/s on 4 KiB, Pool acquire/release, merger
pop, FNV per 64 bytes.

**LIMITS.md text.**
> core: SpscRing is single-producer/single-consumer only. It relies on acquire/release ordering and has been checked
> with tsan and a stress test, not formally verified. Using it from more than one producer is undefined. CRC32C is
> software slicing-by-8 (no SSE4.2 intrinsics, so the zig cross build stays portable), roughly 1-2 GB/s. FNV-1a is
> for state fingerprints, not security. The fuzz harness is a blind mutational fuzzer with an "accepted" feedback
> bit, not coverage guided. It finds shallow parser bugs, not deep ones. Bench numbers are batch-timed because the
> clock_gettime pair costs about 1.4 µs on this machine. Per-op latencies below about 20 ns are amortised averages,
> not true tail latency.

### WP-02 numerics (≈ 3000 lines)

**Scope.** ARCHITECTURE §6.3: dense linalg (matmul, Cholesky, LDLT, QR, lstsq, inverse_spd), Jacobi sym_eigen,
expm_sym, ADMM QP, Goldfarb-Idnani QP, simplex/box projection, LM moved from rv (only the namespace changes, plus
`ResidualFn` takes `Mat* J`, which is nullptr when finite differences are wanted), Brent root/min, Nelder-Mead,
Gauss-Legendre, adaptive Simpson/Gauss-Kronrod (G7K15), semi-infinite transform, special functions, quantile_type7,
and the `mer_numerics_demo` CLI (qp | eig | lm).

**Files.**
```
libs/numerics/include/meridian/numerics/{linalg,eigen,qp,optim,quadrature,special,quantile}.hpp
libs/numerics/src/{linalg,eigen,qp_admm,qp_active_set,optim,lm,quadrature,special,mittag_leffler,quantile}.cpp
libs/numerics/tests/{test_linalg,test_eigen,test_qp,test_qp_random,test_lm,test_roots,test_quadrature,test_special,test_quantile}.cpp
libs/numerics/apps/mer_numerics_demo.cpp
libs/numerics/bench/{bench_numerics.cpp,baseline.csv}
libs/numerics/LIMITS.md
```
Deps: qc only. Source to move: `roughvol/include/roughvol/lm.hpp`, `roughvol/src/lm.cpp`, `roughvol/tests/test_lm.cpp`.

**ADMM spec (OSQP algorithm, dense).**
- Setup:
  - Ruiz equilibration (`scaling_iters`), plus cost scaling.
  - The KKT matrix `[P+σI, A'; A, −diag(1/ρ_i)]` is factorised with LDLT. Use ρ_i = ρ·eq_rho_scale on rows where
    l_i == u_i.
- Iteration: the standard OSQP iteration with relaxation α. Termination uses OSQP's eps_abs/eps_rel residual tests.
- Adaptive ρ: every `adaptive_rho_interval` iterations, set ρ ← ρ·sqrt(‖r_prim‖/max(‖Ax‖,‖z‖) ÷
  ‖r_dual‖/max(‖Px‖,‖A'y‖,‖q‖)), clamped to [1e-6, 1e6], and refactor only when it changed by more than 5×.
- Infeasibility certificates as in OSQP.
- Polish: guess the active set from y, solve the reduced KKT system with LDLT plus 3 iterative refinement steps, and
  accept the result if it is feasible to 1e-9.
- If P is not PSD (smallest Jacobi eigenvalue < −1e-10·‖P‖), return NonConvex.

**Goldfarb-Idnani spec.**
- The dual active-set method from the 1983 paper, as in quadprog:
  - Start from the unconstrained minimiser.
  - Add the most violated constraint each step.
  - Drop constraints with a negative multiplier.
  - Equalities are added first and never dropped.
- G must be SPD (Cholesky); otherwise return BadInput.
- Return multipliers in the order `[CE rows, CI rows]`.

**Acceptance tests.**
| Test | Check | Tolerance / why |
|---|---|---|
| quadprog example [H] | min ½x'x − 5x₂ s.t. −4x₁−3x₂ ≥ −8, 2x₁+x₂ ≥ 2, −2x₂+x₃ ≥ 0 → x = (10/21, 22/21, 44/21), f = −50/21, CI multipliers (0, 5/21, 44/21) | active-set abs 1e-12: the exact rational solution of a 3×3 problem. ADMM+polish abs 1e-8: ADMM is only to eps 1e-9; polish makes it exact up to conditioning. ADMM without polish abs 1e-5 (first-order method). |
| random QP differential | 200 seeded problems, n ∈ [2, 30], m ∈ [1, 40], P = M'M + 0.1I, constraints from a known feasible point: ADMM+polish vs active set | x abs 1e-6 relative to (1+‖x‖); objective rel 1e-8; `kkt_residual < 1e-7`. Both are independent methods; the tolerance is set by the ADMM eps. |
| infeasible | x ≥ 1 and x ≤ 0 → PrimalInfeasible | exact status |
| unbounded | P = 0, q = (−1), x ≥ 0 → DualInfeasible | exact status |
| equality-only | min ½x'Gx s.t. 1'x = 1 equals the closed form G⁻¹1/1'G⁻¹1 | abs 1e-10 [H] |
| simplex projection [H] | v = (0.5, 1.2, −0.3) → w = (0.85, 0.15, 0), threshold 0.35 | abs 1e-15 (exact arithmetic in a few ops) |
| projection property | 1000 random v: Σw = 1 (abs 1e-12); w ≥ 0; it is the argmin (no random feasible point is closer) | [H] |
| Cholesky / LDLT / QR | random SPD 1..60: reconstruction ‖LL' − A‖∞ ≤ 1e-12·‖A‖∞; solve residual ≤ 1e-11·cond-scaled | [H] backward stable |
| sym_eigen | random symmetric 1..50: ‖AV − VΛ‖ ≤ 1e-11‖A‖; V'V = I to 1e-12; ascending order; sign convention; diag(3,1,2) → (1,2,3) exactly | [H] |
| Marchenko-Pastur helper is in risk, not here | — | — |
| LM Rosenbrock (ported) | converges from (−1.2, 1) to (1, 1) within 1e-8 | [H]. The iteration count 17/33 is rv-specific [S]: print it, do not check it. |
| LM ported tests | every assertion in `roughvol/tests/test_lm.cpp` passes unchanged except names | as in rv |
| brent_root | cos(x) − x on [0, 1] → 0.7390851332151607 | abs 1e-14 [H] (Dottie number) |
| brent_min | (x − 2)² + 1 on [0, 5] → 2 | abs 1e-8 (√eps limit of parabolic minimisation) |
| Nelder-Mead | Rosenbrock 2-D → (1, 1) | abs 1e-5 (derivative-free; tolerance set by ftol 1e-12 → x ~ 1e-6) |
| Gauss-Legendre | n-point rule integrates x^k for k ≤ 2n−1 exactly on [−1, 1], n = 1..64 | rel 1e-14 [H] |
| GL weights | Σw = 2, symmetric nodes | abs 1e-14 [H] |
| adaptive | ∫₀^π sin = 2; ∫₀¹ √x = 2/3 | abs 1e-12 [H] |
| semi-infinite | ∫₀^∞ e^{−x²} = √π/2 | abs 1e-11 [H] |
| norm_inv [H] | norm_inv(0.975) = 1.959963984540054; norm_inv(0.5) = 0; round trip with qc::norm_cdf on 10⁴ points in [1e-12, 1−1e-12] | abs 1e-15 at 0.975 (AS241 is accurate to about 1e-16); round trip rel 1e-13 |
| chi2_inv [H] | (0.95, 1) = 3.841458820694124; (0.95, 2) = 5.991464547107979; chi2_cdf(chi2_inv(p, k), k) = p for k ∈ {1, 2, 5, 10, 30} | abs 1e-11 (Newton on gamma_p, converged); round trip abs 1e-12 |
| erfi [H] | erfi(1) = 1.6504257588 (10 digits given); erfi(−x) = −erfi(x); series vs Dawson asymptotic agree at the switch point | abs 1e-9 (the reference has only 10 digits); switch continuity rel 1e-12 |
| gamma / beta | lgamma_(0.5) = ln√π; gamma_p(1, x) = 1 − e^{−x}; beta_inc(1, 1, x) = x; Student-t cdf(0) = 0.5; t_inv(0.975, 4) ≈ 2.7764451051977987 | abs 1e-13 for the identities; t_inv abs 1e-10 (converged Newton; value from the closed form for ν = 4) |
| Mittag-Leffler [H] | E_{1,1}(z) = e^z for z ∈ {−3, −1, 0.5, 2+i}; E_{2,1}(−x²) = cos x at x = 1, 2; E_{α,β}(0) = 1/Γ(β) | rel 1e-12 for \|z\| ≤ 5 (series). The asymptotic branch only needs rel 1e-8 against E_{1,1}(−20). |
| quantile_type7 | {1,2,3,4} at p = 0.5 → 2.5; p = 0 → min; p = 1 → max; matches NumPy's default "linear" definition | exact [H] |

**Bench**: ADMM n=50 m=60; active-set n=20; Jacobi 50×50; Cholesky 200×200.

**LIMITS.md text.**
> numerics: dense only. Matrices above about 500×500 are slow (Jacobi eigen is O(n³) per sweep) and memory is O(n²).
> The ADMM QP is a dense re-implementation of the OSQP algorithm, not OSQP itself. It is first order: without polish
> it is accurate only to about 1e-5, and polish can fail on degenerate active sets, in which case it reports
> polished = false and the unpolished x. Goldfarb-Idnani needs G strictly positive definite. The special functions
> are tested only over the ranges listed in TESTPLAN (Mittag-Leffler for |z| ≤ 5 plus a negative real asymptotic
> branch). Outside those ranges, accuracy is unverified. LM is the roughvol implementation, moved; its iteration
> counts are implementation details.

### WP-03 pricing-I (≈ 3200 lines)

**Scope.**
- Move from rv: dual, dual_math, black_scholes + IV + greeks, and rbergomi, pricer and skew into `pricing/rough/`.
  Only the namespace changes.
- Port the rv tests: dual, bs_iv, greeks, kernel, paths, pricer, skew (+ slow), determinism.
- New: LogCf for BS, Heston (little-trap form), VG, CGMY, Merton; cos_price and cos_strip; lewis_price (Lewis 2001
  formula with numerics semi-infinite quadrature); merton_series; crr_price (European and American).
- CLI `mer_price` with `--model bs|heston|vg|cgmy|merton --method cos|lewis|crr|closed --N --L --convergence`.

**Files.**
```
libs/pricing/include/meridian/pricing/{dual,dual_math,black_scholes,cf,cos,lewis,merton,tree}.hpp
libs/pricing/include/meridian/pricing/rough/{rbergomi,rbergomi_pricer,skew}.hpp
libs/pricing/src/{black_scholes,cf_bs_heston,cf_levy,cos,lewis,merton,tree}.cpp
libs/pricing/src/rough/{rbergomi,rbergomi_pricer,skew}.cpp
libs/pricing/tests/{test_dual,test_bs_iv,test_greeks,test_cf,test_cos,test_cos_heston,test_lewis,test_merton,test_tree,test_rbergomi_port,test_rbergomi_slow,test_determinism}.cpp
libs/pricing/apps/mer_price.cpp
libs/pricing/bench/{bench_pricing.cpp,baseline.csv}
libs/pricing/LIMITS.md
```
Deps: numerics. The pricing CMake file lists DEPS numerics. numerics is built in the same wave, so before it is
ready, develop against a local stub of `quadrature.hpp`. Integrate once WP-02 lands. The wave lead merges WP-02
first.

**COS spec (Fang-Oosterlee 2008).**
- Price a put:
  `v = K e^{−rT} Σ'_{k<N} Re[φ(kπ/(b−a)) e^{ikπ(x−a)/(b−a)}] U_k`, with `x = ln(S/K) + (r−q)T` handled consistently
  with the CF of ln(S_T/S_0).
  - Define the CF of the log-return including drift. Then use `x = ln(S/K)`, `U_k^put = 2/(b−a)(−χ_k(a,0) + ψ_k(a,0))`.
- Calls come from put-call parity: call = put + S e^{−qT} − K e^{−rT}. Parity is the documented choice because
  truncation hurts the call payoff.
- Cumulants:
  - BS: c1 = (r − q − σ²/2)T, c2 = σ²T.
  - Heston: c1 = (r−q)T + (1−e^{−κT})(θ−v0)/(2κ) − θT/2.
  - Heston c2: use the FO expression with the **corrected** term θ(4e^{−κT} − 5) in place of θ(6e^{−κT} − 7).
- Interval: [a, b] = c1 ± L√c2 (optionally + √c4).

**Acceptance tests.**
| Test | Check | Tolerance / why |
|---|---|---|
| rv ports | every assertion in the rv tests listed above passes, including rBergomi with η = 0 matching BS | as in rv (rBergomi η=0 vs BS abs 1e-12 is verified in rv's NOTES) |
| BS closed form [H] | S=K=100, T=1, r=0.05, q=0, σ=0.2: call 10.450584, put 5.573526, Δ 0.636831, Γ 0.018762, vega 37.52403 | abs 5e-7 (the reference values have 6 decimals; vega abs 5e-6) |
| AD greeks | Dual<4> greeks equal the closed-form greeks | abs 1e-12 (same arithmetic) |
| IV round trip | 2000 points, σ ∈ [0.01, 3], moneyness ∈ [0.5, 2], T ∈ [0.01, 5] where vega > 1e-8 | abs 1e-10 in σ |
| BS by COS [H] | N=128, L=12, same case | abs 1e-12 versus the closed form (BS CF is Gaussian, so COS converges exponentially; double rounding limits it to about 1e-13) |
| Heston martingale [H] | `\|φ(−i) − 1\| ≤ 1e-12` for the FO parameters and for 20 random admissible sets | abs 1e-12 (an exact identity of the CF of the log-return with zero drift; check the drift-adjusted φ(−i) = e^{(r−q)T}) |
| Heston cumulants [H] | FO parameters (κ=1.5768, θ=0.0398, σ=0.5751, ρ=−0.5711, v0=0.0175, r=q=0, T=1): c1 = −0.0142898930, c2 = 0.0315711520 | abs 1e-9. The values were re-derived from the corrected formula. Cross-check both by complex-step / central differences of ln φ at u=0 (5th-order stencil, h=1e-3) to abs 1e-7. If the cross-check fails, the analytic formula is wrong, not the test. |
| Heston COS oracle [H] | S=K=100, FO parameters: N=500 L=12 → 5.785155434 | abs 1e-8. The converged value was checked to 1e-9 by two methods. The often-quoted FO figure 5.785155450 is 1.6e-8 off, so never assert it. |
| Heston COS convergence [S] | N=64 → ≈5.77236; N=160 → ≈5.7851329 | soft: print the table, `soft_` check that error(N=160) < 1e-4 and the error is non-increasing for N ∈ {64, 96, 128, 160, 256, 500} |
| Lewis = COS [H] | Heston FO, 9 strikes 80..120: lewis_price vs cos_price(N=500) | abs 1e-9 (two independent methods, each converged) |
| VG [H] | S=100, K=90, r=0.1, q=0, T=0.1, σ=0.12, θ=−0.14, ν=0.2 → call 10.993703187 (COS, N=2048, L=10) | abs 1e-8. COS converges algebraically for VG at short T; N=2048 is enough. Do not use Lewis for VG: it is about 3e-7 off, which is in LIMITS. |
| CGMY [H] | S=K=100, r=0.1, q=0, T=1, C=1, G=M=5: Y=0.5 → 19.812948843; Y=1.5 → 49.790905469; Y=1.98 → 99.999905510 | abs 1e-8 (Y=0.5 at N=4096; Y=1.5 and 1.98 converge fast) |
| Merton | merton_cf by COS equals merton_series (200 terms) | abs 1e-10 [H] (two independent methods) |
| CRR [H] | BS case, 2000 steps → 10.4506 | abs 1e-3 (CRR error is O(1/n) with oscillation; 1/2000 × price scale) |
| American CRR [H] | put S=K=100, r=0.05, σ=0.2, T=1, n=8000 → 6.09028 | abs 1e-3 versus 6.090 (converged value 6.090 ± 0.001) |
| put-call parity | cos_price call − put = S e^{−qT} − K e^{−rT} | abs 1e-12 (calls are computed by parity) |
| determinism | cos_strip identical bitwise across 3 runs; the rv determinism test is ported | exact |

**Bench**: COS Heston N=256 for 1 and 64 strikes; Lewis Heston; BS price + IV; Dual<4> vs double ratio (print it;
rv measured 2.0× [S]).

**LIMITS.md text.**
> pricing-I: COS prices European payoffs only. Accuracy depends on N and on the truncation width L·√c2, and COS is
> poor for very short maturities with heavy tails (VG at T ≤ 0.1 needs N ≥ 2048). Calls are priced by put-call
> parity on purpose. The Heston c2 used for truncation is the corrected expression: the term printed in Fang-Oosterlee
> 2008 is inexact. That affects only the interval, not the price, once N is large. Lewis quadrature is unreliable for
> VG (about 3e-7 error observed), so VG oracles use COS only. CRR converges at O(1/n) with odd/even oscillation. The
> rBergomi code is moved unchanged from roughvol, including its known limits (hybrid scheme κ=1, MC error bars).

---

## Wave 2: persistence, matching v1, risk (WP-04, WP-05, WP-06)

Demo after wave 2:
- `mer_book` runs a random order stream into the engine and prints the book and trades, with the differential check
  against the reference engine.
- `mer_journal_tool write|replay|verify` writes a KV journal, truncates the tail, recovers and replays to the same hash.
- `mer_risk var` reports VaR/ES and Kupiec on simulated t4 returns.

### WP-04 journal (≈ 2200 lines)

**Scope.** ARCHITECTURE §6.2. Segmented mmap writer, reader, recovery (torn tail, CRC failure, missing index), sparse
index, roll to a new segment when the next record would not fit, flock single-writer, replay/snapshot protocol,
KvStateMachine, and the CLI `mer_journal_tool`.

**Files.**
```
libs/journal/include/meridian/journal/{format,writer,reader,recovery,replay}.hpp
libs/journal/src/{format,writer,reader,recovery,replay,kv_state_machine}.cpp
libs/journal/tests/{test_format,test_write_read,test_recovery,test_roll,test_index,test_replay,test_crash_sim,test_fuzz_segment}.cpp
libs/journal/fuzz/fuzz_segment.cpp
libs/journal/apps/mer_journal_tool.cpp
libs/journal/bench/{bench_journal.cpp,baseline.csv}
libs/journal/LIMITS.md
```
Deps: core.

**Write protocol** (tested for order). Reserve the space. Write the header fields except len, then the payload and
padding, then crc. Then `std::atomic_ref<uint32_t>(len).store(n, release)`. A record never straddles segments.

**Recovery rules.**
- Scan each segment from offset 64.
- Stop at the first record where any of these holds:
  - len == 0;
  - len > remaining bytes;
  - the CRC does not match;
  - seq ≠ previous + 1;
  - ver == 0.
- Zero the bytes from that point to the end of the segment and report `truncated_bytes`.
- Any later segments are invalid and are renamed `*.orphan`, never deleted.
- Rebuild the .idx if any of its entries points at a wrong seq.

**Acceptance tests.**
| Test | Check | Tolerance / why |
|---|---|---|
| round trip | 10⁵ records with payload sizes 0..4096 (seeded): read back byte-identical, with seq 1..n | exact |
| roll | segment_bytes = 64 KiB, 10⁴ records → several segments; reader crosses segments seamlessly | exact |
| torn tail | for 500 random cut points in the last record (simulate by zeroing len, or by corrupting payload bytes after len): recovery keeps exactly the records before it, and the next append gets seq = last+1 | exact |
| crc corruption | flip one bit in record k's payload → recovery truncates at k | exact |
| orphans | corrupt segment 2 of 4 → segments 3 and 4 renamed .orphan | exact |
| index | delete the .idx → recovered, `index_rebuilt = true`; seek(seq) for 1000 random seqs equals a linear scan | exact |
| single writer | a second Writer::open on the same directory returns nullopt | exact |
| replay twice | KV journal replayed twice into fresh state machines gives equal state_hash | exact (integration scenario I-1 at the unit level) |
| snapshot + tail | snapshot at seq s, then replay (s, end] gives the same hash as a full replay, for 20 values of s | exact |
| crash sim | a child process (fork) appends in a loop and the parent SIGKILLs it at a random time, 20 times; recover gives a gapless prefix, and every recovered record's CRC verifies | exact. This is not power-loss durability (LIMITS). |
| fuzz (label fuzz) | `fuzz_segment`: mutate a valid 3-record segment file and run recover + read; no crash and no UB; the invariant "recovered records ⊆ the original prefix" holds; 2·10⁴ iters in ctest | exact invariant |

**Bench**: append of 64 B / 256 B / 1 KiB records (ns/op, MB/s); replay throughput.

**LIMITS.md text.**
> journal: writes go to MAP_SHARED pages, and flush() is msync(MS_ASYNC). The process can be killed at any point
> without losing committed records (tested with SIGKILL), but there is **no power-loss durability claim**: no fsync
> per record and no O_DIRECT. One writer per directory (flock). Readers in other processes see records only after
> the release store of len. Recovery truncates at the first bad record and quarantines later segments as .orphan:
> it does not try to salvage past corruption. Segment size is fixed at open time. Records larger than a segment are
> rejected. Little-endian hosts only.

### WP-05 exchange-I (≈ 3300 lines)

**Scope.**
- Freeze **all** of `exchange/types.hpp` (every enum, struct and Event field in ARCHITECTURE §6.4), including the
  types implemented later. The Engine rejects Stop, StopLimit, Peg, iceberg (display_qty > 0), AtOpen/AtClose and any
  non-Continuous SetPhase with `Reject::Unsupported`.
- Implement: multi-symbol Engine with Limit / Market / IOC / FOK / post-only, cancel, modify (rules 5 and 1-4), STP
  all modes, save/load, state_hash, BookView including queue_ahead, check_invariants, command/event binary codec.
- ReferenceEngine for the same subset. Differential test harness. CLI `mer_book`.

**Data structures.**
- Per symbol, a dense price ladder (when max−min < 2²⁰) of `Level { head, tail (Pool indices), qty, count }`.
- A two-level u64 bitmap per side for best/next-best in O(1). This idea comes from ofl's order_book.
- Orders sit in `core::Pool<Order>` with intrusive prev/next links.
- OrderId → pool index via an open-addressing table (linear probing, power-of-two size, tombstones). The table is
  never iterated for output.
- state_hash walks the symbols ascending, then sides, then prices from best outward, then queue order, hashing
  (id, owner, px, leaves, display, queue_seq).

**Files.**
```
libs/exchange/include/meridian/exchange/{types,engine,book_view,reference_engine,invariants,codec}.hpp
libs/exchange/src/{engine,engine_match,engine_modify,price_ladder,order_map,reference_engine,invariants,codec,book_view}.cpp
libs/exchange/tests/{test_limit_basic,test_market_ioc_fok,test_post_only,test_modify,test_stp,test_multi_symbol,test_save_load,test_codec,test_diff_random,test_diff_random_slow,test_fuzz_codec}.cpp
libs/exchange/tests/scenario_util.hpp    (tiny DSL: "B 10@100 o1", expected-event strings)
libs/exchange/fuzz/fuzz_codec.cpp
libs/exchange/apps/mer_book.cpp
libs/exchange/bench/{bench_engine.cpp,baseline.csv}
libs/exchange/LIMITS.md
```
Deps: core.

**Acceptance tests.**
| Test | Check | Tolerance / why |
|---|---|---|
| hand scenarios | ≥ 40 scripted scenarios with full expected event lists, at least: rest, full fill, partial fill, sweep 3 levels, FIFO within a level, IOC remainder, FOK fill, FOK short, FOK with an STP conflict, market with an empty book, market sweep limit, post-only cross, modify down keeps priority, modify up loses priority, modify price, modify to 0, cancel unknown, cancel not owner, each STP mode, Decrement where both reach zero, bad qty/px/range | exact event equality |
| differential (unit) | 50 seeds × 20 000 random commands (3 symbols, 5 owners, 3 STP groups, all supported types, 10% invalid) on Engine vs ReferenceEngine: identical event streams, and after every command identical depth snapshots and `check_invariants().ok` | exact |
| differential (slow) | 20 seeds × 2·10⁶ commands | exact |
| unsupported | each not-yet-implemented type gets `Reject::Unsupported` and leaves the state unchanged (hash equal before and after) | exact |
| save/load | at random points: save → load into a new Engine → continue both with the same commands → identical events and hashes | exact |
| hash sensitivity | changing one order's qty changes state_hash; insertion history with an equal final book gives an equal hash when the queue_seqs are equal | exact |
| codec round trip | encode/decode of 10⁵ random Commands and Events is the identity; decode of truncated input returns nullopt | exact |
| fuzz codec (label fuzz) | random bytes → decode_command → if it decodes, feed it to the engine: no crash, invariants hold; 5·10⁴ iters | exact invariants |
| queue_ahead | equals the sum of earlier orders' leaves at the level, checked against the reference in the differential run | exact |

**Bench** (`mer_bench_engine`): 1 symbol mix of 60% add, 30% cancel, 10% marketable (ofl-like); 8 symbols; deep book
of 10⁶ resting orders. Report Mops/s.

**LIMITS.md text.**
> exchange-I: single-threaded engine, so callers serialise. Price ladders are dense, so symbols must have fewer than
> 2²⁰ ticks between min_px and max_px (sparse ladders are out of scope). No hidden orders, no minimum quantity, no
> odd lots, no self-match trade reporting. The order types in types.hpp marked as WP-07 are rejected with
> Unsupported in this version. The reference engine is O(n) per operation and is only for tests. The semantics are
> those written in ARCHITECTURE §6.4. They resemble common exchange rules but do not model any specific venue.

### WP-06 risk (≈ 2600 lines)

**Scope.** ARCHITECTURE §6.15: VaR/ES (historical, normal, Student-t, Cornish-Fisher, MC with parallel paths),
GARCH(1,1) QMLE + filter + simulate, EWMA, sample covariance, Ledoit-Wolf (sklearn convention), POT/GPD MLE + PWM
start, Hill, Kupiec, Christoffersen (independence + conditional coverage), Basel zones, Marchenko-Pastur bounds,
eigenvalue clipping, and the CLI `mer_risk` (var | garch | lw | backtest).

**Files.**
```
libs/risk/include/meridian/risk/{var,garch,shrinkage,evt,backtest,rmt}.hpp
libs/risk/src/{var_hist_param,var_mc,garch,ewma,shrinkage,evt,backtest_tests,rmt}.cpp
libs/risk/tests/{test_var,test_var_mc_parallel,test_garch,test_garch_slow,test_ewma,test_ledoit_wolf,test_evt,test_evt_slow,test_kupiec,test_christoffersen,test_rmt}.cpp
libs/risk/apps/mer_risk.cpp
libs/risk/LIMITS.md
```
Deps: numerics.

**Acceptance tests.**
| Test | Check | Tolerance / why |
|---|---|---|
| Kupiec table [H] | N=250, p=0.01: x = 0..7 → 5.025, 1.177, 0.108, 0.095, 0.769, 1.957, 3.555, 5.497; accept (LR < 3.841) exactly for x = 1..6 | abs 5e-4 (the table is printed to 3 decimals; the formula is exact) |
| Kupiec formula | equals the direct formula; the x = 0 limit uses 0·ln0 = 0 | abs 1e-12 |
| Christoffersen | hits all 0 → LR_ind = 0; alternating 0101… → large; cc = uc + ind exactly; critical value 5.991 from numerics chi2_inv(0.95, 2) | abs 1e-12 identity; crit abs 1e-3 |
| Basel zones [H] | 0-4 green, 5-9 yellow, ≥ 10 red | exact |
| normal VaR | μ=0, σ=1, c=0.99 → VaR = 2.326347874, ES = φ(2.326)/0.01 = 2.665214220 | abs 1e-8 [H] |
| t quantile [H] | Student-t ν=4: 0.99 quantile 3.746947, 0.999 quantile 7.173182 | abs 1e-6 (6 decimals given) |
| historical vs param (stat) | 10⁶ normal draws: hist VaR(0.99) within 0.01 of 2.3263 | abs 0.01: sampling sd of the 99% quantile is about 0.0037 at n = 10⁶, so this is about 2.7 sd; fixed seed |
| POT on t4 (slow, stat) | 10⁶ t4 draws, threshold quantile 0.95: POT VaR(0.999) within 3% of 7.173182 | rel 0.03 is the research figure [S]. Implement as `soft_` with a hard backstop at rel 0.10 (fixed seed; the 0.10 band is > 3× the soft claim). The fitted ξ is printed (theory 0.25). |
| Hill | Pareto α=3 samples: Hill(k=1000) within 0.05 of 1/3 | abs 0.05 (sd ≈ ξ/√k ≈ 0.0105, so 5 sd) |
| GARCH recovery (slow, stat) | simulate (ω, α, β) = (1e-6, 0.08, 0.90), n = 10⁵, seed 1 → each parameter within 5% relative | rel 0.05 is the research claim [MED → S]. Hard check at rel 0.15; the 5% band is `soft_`. Print the estimates. |
| GARCH unit | the filter with known params equals a hand-rolled recursion; loglik matches the direct formula | abs 1e-12 |
| EWMA [H] | λ = 1 → constant init var; with init = mean of squares and λ → 1 limit … use the exact identity: var_t = λ var_{t−1} + (1−λ) r²_{t−1}, checked against the closed-form sum for 100 points | abs 1e-14 |
| Ledoit-Wolf [H] | a fixed 20×5 matrix (generated by Philox in the test, values printed into the test as literals) → cov and shrinkage δ equal sklearn's `LedoitWolf().fit(X)` | abs 1e-10. The sklearn reference values must be pasted in as literals by whoever has sklearn. If they are not available, the test checks the published formula (δ = min(1, β̄²/δ̄²) form) implemented twice: vectorised and naive loops. The literal-vs-sklearn check is then marked `soft_` until the values are supplied. Never claim sklearn agreement without the literals. Not OAS. |
| LW properties | δ ∈ [0, 1]; result SPD; T ≫ p → δ → 0 (T = 10⁵, p = 5: δ < 0.01) | [H] property |
| Marchenko-Pastur [H] | q = 0.5, σ² = 1 → (1 − √0.5)² = 0.085786, (1 + √0.5)² = 2.914214 | abs 1e-6 |
| MP empirical (stat) | eigenvalues of white-noise correlation with T = 2000, p = 1000: 99% lie inside [0.08, 2.95] | band from finite-size Tracy-Widom fluctuations (about 0.01 at this size); fixed seed |
| MC VaR parallel (label parallel) | threads 1/4/16 → bitwise-identical VaR and ES; equals normal_param for w'Σw within 3 MC se | exact determinism; stat check at 3 se |

**LIMITS.md text.**
> risk: VaR and ES are reported as positive loss numbers. Historical VaR uses the Hyndman-Fan type 7 quantile, and
> other conventions shift results by up to one order statistic. GARCH is Gaussian QMLE for (1,1) only, with no
> leverage or Student-t innovations, and parameter recovery is about ±5-15% at 10⁵ observations. POT/GPD accuracy
> depends on the threshold choice (fixed quantile, no automatic selection). Ledoit-Wolf follows sklearn's
> LedoitWolf convention (shrink toward μI), not OAS or the nonlinear variant. sklearn equality is claimed only once
> the reference literals are in the test. Christoffersen tests are asymptotic χ². Small samples (under 250) have
> poor size.

---

## Wave 3: matching v2, market data, evaluation (WP-07, WP-08, WP-09)

Demo after wave 3:
- `mer_book --scenario auction` shows an opening auction with an imbalance feed and the uncross.
- `mer_itch_tool gen|decode|book` generates an ITCH file from a random engine session, decodes it, rebuilds the L3
  book and prints `hash(engine) == hash(rebuilt)`.
- `mer_eval dsr` prints the DSR/PBO table.

### WP-07 exchange-II (≈ 3000 lines)

**Scope.** Implement ARCHITECTURE §6.4 semantics rules 7-11 in Engine **and** ReferenceEngine: Stop/StopLimit with
cascades, iceberg refill, peg (Primary/Market/Mid), phases, auctions (indicative price + Imbalance events, uncross
algorithm), AtOpen/AtClose. **Do not change any struct or enum in types.hpp.** WP-08 is coding against them in
parallel. Extend the differential harness to all types. Extend `mer_book` with `--scenario auction|stops|iceberg`.

**Files (in WP-05's library; new files plus edits to the engine sources WP-05 created).**
```
libs/exchange/src/{engine_stops,engine_iceberg,engine_peg,engine_auction,reference_engine_ext}.cpp
libs/exchange/include/meridian/exchange/auction.hpp   (uncross_price() as a free function on aggregated curves, for unit tests)
libs/exchange/tests/{test_stops,test_iceberg,test_peg,test_phases,test_auction,test_uncross_price,test_diff_full,test_diff_full_slow}.cpp
```
Deps: core. WP-05 must be merged. In wave 3, WP-07 is the only WP editing exchange.

**Acceptance tests.**
| Test | Check | Tolerance / why |
|---|---|---|
| stops | buy stop at 105, trade at 105 triggers, trade at 104 does not; sell symmetric; a stop never triggers on its own submission; StopLimit rests after triggering; tie order by OrderId | exact |
| cascade | 20 sell stops at descending prices, each fill triggers the next; cap = 5 → 5 triggered in this command and the rest carried to the next submit, processed before the new command | exact event sequence |
| iceberg | qty 100, display 10: depth shows 10; a 25-lot taker fills 10 (refill to back), then the order behind, then the refill; IcebergRefill events; hidden remainder counted in OrderInfo only | exact |
| peg | Primary + 0 follows best bid; Mid on spread 2 → mid; a Market peg never crosses (clamped); reprice goes to the back; empty reference parks it; pegs excluded from the reference computation | exact |
| phases | orders accepted / rejected per rule 10 for every (phase, type, tif) combination: table-driven, 7 × 5 × 6 | exact |
| uncross price [H] | ≥ 15 hand-computed curves covering each tie-break step: max volume, min imbalance, market pressure up/down, closest to ref, lower price | exact price |
| auction execution | single price; market orders first; AtOpen remainders cancelled; residual Day orders rest into Continuous | exact events |
| differential full | 50 seeds × 20 000 commands including every type and random phase schedules: Engine ≡ ReferenceEngine | exact |
| differential slow | 10 seeds × 10⁶ | exact |
| regression | all WP-05 tests still pass unchanged, except the Unsupported tests, which are updated to the new behaviour (list each change in LIMITS) | exact |

**LIMITS.md text.**
> exchange-II: stops trigger on the last trade price only (not on the bid/ask), and cascades are capped per command
> (max_stop_cascade) with deterministic carry-over. Iceberg refills always lose priority, and refill size is fixed
> (no random refill). Pegs reprice after each command, not continuously, and lose priority on every reprice. Uncross
> follows the rule in ARCHITECTURE §6.4 rule 11: a plausible composite of common auction rules, not a replica of any
> exchange. No volatility interruptions, no price collars, no auction extensions.

### WP-08 feed (≈ 3000 lines)

**Scope.** ARCHITECTURE §6.5: all 23 ITCH message structs with encode/decode (big-endian, exact lengths), Handler,
decode_one, MoldUDP64 encode/decode + gap tracker, file framing, ItchPublisher (engine Events → ITCH), L3BookBuilder,
CLI `mer_itch_tool` (including a `validate <file>` subcommand that prints per-type counts and the first decode
error for a user-supplied file, never asserting: RISKS R7), fuzz harness.

**ITCH field layouts.** For every message type, the coder takes field order and sizes from the published NASDAQ
TotalView-ITCH 5.0 spec. The lengths in ARCHITECTURE §6.5 are the oracle, and a static table test asserts that the
sum of field sizes equals the length for each type. A shared header (type 1, locate 2, tracking 2, timestamp 6) sits
at offsets 0-10. AddOrder 'A': ref 8 @11, side 1 @19, shares 4 @20, stock 8 @24, price 4 @32 → 36. OrderExecuted 'E':
ref 8, shares 4, match 8 → 31. OrderCancel 'X': ref 8, shares 4 → 23. Delete 'D': ref 8 → 19. Replace 'U': old ref 8,
new ref 8, shares 4, price 4 → 35. 'C' adds printable 1 and price 4 to E → 36. 'P' trade (non-cross): ref 8, side 1,
shares 4, stock 8, price 4, match 8 → 44. 'Q' cross: shares 8, stock 8, price 4, match 8, cross type 1 → 40. 'I' NOII:
paired 8, imbalance 8, direction 1, stock 8, far 4, near 4, current ref 4, cross type 1, variation 1 → 50.

**Publisher mapping (engine → ITCH).**
- Locate = SymbolId + 1. Price is `px4 = px × tick_px4` (u32; reject at configuration time if it overflows).
- A new displayed resting order → 'A' with a fresh ref. Accepted-but-not-resting (IOC/market) → no message.
- A Trade where the maker rests → 'E' on the maker's ref. An auction trade → a single 'Q' per uncross plus 'E' for
  each maker. The taker side is not published, because it never rested.
- Partial user cancel → 'X'. Full cancel or fill done → 'D' (after the 'E' for a fill, 'D' is not sent: a fill to
  zero implicitly removes the order).
- Modify, whether keeping priority (qty down → 'X' with the difference) or losing it (→ 'U' with a new ref).
- Iceberg refill → 'D'-less new 'A' with a new ref (the old slice was executed to zero).
- Peg reprice → 'U'. Imbalance → 'I'. Phase → 'H' plus 'S' at day start/end.

**L3BookBuilder.** Keeps ref → {locate, side, px4, shares}, with levels in std::map (fine for tests and replay). The
key invariant: **after replaying the publisher's output, the builder's depth equals the engine's visible depth at
every level, and queue_ahead(ref) equals the engine's queue_ahead for the order's current slice.**

**Files.**
```
libs/feed/include/meridian/feed/{itch_types,itch_codec,mold,itch_file,publisher,l3_book}.hpp
libs/feed/src/{itch_codec_system,itch_codec_orders,itch_decode,mold,itch_file,publisher,l3_book}.cpp
libs/feed/tests/{test_itch_lengths,test_itch_roundtrip,test_itch_golden,test_mold,test_gap_tracker,test_publisher,test_l3_consistency,test_l3_consistency_slow,test_fuzz_itch_smoke}.cpp
libs/feed/fuzz/{fuzz_itch.cpp,fuzz_mold.cpp}
libs/feed/apps/mer_itch_tool.cpp
libs/feed/bench/{bench_feed.cpp,baseline.csv}
libs/feed/LIMITS.md
```
Deps: core, exchange (only the WP-05 frozen types and the Engine API).

**Acceptance tests.**
| Test | Check | Tolerance / why |
|---|---|---|
| lengths [H] | `message_length` table equals the 23 spec lengths; the per-type field-size sum equals the length; unknown → 0 | exact |
| golden bytes | AddOrder{locate=1, tracking=0, ts=0x0000_0102_0304, ref=0x1122334455667788, side 'B', shares 100, stock "AAPL    ", price 1234500} encodes to a hand-written 36-byte hex literal in the test | exact (big-endian layout, hand-assembled) |
| round trip | 10⁵ random messages of every type: encode → decode → equal | exact |
| truncation | every prefix of every valid message → Truncated, never reads out of bounds (ubsan + an explicit guard) | exact |
| mold | encode 0, 1 and 50 messages; heartbeat count 0; end of session 0xFFFF; decode yields the same messages; gap tracker: seq 1(3 msgs), 4, 9 → gap 7..8 | exact |
| L3 consistency | 30 seeds × 50 000 engine commands (all types, using the WP-05 subset until WP-07 lands, then all): publisher → bytes → file → reader → builder; after each command, builder depth equals engine depth and queue_ahead matches | exact |
| unknown refs | E/X/D for unseen refs is counted, the book is unchanged | exact |
| fuzz smoke (label fuzz) | `fuzz_itch` for 10⁵ iters (decode_one plus the L3 builder over a mutated stream); `fuzz_mold` for 5·10⁴ | no crash/UB; builder invariants (no negative shares, no crossed book outside auctions) |

**Bench**: decode throughput over 10⁷ mixed messages (msgs/s), encode, builder apply.

**LIMITS.md text.**
> feed: "ITCH 5.0-style". Message layouts follow the public TotalView-ITCH 5.0 lengths and field order, but the
> encoder has not been validated against real NASDAQ sample files, so that is [UNVERIFIED]. The length-prefixed file
> framing is our own. Prices are u32 px4, as in ITCH, so instruments whose px × tick_px4 exceeds 2³²−1 are rejected
> at configuration. MoldUDP64 is framing only (no UDP sockets, no retransmission server). The engine has no hidden
> orders, so non-cross 'P' messages are never produced, though they are decoded. L3BookBuilder uses std::map and is
> not tuned for production feed rates.

### WP-09 eval (≈ 2200 lines)

**Scope.** ARCHITECTURE §6.9: Sharpe stats (non-excess kurtosis), PSR, expected max SR, DSR, MinTRL, PBO by CSCV,
purged k-fold with embargo, CPCV with path assembly, max drawdown, annualisation, stationary bootstrap (parallel,
deterministic), CLI `mer_eval` (dsr | pbo | cv).

**Files.**
```
libs/eval/include/meridian/eval/{sharpe,pbo,cv,metrics,bootstrap}.hpp
libs/eval/src/{sharpe,pbo,cv,metrics,bootstrap}.cpp
libs/eval/tests/{test_sharpe,test_dsr,test_pbo,test_pbo_slow,test_purged_cv,test_cpcv,test_metrics,test_bootstrap_parallel}.cpp
libs/eval/apps/mer_eval.cpp
libs/eval/LIMITS.md
```
Deps: numerics (norm_inv, binomial).

**Acceptance tests.**
| Test | Check | Tolerance / why |
|---|---|---|
| E[max] [H] | N = 1000 trials, unit variance → 3.2551 | abs 5e-4 (closed form with γ = 0.5772156649; 4 decimals given) |
| PSR formula | PSR = Φ((SR−SR0)√(n−1)/√(1 − skew·SR + (kurt−1)/4·SR²)); normal returns (skew 0, kurt 3) at SR = SR0 → 0.5 exactly | abs 1e-15 |
| DSR table [S → H after re-derivation] | research values DSR(2.0) = 0.766, DSR(2.5) = 0.957, DSR(1.6) = 0.473 and SR0 = 1.634 annualised, MinTRL 684 days. **Before coding the test, the coder reproduces these from the formula with the research note's inputs.** If they reproduce to 3 decimals, it is a hard check at abs 1e-3. If not, it becomes a `soft_` print plus a LIMITS entry. | abs 1e-3 if reproduced |
| PBO on noise (slow, stat) | T = 1000, N = 50 iid N(0,1) strategy series, S = 16, 20 seeds → mean PBO ∈ [0.45, 0.55] | band from the research [MED → S]; hard backstop [0.35, 0.65], soft [0.45, 0.55] |
| PBO with a real edge | one of the N strategies has +0.2 sd/period drift → PBO < 0.1 | hard (signal is about 6 sd over T/2) |
| CSCV mechanics | S = 4 gives C(4,2) = 6 combinations; logit count equals combinations; S odd throws | exact |
| purged k-fold | no train label interval overlaps any test interval; embargo removes the ceil(embargo·T) samples after each test block; with non-overlapping labels and embargo 0 it equals plain k-fold | exact set properties |
| purged CV AUC on noise (stat) | logistic on pure-noise features with overlapping labels (horizon 20): purged CV AUC = 0.50 ± 0.01 (mean over 20 seeds) | ± 0.01 is research [S]. Hard backstop ± 0.03 and soft ± 0.01. This needs ml, so the **test lives in WP-14** (eval must not depend on ml). Here we only check the split properties. |
| CPCV | N = 6 groups, k = 2 → 15 splits and φ = 5 paths; every sample appears in exactly φ test sets; each path covers all groups once | exact combinatorics [H] |
| max drawdown | [1, 2, 1, 3, 0.5] → 2.5 | exact |
| bootstrap parallel | threads 1/4/16 bitwise equal; mean of the bootstrap means ≈ sample mean within 3 se | exact; stat |

**LIMITS.md text.**
> eval: PSR, DSR and MinTRL assume iid returns with the given skew and kurtosis (kurtosis is non-excess: normal = 3).
> Serial correlation is not corrected. DSR needs an honest count of trials and their SR variance, and the library
> cannot know how many trials you really ran. PBO (CSCV) needs an even S and equal-length strategy series, and it
> estimates the probability of overfitting for the *selection procedure*, not for one strategy. Purged CV assumes
> label intervals are known exactly.

---

## Wave 4: gateway, flow, portfolio (WP-10, WP-11, WP-12)

Demo after wave 4:
- `mer_gateway_server` plus `mer_gateway_crowd --clients 8` drive orders over TCP. The run prints throughput and
  RTT percentiles. `mer_replay` then rebuilds the identical engine hash from the journal.
- `mer_flow_sim` runs the latent crowd and prints OFI regression, spread and depth stats.
- `mer_portfolio` runs min-var, ERC, HRP and BL on a sample covariance.

### WP-10 gateway (≈ 3300 lines)

**Scope.** ARCHITECTURE §6.6: frame codec and incremental FrameParser, message payload codecs, Session state machine
(Hello/Logon/heartbeat/timeout/resend/dedupe), Sequencer (journal WAL → engine → publisher), epoll Server with an I/O
thread plus an engine thread over two SpscRings, blocking Client, and CLIs `mer_gateway_server`,
`mer_gateway_crowd` and `mer_replay`.

**Files.**
```
libs/gateway/include/meridian/gateway/{frame,messages,session,sequencer,server,client}.hpp
libs/gateway/src/{frame,messages,session,sequencer,server_io,server_engine,client}.cpp
libs/gateway/tests/{test_frame,test_parser_chunking,test_messages,test_session,test_sequencer_replay,test_server_loopback,test_server_stress,test_fuzz_parser_smoke}.cpp
libs/gateway/fuzz/{fuzz_parser.cpp,fuzz_session.cpp}
libs/gateway/apps/{mer_gateway_server,mer_gateway_crowd,mer_replay}.cpp
libs/gateway/bench/{bench_gateway.cpp,baseline.csv}
libs/gateway/LIMITS.md
```
Deps: core, journal, exchange, feed.

**Parser rules.**
- length < 20 → TooShort, then resync is impossible, so the session is disconnected.
- length > kMaxFrame → TooLong (disconnect).
- CRC mismatch → BadCrc (disconnect).
- Unknown type with a valid CRC → UnknownType (SessionReject is sent and the session survives).
- The parser never allocates more than kMaxFrame + 64 KiB per connection.

**Session rules.**
- Inbound seq must equal expected. Less than expected → Duplicate (ignored). Greater → GapDetected, ResendRequest
  sent, frames buffered up to 1024, otherwise disconnect.
- Heartbeat is sent if nothing went out for heartbeat_ns. No inbound for timeout_ns → Disconnect.
- A duplicate cl_id gets a Reject.
- Logon must precede any order (otherwise SessionReject plus Disconnect).

**Acceptance tests.**
| Test | Check | Tolerance / why |
|---|---|---|
| frame round trip | all message types encode/decode | exact |
| chunking property | 500 seeded streams of 1-200 frames, fed in random chunk sizes 1..4096 (including 1-byte): the parser yields an identical frame sequence | exact (seeded property test) |
| parser errors | each error class from hand-made bytes; state after an error as specified | exact |
| session | table-driven ManualClock scenarios: heartbeat at exactly heartbeat_ns, timeout, gap → resend request, duplicate ignored, order before logon | exact |
| sequencer replay (I-1) | 10⁵ commands through Sequencer with a journal → replay into a fresh Engine via `journal::replay` → equal state_hash; replay twice equal; snapshot at 5 points + tail equal | exact |
| loopback | Server on port 0, 4 clients × 5000 orders: every order gets exactly one Ack or Reject; fills are consistent (Σ fill qty per side equal); after stop, replaying the journal equals `engine_state_hash()` | exact |
| stress (label parallel, slow) | 16 clients × 50 000 orders; also under tsan with 4 × 2000 | no lost or duplicated acks, tsan clean |
| fuzz smoke (label fuzz) | `fuzz_parser` 2·10⁵ iters: random chunking of mutated frame streams; invariants: no crash, buffered() ≤ limit, and any frame returned has a valid CRC. `fuzz_session` 5·10⁴ iters of mutated valid sessions. | exact invariants |

**Bench**: parser frames/s; loopback RTT p50/p99 (batched pings: 1000 pings, record each RTT, which is well above
the 1.4 µs floor); orders/s with 8 clients.

**LIMITS.md text.**
> gateway: a Meridian-specific binary protocol (not FIX, not OUCH). It is loopback/LAN oriented: no TLS, no
> authentication beyond a username, no throttling. The I/O thread uses epoll (Linux only). The engine thread is
> single-threaded, and arrival order across clients is decided by the network and the epoll loop, so a live run is
> **not** deterministic, but its journal replay is. The resend buffer is bounded, so a client that falls more than
> resend_buffer messages behind is disconnected. Latency numbers are loopback on a shared desktop machine, not
> co-location numbers.

### WP-11 flow (≈ 3200 lines)

**Scope.** ARCHITECTURE §6.7. Move ofl Hawkes (sim, EM, residuals) and port its tests. Agent interface, ZiAgent,
NoiseTaker, FundamentalTrader, LatentCrowd (latent liquidity: latent orders at distance x from the fundamental with
density ∝ |x|, revealed when within reveal_ticks of the best, refreshed at refresh_rate), MarketSim (event heap,
per-agent streams, `inject` for strategy orders), OFI accumulator + regression, Stoikov microprice fit, queue
imbalance, CLI `mer_flow_sim`.

**Files.**
```
libs/flow/include/meridian/flow/{hawkes,agent,agents,latent,market_sim,ofi,microprice}.hpp
libs/flow/src/{hawkes_sim,hawkes_em,agents_zi,agents_takers,latent,market_sim,ofi,microprice}.cpp
libs/flow/tests/{test_hawkes_sim,test_hawkes_em,test_hawkes_em_slow,test_agents,test_latent,test_market_sim,test_market_sim_determinism,test_ofi,test_microprice}.cpp
libs/flow/apps/mer_flow_sim.cpp
libs/flow/bench/{bench_flow.cpp,baseline.csv}
libs/flow/LIMITS.md
```
Deps: core, numerics, exchange. Uses only WP-05 order types (Limit/Market/Cancel), so WP-07 is not required.

**Acceptance tests.**
| Test | Check | Tolerance / why |
|---|---|---|
| Hawkes ports | every assertion in ofl test_hawkes_sim and test_hawkes_em(_slow) | as in ofl |
| Hawkes stationary mean [H] | 1-D μ=1, α=0.5, β=1 → λ̄ = μ/(1−α/β) = 2; empirical count rate over T = 10⁵ within 3 sd | formula exact; stat 3 sd (variance of counts from the Hawkes Bartlett spectrum, or use 50 independent seeds' rates: sd/√50) |
| residuals KS | compensator residuals for the true params pass KS at 1% (qc::ks_critical_001) | [H] time-change theorem; fixed seed |
| MarketSim determinism | same seed → equal state_hash and event count; different agent insertion order with the same ids → equal (heap keyed by id) | exact |
| sim sanity | ZI crowd 1 hour simulated: book never crossed (check_invariants), spread ≥ 1 tick, no Unsupported rejects | exact |
| OFI linearity (stat) | on a ZI sim, regress Δmid on OFI over 1 s buckets: β > 0 with t-stat > 10, R² > 0.3 | soft thresholds [S] (Cont-Kukanov-Stoikov report R² ≈ 0.65 on real data, and our sim differs): hard only β > 0 with t > 5 |
| microprice | the fit converges in iters; on a symmetric sim, g(imbalance = 0) ≈ 0 within 0.05 ticks; antisymmetric in imbalance within 0.05 | symmetry property [H in expectation]; tolerance from MC noise at the test sample size |
| latent crowd concavity smoke | small run of the WP-17 experiment shape: metaorder impact at Q/V ∈ {0.01, 0.04} gives ratio < 2 (a linear law would give 4) | `soft_` only: this is RISKS R2, and the real experiment and claim live in WP-17 |

**LIMITS.md text.**
> flow: simulated order flow is a model, not data. The latent liquidity crowd follows the Donier et al. (2015)
> mechanism qualitatively. Its parameters are not calibrated to any market. ZI agents produce unrealistic queue
> dynamics (Smith-Farmer). OFI regression results on simulated data are not evidence about real markets. Hawkes code
> is moved from orderflow-lab (exponential kernels only). MarketSim is single-threaded per run, and parallelism
> comes from running independent seeds.

### WP-12 portfolio (≈ 2400 lines)

**Scope.** ARCHITECTURE §6.16: constraint builder → numerics QpProblem, min-variance (QP and closed form),
mean-variance, max Sharpe (homogenised), efficient frontier, Black-Litterman (He-Litterman), ERC (cyclic coordinate
Newton), HRP (single linkage, quasi-diagonal, bisection), Kelly binary/Gaussian/multi, CLI `mer_portfolio`.

**Files.**
```
libs/portfolio/include/meridian/portfolio/{constraints,markowitz,black_litterman,risk_parity,hrp,kelly}.hpp
libs/portfolio/src/{constraints,markowitz,max_sharpe,black_litterman,erc,hrp,kelly}.cpp
libs/portfolio/tests/{test_min_var,test_mean_var,test_max_sharpe,test_bl,test_erc,test_hrp,test_kelly,test_turnover}.cpp
libs/portfolio/apps/mer_portfolio.cpp
libs/portfolio/LIMITS.md
```
Deps: numerics, risk (ledoit_wolf, sample_cov for the CLI and tests).

**Acceptance tests.**
| Test | Check | Tolerance / why |
|---|---|---|
| min-var closed form [H] | unconstrained-but-budget QP equals Σ⁻¹1/1'Σ⁻¹1 for 50 random SPD Σ (n ≤ 30) | abs 1e-8 (ADMM+polish) |
| KKT | every QP-based solution: kkt < 1e-8 when status is Solved | [H] |
| long-only | weights ≥ −1e-10, Σw = 1 ± 1e-10; equals the active-set reference to 1e-7 | [H] |
| max Sharpe | equals the closed form Σ⁻¹(μ−rf)/1'Σ⁻¹(μ−rf) when unconstrained and the result is positive | abs 1e-8 [H] |
| frontier | vol non-decreasing in target return; min-var point first | exact ordering |
| BL [H] | no views (P empty) → μ_post = π = δΣw_mkt; Ω → 0 (1e-12·I) → Pμ_post = Q within 1e-6; w equals w_mkt when there are no views | abs 1e-10 / 1e-6 (the Ω→0 limit is conditioned by the 1e-12 ridge) |
| ERC [H] | risk contributions equal (max relative deviation < 1e-10); 2 assets → w1/w2 = σ2/σ1 regardless of ρ; diagonal Σ → w ∝ 1/σ | abs 1e-10 |
| HRP [H] | diagonal Σ → inverse-variance weights exactly; Σw = 1; w > 0; permutation of the inputs permutes the outputs | abs 1e-12 |
| Kelly binary [H] | p = 0.6, b = 1 → f* = 0.2, g = 0.6 ln 1.2 + 0.4 ln 0.8 = 0.0201355 | abs 1e-7 (7 decimals) |
| Kelly Gaussian [H] | μ = 0.06, σ = 0.2 → f* = 1.5, g = 0.045; half-Kelly g = 0.03375 | abs 1e-12 |
| turnover | the max_turnover constraint (L1 via auxiliary variables) is respected to 1e-8 | [H] |

**LIMITS.md text.**
> portfolio: single-period mean-variance. Optimal weights are very sensitive to μ (no claim of out-of-sample
> optimality). Max Sharpe needs a positive excess return for at least one asset. Black-Litterman uses the
> He-Litterman parameterisation, and τ and Ω are the caller's choices. HRP uses single linkage only. Kelly results
> assume the stated distribution is known exactly. Estimation error makes full Kelly too aggressive in practice.

---

## Wave 5: backtest, ML, pricing-II (WP-13, WP-14, WP-15)

Demo after wave 5:
- `mer_backtest --strategy demo_mm_naive --venue sim` produces an equity curve CSV and a determinism hash.
- The same strategy runs on the ITCH file with `--venue replay --queue riskaverse|prob2|l3`.
- `mer_ml` trains GBT on OFI features with purged CV.
- `mer_surface` fits SVI/SSVI, reports the arbitrage check and Dupire local vol, and calibrates Heston.

### WP-13 backtest (≈ 3200 lines)

**Scope.** ARCHITECTURE §6.8: Strategy and OrderSink interfaces, latency models, queue models (RiskAverse,
ProbPower, ProbLog, L3Fifo), integer fees, Ledger, `run_sim` (SimVenue: a strategy order is injected into
flow::MarketSim at now + order_entry latency; market data reaches the strategy at event ts + md latency, through
a delayed BookView snapshot copy), `run_replay` (ReplayVenue over ITCH), `sweep`, a two-symbol variant `run_sim_multi`
(needed by alpha; signature `run_sim_multi(const RunConfig&, std::vector<flow::MarketSim*>, exchange::Engine&,
std::vector<SymbolId>, Strategy&, LatencyModel&)`, with all sims sharing one engine and one clock merged by the core
DeterministicMerger), built-in `demo_mm_naive` and `demo_twap` strategies for tests, and CLI `mer_backtest`.

**Files.**
```
libs/backtest/include/meridian/backtest/{strategy,latency,queue_model,fees,ledger,sim_venue,replay_venue,sweep}.hpp
libs/backtest/src/{latency,queue_model,fees,ledger,sim_venue,sim_venue_multi,replay_venue,sweep,demo_strategies}.cpp
libs/backtest/tests/{test_fees,test_ledger,test_latency,test_queue_models,test_sim_venue,test_replay_venue,test_sim_vs_replay,test_determinism_parallel,test_no_lookahead}.cpp
libs/backtest/apps/mer_backtest.cpp
libs/backtest/bench/{bench_backtest.cpp,baseline.csv}
libs/backtest/LIMITS.md
```
Deps: core, journal (strategy event log), numerics, exchange, feed, flow.

**Acceptance tests.**
| Test | Check | Tolerance / why |
|---|---|---|
| fees [H] | maker −2 micro/lot rebate, taker 30 micro/lot, mbps on notional: hand-computed cases, including rounding toward zero for negative fees | exact integers |
| ledger [H] | buy 10@100, sell 4@103, sell 6@99 → position 0, cash = −1000 + 412 + 594 = 6 tick-lots minus fees; equity = cash with any mark | exact |
| no lookahead | a strategy that records `now()` and the BookView ts on each callback: md ts + md latency ≤ now always; orders reach the engine at ≥ send time + entry latency | exact property over 10⁴ events |
| queue models [H] | scripted level: our order joins behind 100. RiskAverse: a cancel of 50 does not move front, a trade of 30 moves it to 70. Prob (power 2, back = 0) is equivalent to the front-of-queue cancel: front decreases by dec·f(0)/(f(0)+f(front)) = 0. L3Fifo equals the builder's exact queue_ahead. | exact numbers per script |
| sim venue | demo_mm_naive on ZI sim: fills only occur at prices the engine traded; Σ ledger cash/position equals the replayed engine fills for the strategy owner | exact |
| sim vs replay (L3Fifo) | record the sim's ITCH; run the replay venue with a passive strategy that **never trades** (orders size 1 at levels never reached): equal fill counts (0); with tiny orders far behind the queue, L3Fifo replay fills ⊆ sim fills | property |
| determinism (label parallel) | sweep of 16 configs at threads 1/4/16 → identical BacktestResult hashes in index order | exact |
| replay twice | run_replay on the same file twice → equal result hash | exact |

**LIMITS.md text.**
> backtest: ReplayVenue assumes the strategy does not affect the market (no impact, no queue displacement beyond
> the queue model). Probabilistic queue models follow the hftbacktest conventions, and their accuracy versus real
> queues is unknown. L3Fifo is exact only for the replayed feed's own orders. SimVenue is exact relative to the
> simulated market, which is itself a model (flow LIMITS). Latency is a random model, not measured. Fees are a flat
> schedule (no tiers). Equity marks to mid.

### WP-14 ml (≈ 3000 lines)

**Scope.** ARCHITECTURE §6.10: Standardizer, ridge (normal equations by Cholesky, intercept unpenalised), elastic net
(cyclic coordinate descent, fixed order, KKT check), RLS with forgetting, logistic IRLS, histogram GBT (quantile
bins, squared and logistic loss, parallel per-feature-block histograms, deterministic tie-breaks), tiny MLP (tanh /
ReLU, Adam with a fixed seed, mini-batches in a seeded permutation), FFD weights and apply, triple barrier, metrics,
the purged-CV-on-noise test that belongs here (see WP-09), and CLI `mer_ml`.

**Files.**
```
libs/ml/include/meridian/ml/{linear,logistic,gbt,mlp,features,labels,metrics}.hpp
libs/ml/src/{standardize,ridge,elastic_net,rls,logistic,gbt_bins,gbt_tree,gbt_fit,mlp,features,labels,metrics}.cpp
libs/ml/tests/{test_ridge,test_elastic_net,test_rls,test_logistic,test_gbt,test_gbt_parallel,test_mlp_gradcheck,test_mlp_fit,test_ffd,test_labels,test_metrics,test_purged_cv_noise_slow}.cpp
libs/ml/apps/mer_ml.cpp
libs/ml/bench/{bench_ml.cpp,baseline.csv}
libs/ml/LIMITS.md
```
Deps: numerics, eval.

**Acceptance tests.**
| Test | Check | Tolerance / why |
|---|---|---|
| ridge [H] | λ = 0 equals the OLS solution from qc::ols/QR; the closed-form (X'X + λI)⁻¹X'y on centred data | abs 1e-10 |
| elastic net | l1_ratio = 0 equals ridge (with the scaling convention documented: ½n·RSS + λ(α‖w‖₁ + (1−α)/2‖w‖²)); KKT violation < 1e-8; the λ ≥ λ_max = max\|X'y\|/n solution is all zero | abs 1e-8; exact zeros |
| RLS | forgetting 1, large δ → converges to OLS on 10⁴ rows | abs 1e-6 (δ = 1e6 prior bias ~ 1e-6) |
| logistic [H] | separable-free synthetic data: IRLS converges in < 25 iters; gradient at the solution < 1e-10; matches Newton on the loglik written independently | abs 1e-8 |
| GBT squared | y = x0² + noise: train MSE decreases monotonically per tree; test R² > 0.9 | stat property; R² threshold has wide margin (expected about 0.97) |
| GBT logistic | XOR-like data: AUC > 0.95 | wide margin |
| GBT determinism (label parallel) | threads 1/4/16 → identical model_hash and bitwise-identical predictions | exact |
| MLP gradient check [H] | analytic gradient vs central difference (h = 1e-6) on 3 random nets | rel 1e-6 |
| MLP fit | learns sin(x) on [−π, π] with MSE < 0.01 in 200 epochs, fixed seed | property with margin |
| FFD [H] | weights w0 = 1, w_k = −w_{k−1}(d−k+1)/k; d = 1 → (1, −1) then exact zeros; d = 0.5 → (1, −0.5, −0.125, −0.0625, …) | abs 1e-15 |
| triple barrier | hand-written price path → expected labels and spans | exact |
| metrics [H] | AUC of a perfect ranking = 1, reversed = 0, ties = 0.5 (Mann-Whitney with midranks) | exact |
| purged CV on noise (slow, stat) | see WP-09 row: overlapping horizon-20 labels on noise features → purged CV AUC 0.50: hard ± 0.03, soft ± 0.01; and *unpurged* CV of the same AUC is reported (expected to be inflated, printed only) | as stated |

**LIMITS.md text.**
> ml: small dense models only (data must fit in RAM as double matrices). GBT uses quantile bins (≤ 256), no
> missing-value handling, no categorical splits. MLP is a teaching-size network trained on CPU, with no GPU and no
> autodiff beyond hand-coded backprop. Models trained on simulated order flow say nothing about real markets.
> Purged CV assumes label spans are correct.

### WP-15 pricing-II (≈ 3000 lines)

**Scope.**
- Smiles: SABR (Hagan 2002 lognormal formula and Obłój 2008 correction), SABR calibration (α, ρ, ν with β fixed).
- SVI: raw SVI, quasi-explicit calibration (Zeliade 2009) + Nelder-Mead polish, Durrleman g(k), slice and surface
  arbitrage checks, SSVI with power-law φ and the Gatheral-Jacquier sufficient conditions.
- Local vol: TotalVarianceSurface, Dupire local variance in total variance, local-vol MC pricer (parallel,
  deterministic).
- Calibration: Heston calibration by LM on COS prices. Move the rv rBergomi calibration (`pricing/rough/
  rbergomi_calibration`) and port test_calibration(_slow).
- CLI `mer_surface`.

**Files.**
```
libs/pricing/include/meridian/pricing/{sabr,svi,ssvi,arbitrage,local_vol,calibrate}.hpp
libs/pricing/include/meridian/pricing/rough/rbergomi_calibration.hpp
libs/pricing/src/{sabr,svi,svi_calibrate,ssvi,arbitrage,local_vol,local_vol_mc,heston_calibrate}.cpp
libs/pricing/src/rough/rbergomi_calibration.cpp
libs/pricing/tests/{test_sabr,test_svi,test_ssvi,test_arbitrage,test_dupire,test_local_vol_mc_slow,test_heston_calibrate,test_rbergomi_calibration,test_rbergomi_calibration_slow}.cpp
libs/pricing/apps/mer_surface.cpp
```
Deps: numerics. WP-03 must be merged. This is the only pricing WP in wave 5.

**Acceptance tests.**
| Test | Check | Tolerance / why |
|---|---|---|
| SABR limits [H] | β = 1, ν → 0 (1e-8) → flat vol α at all strikes; ATM formula equals the K → F limit of the general formula (continuity at K = F ± 1e-8) | abs 1e-7 / continuity rel 1e-6 |
| SABR vs MC (stat) | no published numeric benchmark exists [S]. Euler MC (absorbing at 0, β = 0.5, 2·10⁵ paths × 200 steps) vs Hagan at 3 strikes near ATM, T = 1: report the differences in vol points; `soft_` < 0.5 vol pt; hard check only that MC se is finite and the prices are monotone in K | soft only |
| SABR calibration round trip | generate vols from known (α, ρ, ν) by Hagan → recover the parameters | abs 1e-6 (noise-free, LM to tolerance) |
| SVI g [H] | g(k) ≥ 0 for the Gatheral-Jacquier example parameters known to be arbitrage-free; the Axel Vogt example raw SVI (a = −0.0410, b = 0.1331, ρ = 0.3060, m = 0.3586, σ = 0.4153, T = 0.99) has min g < 0 | sign checks only: these are well-known published sets, and the sign is robust |
| SVI calibration | noise-free slice from known raw parameters → recovered with w RMSE < 1e-10 | [H] |
| SSVI [H] | ρ = 0: the butterfly sufficient condition θφ(θ)² ≤ 4 holds at equality as the boundary (test 3.99 pass, 4.01 fail of `ssvi_sufficient_no_arb`); the power-law family passes iff η(1+\|ρ\|) ≤ 2 under the stated conditions (test 1.99 / 2.01) | exact boolean at the boundary ± 0.25% |
| sufficient ≠ iff | a parameter set failing the sufficient check but with numerically g ≥ 0 everywhere is printed as an example; LIMITS says the conditions are sufficient only | doc + soft |
| calendar | two SSVI slices with θ increasing → no calendar violations; swapping them → violations detected | exact boolean |
| Dupire [H] | a flat surface w = σ²T → local var = σ² everywhere | abs 1e-12 |
| Dupire repricing (slow, stat) | SVI surface from an SSVI (ρ = −0.3, η = 1, γ = 0.5) arbitrage-free; local-vol MC (2·10⁵ paths, 200 steps) reprices 5 strikes at 2 maturities | research suggests about 1e-5 [S]. Hard: within 4 MC se + 2e-3 discretisation band; soft print vs 1e-5. |
| local vol MC determinism (label parallel) | threads 1/4/16 bitwise equal | exact |
| Heston calibration | synthetic COS prices from FO parameters at 5 × 8 grid, start from (2, 0.05, 0.3, −0.3, 0.03) → recovers the parameters to 1e-4 and prices to 1e-8 | noise-free [H]; parameter tolerance looser because κ–θ are weakly identified |
| rv calibration port | all rv calibration assertions | as in rv |

**LIMITS.md text.**
> pricing-II: the Hagan SABR formula is an asymptotic expansion. It is inaccurate for long maturities and low
> strikes, can imply negative densities, and no exact published benchmark is used: SABR is checked only by limits
> and Monte Carlo. The SSVI no-arbitrage conditions implemented are the Gatheral-Jacquier *sufficient* conditions,
> not necessary ones. Raw-SVI butterfly checks are done numerically on a grid (finite k range). Dupire local vol is
> computed from the fitted total variance surface with linear interpolation in T between slices, and is noisy where
> ∂w/∂T is small. Heston calibration recovers synthetic parameters, but κ and θ are weakly identified on real data.

---

## Wave 6: strategies (WP-16, WP-17, WP-18)

Demo after wave 6:
- `mer_mm --model as|glft|sym` runs against the latent crowd and prints PnL ± se, sd(q) and fill rate, with
  DSR across the parameter grid.
- `mer_impact` runs the sqrt-law experiment and prints the fitted exponent with its CI (whatever it turns out to be).
- `mer_pairs` runs an EG test, Kalman hedge and pairs PnL on a cointegrated simulated pair.

### WP-16 mm (≈ 2600 lines)

**Scope.** ARCHITECTURE §6.11. Move ofl avellaneda_stoikov and port test_as_model. GLFT closed form (Guéant 2017
approximation) and exact solution (matrix exponential of the tridiagonal M with ω = 1 terminal, as in Guéant-Lehalle-
Fernandez-Tapia 2013), intensity estimator (fit A, k from fill rate vs depth on simulated data), online σ estimator
(EWMA of mid returns), MM strategy (backtest::Strategy) with model ∈ {Symmetric, AS, GLFT}, CLI `mer_mm` (single run
plus `--sweep` grid with eval DSR/PBO over the grid).

**Files.**
```
libs/mm/include/meridian/mm/{avellaneda_stoikov,glft,estimators,mm_strategy}.hpp
libs/mm/src/{avellaneda_stoikov,glft_closed,glft_exact,estimators,mm_strategy}.cpp
libs/mm/tests/{test_as_model,test_glft,test_estimators,test_mm_strategy,test_mm_experiment_slow}.cpp
libs/mm/apps/mer_mm.cpp
libs/mm/LIMITS.md
```
Deps: core, numerics, exchange, backtest, flow.

**GLFT formulas (normative).**
- ξ = γ. Closed form:
  `c1 = (1/(ξΔ)) ln(1 + ξΔ/k)` and
  `c2 = sqrt( γ / (2AΔk) · (1 + ξΔ/k)^{k/(ξΔ)+1} ) · σ`.
- With Δ = 1 (order size 1): δ^b(q) = c1 + (2q+1)/2·c2 and δ^a(q) = c1 − (2q−1)/2·c2.
- Exact solution: w_q(t) = [exp(−M(T−t))·1]_q, where M is tridiagonal with M_qq = α q² (α = kγσ²/2) and
  M_{q,q±1} = −η (η = A(1+γ/k)^{−(1+k/γ)}).
- Then δ^b(q) = (1/k) ln(w_q/w_{q+1}) + (1/γ) ln(1+γ/k), and δ^a symmetrically.
- The matrix exponential is computed with numerics expm_sym: M is symmetric.

**Acceptance tests.**
| Test | Check | Tolerance / why |
|---|---|---|
| AS port | every ofl test_as_model assertion | as in ofl |
| AS formulas [H] | reservation and spread equal the closed forms; q = 0 → reservation = s | abs 1e-14 |
| GLFT symmetry [H] | δ^b(q) = δ^a(−q) for the exact and closed forms | abs 1e-12 |
| GLFT exact vs closed (asymptotic) | for T − t → large (T = 100/η time units), at q = 0 and ±1, the exact quotes converge to within 2% of the closed form | the closed form is an approximation (Guéant). The 2% band is `soft_`; hard checks are only monotonicity (δ^b increasing in q) and that the exact solution is stationary (quotes at t and t − 1 differ by < 1e-10 for large T − t) |
| GLFT limit γ → 0 | the half-spread → 1/k + ... (Guéant risk-neutral limit) | abs 1e-6 at γ = 1e-8 |
| intensity fit | simulate fills with λ(δ) = A e^{−kδ} (A = 1.5, k = 0.8, 10⁶ Bernoulli trials across 10 depths) → k within 3 se of 0.8 | stat [H in expectation] |
| strategy smoke | AS and GLFT strategies run 1 simulated hour without rejects except post-only; inventory stays within ±max_inv | exact |
| experiment (slow) | 20 seeds × 3 models × latent crowd: report PnL mean ± se, sd(q), fill count, Sharpe. **No pass/fail on which model wins.** The orderflow-lab A8 result (AS halves sd(q) but PnL lower, −15.4 ± 2.0) is printed for comparison as [S]. The only hard checks: sd(q)_AS < sd(q)_Symmetric (inventory control is the mechanism, so it must hold), and the run is deterministic. | as stated |

**LIMITS.md text.**
> mm: AS and GLFT assume Brownian mid prices and Poisson fills with exponential intensity in depth. The simulated
> crowd is not exactly that, so model parameters (A, k, σ) are estimated, and model optimality does not carry over.
> The GLFT closed form is Guéant's asymptotic approximation. Results are for one simulated market. Whether AS/GLFT
> beat a symmetric quoter on PnL depends on the market. In orderflow-lab, AS reduced inventory risk but lost PnL.

### WP-17 exec (≈ 3200 lines)

**Scope.** ARCHITECTURE §6.12.
- Move ofl almgren_chriss and bertsimas_lo and port their tests.
- AC: add the exact discrete solution, the small-κT series, and the frontier.
- Obizhaeva-Wang optimal (exponential resilience).
- Propagator: kernels (exp, power, sum-exp, NNLS sum-exp fit), propagator cost, optimal schedule via QP on the
  symmetrised kernel matrix (convexity check via smallest eigenvalue), O(M) PropagatorState.
- Schedules: VWAP slicing (largest remainder), POV child sizing, implementation shortfall decomposition.
- Execution strategy (TWAP/VWAP/POV/AC/OW) on backtest.
- The **metaorder impact experiment** (§ RISKS R2), CLIs `mer_exec` and `mer_impact`.

**Files.**
```
libs/exec/include/meridian/exec/{almgren_chriss,bertsimas_lo,obizhaeva_wang,propagator,schedules,shortfall,exec_strategy,impact_experiment}.hpp
libs/exec/src/{almgren_chriss,bertsimas_lo,obizhaeva_wang,kernels,propagator,schedules,shortfall,exec_strategy,impact_experiment}.cpp
libs/exec/tests/{test_almgren_chriss,test_bertsimas_lo,test_ow,test_propagator,test_kernels,test_schedules,test_shortfall,test_exec_strategy,test_impact_experiment_slow}.cpp
libs/exec/apps/{mer_exec,mer_impact}.cpp
libs/exec/LIMITS.md
```
Deps: core, numerics, exchange, backtest, flow.

**Impact experiment (pre-registered; the code must implement exactly this).**
- Market: flow::MarketSim with a LatentCrowd (default config in `exec/impact_experiment.cpp` as a constant, also
  written to the results CSV header).
- Daily volume V is measured over a 1-hour no-metaorder burn-in. σ is the mid-return sd per √(metaorder duration).
- Metaorders: Q/V ∈ {0.0025, 0.005, 0.01, 0.02, 0.04, 0.08}, executed by TWAP as market child orders over a fixed
  duration. Each size gets 200 independent seeds, run in parallel via `qc::parallel_blocks`.
- Impact I = side·(mid_end − mid_start)/σ. The fitted exponent δ comes from OLS on log I vs log Q/V over the bucket
  means, with a bootstrap CI (eval stationary bootstrap over seeds).
- Decay: mean impact at 2× duration after the end divided by the peak (`decay_ratio_after`).
- **Pre-declared outcomes:**
  - δ ∈ [0.4, 0.7] with the CI excluding 1 → "square-root-like concave impact reproduced in simulation".
  - The CI includes 1 → "**linear impact (sqrt law not reproduced)**". Report the latent-liquidity parameters and the
    orderflow-lab A9 precedent (exponent 0.997).
  - Either result is shipped. The test does not assert which one happens.
- Test hard checks: determinism across threads; I > 0 on average for the largest size (t > 5); the fitted δ is
  finite with the CI computed. Everything else is a `soft_` print.

**Acceptance tests.**
| Test | Check | Tolerance / why |
|---|---|---|
| AC ports | ofl tests | as in ofl |
| AC continuous [H] | x(t) = X sinh(κ(T−t))/sinh(κT) at 11 points; λ = 0 → linear (TWAP) | abs 1e-12 |
| AC discrete [H] | exact discrete trades satisfy the discrete Euler-Lagrange equations (x_{j−1} − 2x_j + x_{j+1} = κ̃²τ² x_j) to 1e-10; as N → ∞ they approach the continuous solution with O(1/N) error (ratio test with N = 100, 200, 400: error ratios ∈ [1.8, 2.2]) | [H] |
| AC small κT | the series branch and the cosh branch agree at the switch point | rel 1e-10 |
| AC cost [H] | E and V of the TWAP schedule equal closed forms: E = ½γX² + ηX²/T (in AC's discrete form with the τ terms) | abs 1e-10 |
| OW [H] | x0 = xT = X/(ρT+2), the rate equals ρX/(ρT+2), the total equals X; the cost of the optimal schedule is ≤ the cost of 100 random feasible schedules | exact identity abs 1e-12; ordering property |
| propagator QP vs OW [H] | exp kernel (ρ), linear f, fine grid (N = 400 on [0, T] with endpoints) → QP solution ≈ OW: endpoint blocks within 1%, interior rate within 1% | discretisation error O(1/N) |
| kernel convexity | exp and power kernels give PSD Toeplitz matrices (min eig ≥ −1e-12); a non-decreasing kernel is flagged non-convex | [H] (Bochner / Alfonsi-Schied-Slynko) |
| sum-exp fit | power kernel γ = 0.4 on [1e-3, 1e3] fitted with M = 12 → max relative error < 1% | design target (NNLS on a log grid typically gives this) [S → hard 5%, soft 1%] |
| PropagatorState [H] | the O(M) recursion equals the direct O(n²) sum for sum-exp kernels | rel 1e-12 |
| VWAP / largest remainder | Σ slices = X exactly; each slice within 1 of the ideal | exact |
| IS decomposition [H] | components sum exactly to total for hand cases (integers in tick-lots) | exact |
| exec strategy | TWAP on sim completes ±0 lots by `end` when cross_at_end; IS computed | exact |
| impact experiment (slow, parallel) | see above | as stated |

**LIMITS.md text.**
> exec: AC and OW are optimal only under their own models (linear temporary impact; exponential resilience). The
> propagator QP assumes linear instantaneous impact f. Nonlinear f is supported in cost evaluation only, not in the
> optimiser. The impact experiment measures impact in *our simulator*. Whatever exponent it finds is a property of
> the latent-liquidity model and its parameters, not evidence about real markets. orderflow-lab's earlier simulator
> gave a linear exponent (0.997), and this experiment may too. Its result is reported, not tuned.

### WP-18 alpha (≈ 3100 lines)

**Scope.** ARCHITECTURE §6.13: ADF with lag selection (AIC/BIC, Schwert max lag) and MacKinnon critical values,
Engle-Granger (with EG-specific critical values for 2 variables), Johansen (trace + max-eig, with Osterwald-Lenum
critical value tables for k ≤ 5 embedded as constants), OU exact MLE, Bertram optimal bands, Kalman hedge, pairs
strategy on `run_sim_multi`, feature builder (OFI, imbalance, spread, microprice deviation, returns, vol), signal
strategy wrapping an ml model, CLIs `mer_pairs` and `mer_signal`.

**Files.**
```
libs/alpha/include/meridian/alpha/{adf,cointegration,ou,kalman,pairs,features,signal_strategy}.hpp
libs/alpha/src/{adf,adf_tables,engle_granger,johansen,johansen_tables,ou,bertram,kalman,pairs,features,signal_strategy}.cpp
libs/alpha/tests/{test_adf,test_adf_size_slow,test_eg,test_johansen,test_ou,test_bertram,test_kalman,test_pairs,test_features,test_signal_strategy,test_signal_pipeline_slow}.cpp
libs/alpha/apps/{mer_pairs,mer_signal}.cpp
libs/alpha/bench/{bench_alpha.cpp,baseline.csv}
libs/alpha/LIMITS.md
```
Deps: core, numerics, exchange, backtest, flow, ml, eval.

**Acceptance tests.**
| Test | Check | Tolerance / why |
|---|---|---|
| ADF critical values [H] | asymptotic (n = ∞) MacKinnon 5%: none −1.941, const −2.862, const+trend −3.410; 1%: −2.566, −3.430, −3.958 | abs 1e-3 (published to 3 decimals) |
| ADF size (slow, stat) | 2000 random walks n = 500: rejection rate at 5% ∈ [0.035, 0.065] | binomial sd 0.0049, so ± 3 sd |
| ADF power | AR(1) φ = 0.9, n = 1000: rejection at 5% > 0.9 | wide margin |
| ADF regression | the test statistic equals an independent OLS t-stat computed with qc::ols on the same design | abs 1e-10 |
| EG [H] | asymptotic 5% critical value for 2 variables with constant: −3.34 (MacKinnon 1991/2010) | abs 0.01 (tables vary by source in the 2nd decimal: the value is checked to that) |
| EG detection | simulated cointegrated pair (β = 1.5, OU spread θ = 5/yr) rejects; two independent RWs reject < 10% of 500 seeds | stat |
| Johansen [H] | k = 2, constant: 95% trace critical values (r = 0) 15.41, (r ≤ 1) 3.76 (Osterwald-Lenum) | abs 0.01 (tabulated to 2 decimals) |
| Johansen rank | 3-variable system with one cointegrating vector → rank5 = 1 in ≥ 90% of 200 seeds | stat |
| OU exact [H] | the AR(1) mapping: b = e^{−θΔ}; θ̂ from a simulated OU (θ = 5, μ = 0, σ = 0.3, Δ = 1/252, n = 10⁵) within 3 se; half-life = ln2/θ | formula abs 1e-14; stat 3 se |
| Bertram | bands symmetric around μ, entry > exit; expected return per time is maximised (perturbing bands by ±1% lowers it); uses erfi | property [H] |
| Kalman [H] | δ → 0 with a long sample → β converges to the OLS β of the full sample within 1e-3; innovation variance positive; a known 2-step hand calculation matches | abs 1e-12 hand calc |
| pairs strategy | on a cointegrated simulated pair: trades occur, final position flat, the ledger reconciles with fills; deterministic | exact |
| features | hand-built event stream → exact feature values | exact |
| signal pipeline (slow) | features → triple-barrier labels → purged CV GBT → signal strategy backtest → DSR over a 12-config grid; output CSV; hard checks: determinism, no lookahead (features at t use only events ≤ t, tested by perturbing future events and asserting unchanged features) | exact; performance printed only |

**LIMITS.md text.**
> alpha: cointegration tests use asymptotic or response-surface critical values. Small samples and structural breaks
> make them unreliable, and a rejection does not imply a tradable spread. The Bertram bands assume a known OU process
> and constant costs. Kalman hedge ratios depend on δ, which is a free parameter. Signal-strategy results come from
> simulated order flow and come with DSR/PBO to show how much of the apparent edge is selection. No result here
> claims real-market alpha.

---

## Wave 7: advanced pricing and integration (WP-19, WP-20)

Demo after wave 7: `tools/run_demo.sh` runs the full DEMO.md showcase. `tools/bench_all.sh` runs every bench and
compares against the baselines.

### WP-19 pricing-III (≈ 3000 lines)

**Scope.**
- PDE: 1-D BS Crank-Nicolson PDE in log-space with Rannacher start-up, American via the penalty method or PSOR
  (choose penalty; document), and McDonald-Schroder symmetry test.
- Monte Carlo: Longstaff-Schwartz American put (polynomial basis in S/K, ITM-only regression, independent pricing
  paths for a low-biased estimate, antithetic) and Bermudan max-call on 2 assets (basis: 1, S1, S2, S1², S2², S1S2,
  max, max²), parallel and deterministic.
- Rough Heston: fractional Adams predictor-corrector for the fractional Riccati equation (Diethelm-Ford-Freed), the
  rough Heston CF and COS pricing via rough_heston_cf.
- CLI `mer_american`, `mer_rough`.

**Files.**
```
libs/pricing/include/meridian/pricing/{pde,lsm,rough_heston}.hpp
libs/pricing/src/{pde_cn,pde_american,lsm_put,lsm_bermudan,rough_heston_adams,rough_heston_cf}.cpp
libs/pricing/tests/{test_pde,test_pde_american,test_lsm,test_lsm_slow,test_bermudan_slow,test_lsm_parallel,test_rough_heston,test_rough_heston_slow}.cpp
libs/pricing/apps/{mer_american,mer_rough}.cpp
```
Deps: numerics. WP-15 must be merged. This is the only pricing WP in wave 7.

**Acceptance tests.**
| Test | Check | Tolerance / why |
|---|---|---|
| PDE European [H] | put S=K=100, r=0.05, σ=0.2, T=1, grid 400 × 200 with Rannacher → BS 5.573526 | abs 1e-3 at 400×200 (research: 1e-6 is [?]. **Do not assert 1e-6.** Print the error.) Plus a convergence-order check: errors at (100,50), (200,100), (400,200) have ratios ∈ [3, 5] (second order → 4) |
| PDE American [H] | same put, American → 6.090 | abs 2e-3 at 800 × 400 (oracle 6.090 ± 0.001 from converged CRR n = 8000 = 6.09028; add the PDE error) |
| McDonald-Schroder [H] | American call(S, K, r, q, σ) = American put(K, S, q, r, σ) on the PDE | abs 1e-3 (both PDE-approximated on matched grids) |
| early exercise premium | American ≥ European, and with q = 0 the American call equals the European call | ordering exact; call equality abs 1e-6 on the same grid |
| LSM table (slow, stat) [H] | K = 40, r = 0.06, q = 0, 50 exercise dates/yr: (S, σ, T) → American: (36, 0.2, 1) 4.487, (40, 0.2, 1) 2.320, (44, 0.4, 2) 5.647, plus the rest of the grid in research note 02 line 175. Use 10⁵ paths + 10⁵ independent pricing paths | the reference values are converged finite-difference American values (the LS paper's FD column is [MED/LOW] and is *not* used). Hard: \|LSM − ref\| ≤ 3 se + 0.02 (LSM low bias from a finite basis and exercise dates); soft: within 2 se. European column (3.844, 2.066, 5.202) checked against BS closed form abs 1e-3. |
| Bermudan max-call (slow, stat) | d = 2, S0 ∈ {90, 100, 110}, K = 100, r = 0.05, q = 0.1, σ = 0.2, ρ = 0, T = 3, 9 dates → reference 8.075 / 13.902 / 21.345; Andersen-Broadie intervals [8.053, 8.082], [13.892, 13.934], [21.316, 21.359] | hard: LSM ∈ [AB_lo − 3 se − 0.03, AB_hi + 3 se]; soft: within the AB interval |
| LSM determinism (label parallel) | threads 1/4/16 bitwise equal | exact |
| Adams Mittag-Leffler test [H-identity, S-rates] | D^α h = c − λh with α = 0.75, c = 0.5 − 0.3i, λ = 1.3, h(0) = 0 has the exact solution h(t) = c t^α E_{α,α+1}(−λt^α) (numerics::mittag_leffler) | hard: error at N = 800 < 1e-5 and non-increasing over N ∈ {50, 100, 200, 400, 800}. The research figures (3.7e-5 → 2.9e-7, ratio ≈ 3.35) are implementation-specific [S]: print them. |
| α = 1 → Heston [H] | rough_heston_cf with α = 1 (classical Heston) reproduces the WP-03 Heston COS price for the FO parameters | abs 1e-6 at 2000 Adams steps (Adams is O(h^{1+α}) ≈ O(h²) at α = 1, h = 1/2000) |
| ν = 0 closed form [H] | with ν = 0 the Riccati is linear: h(t) = ½(−a² − ia) t^α E_{α,α+1}(−λt^α) | abs 1e-6 at N = 800 |
| rough Heston martingale | \|φ(−i) − 1\| (drift-adjusted) ≤ 1e-8 at N = 400 | abs 1e-8 (Adams error) |

**LIMITS.md text.**
> pricing-III: the 1-D PDE handles constant-coefficient Black-Scholes only (no local vol PDE). American exercise uses
> a penalty method, accurate to about 1e-3 at practical grids, and the 1e-6 European accuracy quoted in some notes is
> not claimed. LSM is low-biased (sub-optimal exercise from a finite basis). Prices come with MC standard errors and
> are checked against literature intervals, not point values. Rough Heston uses the fractional Adams scheme, whose
> error is O(N^{−(1+α)}) at best and is often worse near t = 0 because of the singular kernel. The rates printed are
> those of this implementation.

### WP-20 integration, demo, benches (≈ 2500 lines)

**Scope.**
- `apps/mer_demo.cpp`: the end-to-end showcase in DEMO.md, with subcommands per act.
- `tests/integration/*.cpp`: scenarios I-1 … I-10 from TESTPLAN §8.
- `tools/run_demo.sh` and `tools/bench_all.sh`.
- Bench baselines for any library missing one.
- `results/README` explaining each CSV.
- The final determinism matrix test (TESTPLAN §5).
- Fill in DEMO.md's "Result" fields with the measured numbers (the text plus the CSV path). That is the only edit to
  a design document, and it is limited to the Result fields.

**Files.**
```
meridian/apps/CMakeLists.txt  meridian/apps/mer_demo.cpp  meridian/apps/demo_acts.cpp  meridian/apps/demo_acts.hpp
meridian/tests/integration/CMakeLists.txt
meridian/tests/integration/{test_journal_replay,test_gateway_mm_crowd,test_itch_roundtrip_backtest,test_sim_replay_consistency,test_pricing_surface_pipeline,test_risk_portfolio_pipeline,test_alpha_pipeline,test_exec_vs_mm_same_market,test_determinism_matrix,test_crash_recovery}.cpp
meridian/tools/{run_demo.sh,bench_all.sh}
meridian/results/README.md
```
Deps: all libraries. The integration CMake file uses `meridian_add_test(integration ... LIBS ...)`, where the
`integration` pseudo-lib is a nameless INTERFACE target created by B-00's helper.

**Acceptance.** Every TESTPLAN §8 scenario passes. `tools/run_demo.sh` completes in ≤ 15 min in release, with peak
RSS ≤ 3 GB, checked by `/usr/bin/time -v` inside the script. The bench comparison is green. Every DEMO.md headline has
a CSV in `results/`.

**LIMITS (top-level `meridian/LIMITS.md`, created by WP-20, linking all the per-library files).**
> Meridian is a research and education platform. Its markets are simulated, its protocols are its own, and no
> component is certified for live trading. Every headline number in DEMO.md is produced by a named, seeded
> experiment and can be regenerated with `tools/run_demo.sh`.

---

## Wave summary

| Wave | Parallel WPs | Demo at end of wave |
|---|---|---|
| 0 | B-00 (lead) | build skeleton, dependency check |
| 1 | WP-01 core · WP-02 numerics · WP-03 pricing-I | Heston COS convergence table, BS/VG/CGMY oracles, SPSC bench, QP demo |
| 2 | WP-04 journal · WP-05 exchange-I · WP-06 risk | random-order book with differential check; journal crash/recover/replay; VaR + Kupiec |
| 3 | WP-07 exchange-II · WP-08 feed · WP-09 eval | auction demo; engine → ITCH → L3 book with equal hash; DSR/PBO |
| 4 | WP-10 gateway · WP-11 flow · WP-12 portfolio | TCP crowd → journal → replay hash; latent-crowd sim; portfolio optimisers |
| 5 | WP-13 backtest · WP-14 ml · WP-15 pricing-II | sim/replay backtests; GBT with purged CV; SVI/SSVI/Dupire/Heston calibration |
| 6 | WP-16 mm · WP-17 exec · WP-18 alpha | AS/GLFT vs symmetric MM; sqrt-law experiment; pairs + ML signal with DSR |
| 7 | WP-19 pricing-III · WP-20 integration | American/Bermudan/rough Heston; full `run_demo.sh` showcase |

How the dependencies are respected, wave by wave:
- W2 needs only W1.
- W3: WP-07 and WP-08 both need WP-05. WP-08 codes against WP-05's frozen types, and WP-09 needs only numerics.
- W4: gateway needs journal, exchange and feed; flow needs exchange and numerics; portfolio needs risk.
- W5: backtest needs feed and flow; ml needs eval; pricing-II needs pricing-I.
- W6 needs backtest, flow and ml.
- W7: WP-19 needs pricing-II.

No two WPs in a wave edit the same library, except WP-03, WP-15 and WP-19, which all edit pricing and are deliberately
placed in different waves.
