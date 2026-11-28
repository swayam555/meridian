# numerics: known limits

## WP-02

numerics: dense only. Matrices above about 500×500 are slow (Jacobi eigen is O(n³) per sweep) and memory is O(n²).
The ADMM QP is a dense re-implementation of the OSQP algorithm, not OSQP itself. It is first order: without polish
it is accurate only to about 1e-5, and polish can fail on degenerate active sets, in which case it reports
polished = false and the unpolished x. Goldfarb-Idnani needs G strictly positive definite. The special functions
are tested only over the ranges listed in TESTPLAN (Mittag-Leffler for |z| ≤ 5 plus a negative real asymptotic
branch). Outside those ranges, accuracy is unverified. LM is the roughvol implementation, moved; its iteration
counts are implementation details.

Discovered while implementing:

- **Polish acceptance.** The polished x is accepted when it is feasible to 1e-9·max(1, ‖Ax‖∞) and its KKT residual
  (primal, dual, complementarity) is no worse than max(unpolished KKT residual, 1e-9). When the guessed active set
  has more rows than variables (a degenerate vertex, which the 200-problem differential test produces on purpose by
  placing 30% of the constraints through the generating point) the reduced KKT multipliers are not unique and can have
  the wrong sign. In that case polish keeps the exact vertex x and the ADMM multipliers, and still reports
  polished = true. Polish is not attempted when there are no constraints (m = 0) or the status is not Solved.
- **kkt_residual.** Complementarity is max_i of y_i⁺|u_i − (Ax)_i| + y_i⁻|(Ax)_i − l_i|. A multiplier pointing at an
  absent bound contributes |y_i|, not infinity: ADMM leaves rounding-size multipliers (1e-17) on loose rows.
- **Multiplier sign conventions differ.** ADMM follows OSQP (Px + q + A'y = 0, y ≤ 0 on an active lower bound).
  Goldfarb-Idnani returns u ≥ 0 for CI rows with Gx + g = CE'y_e + CI'y_i, in the order [CE rows, CI rows].
  `kkt_residual` is defined for the ADMM convention only.
- **ADMM infeasibility tests** use eps_pinf = eps_dinf = 1e-5 and are evaluated every 5 iterations (the same interval
  as the termination test). Status SolvedInaccurate means both residuals are within 10× of the requested tolerances
  at max_iter.
- **Goldfarb-Idnani** selects the violated constraint with the largest normalised violation, adds equalities first and
  never drops them, and treats a linearly dependent equality as redundant when it is consistent (|s| ≤ 1e-10·scale)
  and as PrimalInfeasible otherwise. The iteration cap is 50·(n + m) + 1000, after which it returns MaxIter.
- **project_simplex** at v = (0.5, 1.2, −0.3): the exact answer is w = (0.15, 0.85, 0) with threshold 0.35. The WP table
  prints (0.85, 0.15, 0), which has the entries swapped; the threshold is right. The test checks the exact answer.
- **LM** was copied, not moved: `roughvol/` is frozen and still owns its own `rv::levenberg_marquardt`, which WP-15
  removes when `rbergomi_calibration` moves. All assertions of `roughvol/tests/test_lm.cpp` that test LM were ported
  unchanged (3 cases); the fourth case there tests the rBergomi calibration transforms and belongs to WP-15.
  Additions: `LmOptions::fd_jacobian` (never ask for J, forward differences with step 1e-7(1+|x_j|)) and an automatic
  finite-difference fallback when the callback leaves a non-null J empty.
- **Gauss-Legendre** nodes come from Newton iteration in `long double` and are rounded to double, so the double
  nodes are correctly rounded and exactly symmetric. Even moments x^k, k ≤ 2n−1, n ≤ 64 are reproduced to a worst
  relative error of about 3.8e-15 (limit 1e-14).
- **integrate_adaptive** stops bisecting at depth 50 or when |K15 − G7| ≤ the interval's share of `tol`. Endpoint
  singularities stronger than √x are not resolved to `tol` (∫₀¹ x^{-1/2} dx is off by about 1.4e-9); use a
  substitution first.
- **brent_min** replaces x only on a strict improvement, so a function tie (f(x) = f(u) in rounding, within about
  1.5e-8 of the minimiser) never drags x away from a point already found by a parabolic step.
- **Special functions.** Γ uses Lanczos (g = 7, n = 9; about 1e-15 relative) with exact factorials at integers ≤ 171;
  log Γ uses Stirling for x ≥ 15. `erfi` uses the positive-term Maclaurin series up to |x| = 6 and the Dawson
  asymptotic series above (it overflows to inf near |x| = 26.6, as e^{x²} does). Mittag-Leffler returns NaN for any
  |z| > 5 except real z < −5 with 0 < α ≤ 1 (asymptotic expansion; for α < 1 the exponential contribution is beyond
  all orders; for α = 1 it is included). The series loses digits by cancellation as |z| → 5 on the negative axis
  (the tests check rel 1e-12 at z = −3 for α = 1; nothing tighter is claimed). Accuracy of the asymptotic branch near |z| = 6 for α < 1 is
  limited by the smallest term of the divergent series and is not verified for those α.
- **sym_eigen** symmetrises as (A + A')/2, sets eliminated off-diagonal entries to exact zero, and fixes the sign of
  each eigenvector so that its first component above 1e-10 is positive. Eigenvectors of repeated eigenvalues are an
  arbitrary orthonormal basis of the eigenspace.
- **ldlt** pivots on the largest remaining |diagonal| entry. That is safe for SPD and quasi-definite matrices (the
  ADMM KKT matrix); a symmetric matrix whose remaining diagonal is all zero (for example [[0,1],[1,0]]) reports ok = false.
- **Tests.** There are no `parallel` tests (the library has no thread parameter), so `tsan --test` has nothing to run.
  TESTPLAN D-5 (CRC32C) is listed against WP 02 but belongs to core (WP-01) and is not implemented here.
- **Bench.** `bench/baseline.csv` comes from one release run with the build lock held; other agents' builds were
  excluded but the machine was not otherwise idle.

## Found during portfolio integration

- **ADMM does not solve every portfolio problem to tolerance.** On the efficient frontier it failed on 13 points; the
  portfolio library falls back to the Goldfarb-Idnani active-set solver for these (see portfolio LIMITS). Do not use
  the ADMM solver alone for frontier tracing.
