#include <qc/test.hpp>

#include <stdexcept>

#include "meridian/portfolio/black_litterman.hpp"
#include "test_util.hpp"

using namespace meridian::portfolio;
using pt::Mat;
using pt::Vec;

namespace {
const Vec kMkt{0.3, 0.25, 0.2, 0.15, 0.1};
Mat views() {
    Mat P(2, 5);
    P(0, 0) = 1.0;
    P(0, 1) = -1.0;
    P(1, 4) = 1.0;
    return P;
}
}  // namespace

TEST_CASE("no views: posterior is the equilibrium and w is the market portfolio") {
    const Mat S = pt::market_cov();
    const BlResult r = black_litterman(S, kMkt, 2.5, 0.05, Mat(), Vec{}, Mat());
    const Vec sw = meridian::numerics::matvec(S, kMkt);
    for (std::size_t i = 0; i < 5; ++i) {
        CHECK(std::fabs(r.pi[i] - 2.5 * sw[i]) <= 1e-10);       // [H] pi = delta S w_mkt
        CHECK(std::fabs(r.mu_post[i] - r.pi[i]) <= 1e-10);     // [H]
    }
    pt::check_vec(r.w, kMkt, 1e-10);  // [H]
    for (std::size_t i = 0; i < r.cov_post.a.size(); ++i) CHECK(std::fabs(r.cov_post.a[i] - 1.05 * S.a[i]) <= 1e-12);
}

TEST_CASE("certain views are met exactly in the limit") {
    Mat Om = Mat::identity(2);
    for (double& v : Om.a) v *= 1e-12;
    const Vec Q{0.02, 0.10};
    const BlResult r = black_litterman(pt::market_cov(), kMkt, 2.5, 0.05, views(), Q, Om);
    pt::check_vec(meridian::numerics::matvec(views(), r.mu_post), Q, 1e-6);  // [H] 1e-12 ridge limit
}

TEST_CASE("He-Litterman case against the information form") {
    const Mat S = pt::market_cov(), P = views();
    const Mat full = meridian::numerics::matmul(meridian::numerics::matmul(P, S), meridian::numerics::transpose(P));
    Mat Om(2, 2);
    Om(0, 0) = 0.05 * full(0, 0);
    Om(1, 1) = 0.05 * full(1, 1);
    const BlResult r = black_litterman(S, kMkt, 2.5, 0.05, P, {0.02, 0.10}, Om);
    // [H] numpy: M = [(tau S)^-1 + P' Om^-1 P]^-1, mu = M [(tau S)^-1 pi + P' Om^-1 Q] (explicit inverses).
    pt::check_vec(r.mu_post,
                  {0.018101438625822454, 0.013166048700248081, 0.05117001492108007, 0.05289630186423614,
                   0.07170619404594974},
                  1e-12);
    pt::check_vec(r.w,
                  {0.7155754503289824, -0.16557545032898277, 0.20000000000000007, 0.1499999999999999,
                   0.22575024868466792},
                  1e-10);
    const Vec diag{r.cov_post(0, 0), r.cov_post(1, 1), r.cov_post(2, 2), r.cov_post(3, 3), r.cov_post(4, 4)};
    pt::check_vec(diag,
                  {0.0104982741883292, 0.023310373746089956, 0.041839844676949636, 0.06542009357135152,
                   0.09224781576960414},
                  1e-12);
    CHECK(std::fabs(r.cov_post(0, 1) - 0.009473249919102577) <= 1e-12);
    CHECK(std::fabs(r.cov_post(1, 0) - r.cov_post(0, 1)) <= 1e-15);
}

TEST_CASE("argument checks") {
    const Mat S = pt::market_cov();
    CHECK_THROWS_AS((void)black_litterman(S, Vec(4, 0.25), 2.5, 0.05, Mat(), {}, Mat()), std::invalid_argument);
    CHECK_THROWS_AS((void)black_litterman(S, kMkt, 2.5, 0.0, Mat(), {}, Mat()), std::invalid_argument);
    CHECK_THROWS_AS((void)black_litterman(S, kMkt, 2.5, 0.05, views(), {0.1}, Mat::identity(1)), std::invalid_argument);
    Mat bad = Mat::identity(2);
    for (double& v : bad.a) v *= -1.0;
    CHECK_THROWS_AS((void)black_litterman(S, kMkt, 2.5, 0.05, views(), {0.0, 0.0}, bad), std::invalid_argument);
}
