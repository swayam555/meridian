// GARCH parameter recovery at 1e5 observations. The 5% band is the research claim [MED -> S]; the hard band is 15%.
#include <qc/test.hpp>
#include <meridian/testing/soft.hpp>

#include <cmath>

#include "meridian/risk/garch.hpp"

using namespace meridian::risk;
using meridian::testing::soft_near;

TEST_CASE("GARCH(1,1) recovery: (1e-6, 0.08, 0.90), n = 1e5, seed 1") {
    const Garch11 truth{1e-6, 0.08, 0.90, 0.0, 0, true};
    const auto r = garch_simulate(truth, 100000, 1);
    const Garch11 f = garch_fit(r);
    MESSAGE("omega=" << f.omega << " alpha=" << f.alpha << " beta=" << f.beta << " loglik=" << f.loglik << " iters=" << f.iters
                     << " converged=" << f.converged);
    CHECK(std::fabs(f.omega - truth.omega) <= 0.15 * truth.omega);
    CHECK(std::fabs(f.alpha - truth.alpha) <= 0.15 * truth.alpha);
    CHECK(std::fabs(f.beta - truth.beta) <= 0.15 * truth.beta);
    soft_near("garch_omega_5pct", f.omega, truth.omega, 0.0, 0.05);
    soft_near("garch_alpha_5pct", f.alpha, truth.alpha, 0.0, 0.05);
    soft_near("garch_beta_5pct", f.beta, truth.beta, 0.0, 0.05);
    CHECK(f.loglik >= garch_loglik(truth, r) - 1e-3);
}
