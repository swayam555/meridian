// POT on Student-t(4), 1e6 draws: VaR(0.999) against the exact t quantile 7.173182. The 3% claim is the research figure
// [S] (soft); the hard backstop is 10%.
#include <qc/test.hpp>
#include <meridian/testing/soft.hpp>

#include <cmath>
#include <vector>

#include <qc/rng.hpp>

#include "meridian/risk/evt.hpp"
#include "meridian/risk/var.hpp"

using namespace meridian::risk;

TEST_CASE("POT VaR(0.999) on 1e6 t4 draws") {
    qc::RngStream rng(4701, 1, 10);
    std::vector<double> x(1000000);
    for (double& v : x) {
        double c = 0.0;
        for (int k = 0; k < 4; ++k) {
            const double z = rng.normal();
            c += z * z;
        }
        v = rng.normal() / std::sqrt(c / 4.0);  // t4
    }
    const GpdFit f = pot_fit(x, 0.95);
    const VarEs v = pot_var_es(f, 0.999);
    constexpr double want = 7.173182;
    MESSAGE("xi = " << f.xi << " (theory 0.25), beta = " << f.beta << ", u = " << f.threshold << ", exceedances " << f.n_exceed);
    MESSAGE("POT VaR(0.999) = " << v.var << " vs " << want << " (rel " << (v.var - want) / want << "), ES " << v.es);
    CHECK(std::fabs(v.var - want) <= 0.10 * want);
    meridian::testing::soft_near("pot_t4_var999_3pct", v.var, want, 0.0, 0.03);
    // historical at 0.999 for reference (1000 tail points: noisier than POT)
    std::vector<double> pnl(x.size());
    for (std::size_t i = 0; i < x.size(); ++i) pnl[i] = -x[i];
    MESSAGE("historical VaR(0.999) = " << historical(pnl, 0.999).var);
    CHECK(f.xi > 0.05);
    CHECK(f.xi < 0.5);
}
