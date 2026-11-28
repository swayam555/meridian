# portfolio: known limits

## WP-12

portfolio: single-period mean-variance. Optimal weights are very sensitive to μ (no claim of out-of-sample
optimality). Max Sharpe needs a positive excess return for at least one asset. Black-Litterman uses the
He-Litterman parameterisation, and τ and Ω are the caller's choices. HRP uses single linkage only. Kelly results
assume the stated distribution is known exactly. Estimation error makes full Kelly too aggressive in practice.

Discovered while implementing:

- **QP wrapper.** Every QP objective is divided by the mean diagonal of P before solving, so tolerances do not depend
  on covariance units. ADMM + polish first; if the point is not Solved with kkt < 1e-8, or is unpolished and above
  1e-11, Goldfarb-Idnani is tried (proximal-point iterations with eps = 1e-4 when P is only semidefinite, which is the
  case with turnover auxiliaries, LPs and singular covariances). If that also fails the ADMM point is reported as
  SolvedInaccurate. In 400 random long-only/box/turnover problems (n 2..40) every one reached Solved; 19 needed the
  fallback. The worst turnover excess seen was 1.7e-8 on a stress run (hard tests use 1e-8 on smaller cases).
- **Turnover.** Added only when the problem without it breaks the limit (so auxiliary variables are not needed when slack).
- **Max Sharpe** uses the homogenisation with kappa eliminated through the budget row (needs budget > 0). Status
  PrimalInfeasible when no excess return is positive; DualInfeasible when the optimum needs unbounded leverage.
- **Frontier** top target is the LP maximum of mu'w (inside by 1e-9 relative); if unbounded, max(budget max mu, ...).
- **BL** w = (delta Sigma)^{-1} mu_post uses the prior Sigma, so no views gives w_mkt exactly; cov_post = Sigma + M.
- **ERC** returns an empty vector on non-convergence. **HRP** child order is label-independent (smallest variance,
  then row sum, then index), which makes the output permutation-equivariant; ties fall back to index.
- **Reference literals** (five-asset market in tests/test_util.hpp) were computed with numpy 2.5.5 / scipy 1.18.1 in a
  throwaway uv venv in the session scratchpad (scipy linkage, root solve, support enumeration, information-form BL).
- **Tests.** No `parallel` tests (no thread parameters), so tsan has nothing to run for this library.
