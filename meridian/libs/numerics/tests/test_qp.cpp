// QP unit tests: the quadprog example, status codes, equality-only closed form, projections.
#include <qc/test.hpp>
#include <meridian/testing/soft.hpp>

#include <cmath>
#include <limits>

#include "meridian/numerics/qp.hpp"
#include "test_util.hpp"

using namespace meridian::numerics;
namespace mt = meridian::testing;
constexpr double kInf = std::numeric_limits<double>::infinity();

namespace {
// quadprog's documented example: min 1/2 x'x - 5 x2 s.t. -4x1-3x2 >= -8, 2x1+x2 >= 2, -2x2+x3 >= 0.
// Exact solution (10/21, 22/21, 44/21), f = -50/21, multipliers (0, 5/21, 44/21).
struct Example {
    Mat G = Mat::identity(3), CI = Mat(3, 3), CE;
    Vec g = {0, -5, 0}, ci = {-8, 2, 0}, ce;
    Example() {
        const double rows[9] = {-4, -3, 0, 2, 1, 0, 0, -2, 1};
        std::copy(rows, rows + 9, CI.a.begin());
    }
    [[nodiscard]] QpProblem admm_form() const {
        QpProblem p{G, g, CI, ci, Vec(3, kInf)};
        return p;
    }
};
}  // namespace

TEST_CASE("quadprog example [H]: active set abs 1e-12, ADMM+polish abs 1e-8, ADMM raw abs 1e-5") {
    const Example ex;
    const auto r = qp_active_set(ex.G, ex.g, ex.CE, ex.ce, ex.CI, ex.ci);
    REQUIRE(r.status == QpStatus::Solved);
    CHECK(qc::test::close(r.x[0], 10.0 / 21, 1e-12));  // exact rational solution of a 3x3 problem
    CHECK(qc::test::close(r.x[1], 22.0 / 21, 1e-12));
    CHECK(qc::test::close(r.x[2], 44.0 / 21, 1e-12));
    CHECK(qc::test::close(r.obj, -50.0 / 21, 1e-12));
    CHECK(qc::test::close(r.y[0], 0.0, 1e-12));
    CHECK(qc::test::close(r.y[1], 5.0 / 21, 1e-12));
    CHECK(qc::test::close(r.y[2], 44.0 / 21, 1e-12));
    CHECK(r.prim_res <= 1e-12);
    CHECK(r.dual_res <= 1e-12);

    QpSettings st;
    const auto a = qp_admm(ex.admm_form(), st);  // ADMM+polish: polish makes it exact up to conditioning
    REQUIRE(a.status == QpStatus::Solved);
    for (int i = 0; i < 3; ++i) CHECK(qc::test::close(a.x[static_cast<std::size_t>(i)], r.x[static_cast<std::size_t>(i)], 1e-8));
    CHECK(qc::test::close(a.obj, -50.0 / 21, 1e-8));
    MESSAGE("ADMM: iters=" << a.iters << " polished=" << a.polished);
    CHECK(a.polished);
    // ADMM multipliers use the OSQP sign: y = -u on the active lower bounds
    CHECK(qc::test::close(a.y[1], -5.0 / 21, 1e-7));
    CHECK(qc::test::close(a.y[2], -44.0 / 21, 1e-7));
    CHECK(kkt_residual(ex.admm_form(), a) < 1e-7);

    st.polish = false;  // first-order method: 1e-5 is the stated accuracy
    const auto raw = qp_admm(ex.admm_form(), st);
    REQUIRE(raw.status == QpStatus::Solved);
    CHECK_FALSE(raw.polished);
    for (int i = 0; i < 3; ++i) CHECK(qc::test::close(raw.x[static_cast<std::size_t>(i)], r.x[static_cast<std::size_t>(i)], 1e-5));
    mt::soft_in("admm_raw_iters_below_2000", raw.iters, 1, 2000);  // [S] implementation detail
}

TEST_CASE("ADMM works without scaling and without adaptive rho") {
    const Example ex;
    QpSettings st;
    st.scaling = false;
    st.adaptive_rho = false;
    const auto a = qp_admm(ex.admm_form(), st);
    REQUIRE(a.status == QpStatus::Solved);
    CHECK(qc::test::close(a.x[1], 22.0 / 21, 1e-7));
}

TEST_CASE("infeasible and unbounded statuses are exact [H]") {
    {  // x >= 1 and x <= 0
        Mat a(2, 1);
        a(0, 0) = a(1, 0) = 1;
        const QpProblem p{Mat(1, 1), {0.0}, a, {1.0, -kInf}, {kInf, 0.0}};
        CHECK(qp_admm(p).status == QpStatus::PrimalInfeasible);
    }
    {  // P = 0, q = -1, x >= 0
        Mat a(1, 1);
        a(0, 0) = 1;
        const QpProblem p{Mat(1, 1), {-1.0}, a, {0.0}, {kInf}};
        CHECK(qp_admm(p).status == QpStatus::DualInfeasible);
    }
    {  // active set: x1 >= 1 and -x1 >= 0 cannot hold together
        Mat ci(2, 1);
        ci(0, 0) = 1;
        ci(1, 0) = -1;
        const auto r = qp_active_set(Mat::identity(1), {0.0}, Mat(), {}, ci, {1.0, 0.0});
        CHECK(r.status == QpStatus::PrimalInfeasible);
    }
    {  // equalities x1 + x2 = 1 and x1 + x2 = 2
        Mat ce(2, 2);
        ce(0, 0) = ce(0, 1) = ce(1, 0) = ce(1, 1) = 1;
        const auto r = qp_active_set(Mat::identity(2), {0, 0}, ce, {1.0, 2.0}, Mat(), {});
        CHECK(r.status == QpStatus::PrimalInfeasible);
    }
}

TEST_CASE("bad input and non-convex") {
    Mat neg(2, 2);
    neg(0, 0) = 1;
    neg(1, 1) = -1;
    const QpProblem nc{neg, {0, 0}, Mat(0, 2), {}, {}};
    CHECK(qp_admm(nc).status == QpStatus::NonConvex);
    QpProblem bad{Mat::identity(2), {0, 0}, Mat::identity(2), {1.0, 2.0}, {0.0, 3.0}};  // l > u in row 0
    CHECK(qp_admm(bad).status == QpStatus::BadInput);
    bad.u = {1.0};  // size mismatch
    CHECK(qp_admm(bad).status == QpStatus::BadInput);
    CHECK(qp_active_set(neg, {0, 0}, Mat(), {}, Mat(), {}).status == QpStatus::BadInput);   // G not SPD
    CHECK(qp_active_set(Mat::identity(2), {0, 0, 0}, Mat(), {}, Mat(), {}).status == QpStatus::BadInput);
    QpSettings st;
    st.alpha = 2.5;
    CHECK(qp_admm({Mat::identity(1), {0.0}, Mat(0, 1), {}, {}}, st).status == QpStatus::BadInput);
}

TEST_CASE("equality-only QP equals G^-1 1 / 1'G^-1 1 [H, abs 1e-10]") {
    for (int n : {2, 5, 12}) {
        qc::RngStream rng = numtest::stream(7201, static_cast<std::uint64_t>(n));
        const Mat g = numtest::spd(rng, n, 1.0);
        const Vec ones(static_cast<std::size_t>(n), 1.0);
        const Vec ginv1 = cholesky_solve(*cholesky(g), ones);
        double s = 0;
        for (double v : ginv1) s += v;
        Mat ce(1, n);
        for (int j = 0; j < n; ++j) ce(0, j) = 1;
        const auto as = qp_active_set(g, Vec(static_cast<std::size_t>(n), 0.0), ce, {1.0}, Mat(), {});
        REQUIRE(as.status == QpStatus::Solved);
        const QpProblem p{g, Vec(static_cast<std::size_t>(n), 0.0), ce, {1.0}, {1.0}};
        const auto ad = qp_admm(p);
        REQUIRE(ad.status == QpStatus::Solved);
        for (int i = 0; i < n; ++i) {
            const double want = ginv1[static_cast<std::size_t>(i)] / s;
            CHECK(qc::test::close(as.x[static_cast<std::size_t>(i)], want, 1e-10));
            CHECK(qc::test::close(ad.x[static_cast<std::size_t>(i)], want, 1e-10));
        }
    }
}

TEST_CASE("ADMM: LP-like P = 0 box problem, unconstrained and loose rows") {
    Mat a = Mat::identity(3);  // x in [0, 1]^3, min q'x with P = 0: x = (0, 1, 0)
    const QpProblem p{Mat(3, 3), {1.0, -1.0, 0.5}, a, {0, 0, 0}, {1, 1, 1}};
    const auto r = qp_admm(p);
    REQUIRE(r.status == QpStatus::Solved);
    CHECK(qc::test::close(r.x[0], 0.0, 1e-6));
    CHECK(qc::test::close(r.x[1], 1.0, 1e-6));
    CHECK(qc::test::close(r.x[2], 0.0, 1e-6));
    CHECK(qc::test::close(r.obj, -1.0, 1e-6));

    qc::RngStream rng = numtest::stream(7202, 0);  // m = 0: unconstrained minimiser -P^-1 q
    const Mat pm = numtest::spd(rng, 6, 1.0);
    Vec q = numtest::randn_vec(rng, 6), nq = q;
    for (double& v : nq) v = -v;
    const auto u = qp_admm({pm, q, Mat(0, 6), {}, {}});
    REQUIRE(u.status == QpStatus::Solved);
    const Vec want = cholesky_solve(*cholesky(pm), nq);
    for (std::size_t i = 0; i < want.size(); ++i) CHECK(qc::test::close(u.x[i], want[i], 1e-6, 1e-6));

    Mat loose(2, 2);  // a fully free row (-inf, inf) next to a binding one
    loose(0, 0) = 1;
    loose(1, 1) = 1;
    const auto f = qp_admm({Mat::identity(2), {-3.0, -3.0}, loose, {-kInf, -kInf}, {1.0, kInf}});
    REQUIRE(f.status == QpStatus::Solved);
    CHECK(qc::test::close(f.x[0], 1.0, 1e-6));
    CHECK(qc::test::close(f.x[1], 3.0, 1e-6));
}

TEST_CASE("active set: equalities first, redundant equality, order of multipliers") {
    // min 1/2|x|^2 s.t. x1 + x2 = 2 (twice, redundant), x1 >= 1.5. Optimum (1.5, 0.5).
    Mat ce(2, 2);
    ce(0, 0) = ce(0, 1) = ce(1, 0) = ce(1, 1) = 1;
    Mat ci(1, 2);
    ci(0, 0) = 1;
    const auto r = qp_active_set(Mat::identity(2), {0, 0}, ce, {2.0, 2.0}, ci, {1.5});
    REQUIRE(r.status == QpStatus::Solved);
    CHECK(qc::test::close(r.x[0], 1.5, 1e-12));
    CHECK(qc::test::close(r.x[1], 0.5, 1e-12));
    REQUIRE(r.y.size() == 3);  // [CE rows, CI rows]
    CHECK(r.y[2] >= 0);        // the inequality multiplier is nonnegative
    CHECK(r.dual_res <= 1e-12);
    // Gx + g = CE'y_e + CI'y_i: (1.5, 0.5) = (ye0+ye1, ye0+ye1) + (yi, 0) => ye0+ye1 = 0.5, yi = 1
    CHECK(qc::test::close(r.y[0] + r.y[1], 0.5, 1e-12));
    CHECK(qc::test::close(r.y[2], 1.0, 1e-12));
    // an inequality that is slack at the unconstrained minimum is never activated
    Mat slack(1, 2);
    slack(0, 0) = 1;
    const auto s = qp_active_set(Mat::identity(2), {-1.0, -1.0}, Mat(), {}, slack, {-10.0});
    CHECK(qc::test::close(s.x[0], 1.0, 1e-14));
    CHECK(s.y[0] == 0.0);
}

TEST_CASE("simplex projection [H]: v = (0.5, 1.2, -0.3) -> threshold 0.35") {
    // WORKPLAN prints w = (0.85, 0.15, 0); with threshold 0.35 the exact answer is v - 0.35 clipped = (0.15, 0.85, 0).
    const Vec v = {0.5, 1.2, -0.3};
    const Vec w = project_simplex(v);
    CHECK(qc::test::close(w[0], 0.15, 1e-15));
    CHECK(qc::test::close(w[1], 0.85, 1e-15));
    CHECK(w[2] == 0.0);
    CHECK(qc::test::close(v[0] - w[0], 0.35, 1e-15));  // the threshold
    CHECK(qc::test::close(v[1] - w[1], 0.35, 1e-15));
    const Vec inside = project_simplex(Vec{0.2, 0.3, 0.5});  // already on the simplex: fixed point
    CHECK(qc::test::close(inside[0], 0.2, 1e-15));
    CHECK(qc::test::close(inside[2], 0.5, 1e-15));
    const Vec z2 = project_simplex(Vec{5.0, 0.0}, 2.0);  // sum = z
    CHECK(qc::test::close(z2[0], 2.0, 1e-15));
    CHECK(z2[1] == 0.0);
    CHECK_THROWS_AS((void)project_simplex(Vec{}), std::invalid_argument);
    CHECK_THROWS_AS((void)project_simplex(Vec{1.0}, 0.0), std::invalid_argument);
}

TEST_CASE("projection property [H]: sum 1, nonneg, and the closest feasible point") {
    qc::RngStream rng = numtest::stream(7203, 0);
    for (int t = 0; t < 1000; ++t) {
        const int n = 2 + t % 9;
        Vec v = numtest::randn_vec(rng, n);
        for (double& x : v) x *= 2.0;
        const Vec w = project_simplex(v);
        double sum = 0, d2 = 0;
        for (int i = 0; i < n; ++i) {
            sum += w[static_cast<std::size_t>(i)];
            d2 += (v[static_cast<std::size_t>(i)] - w[static_cast<std::size_t>(i)]) * (v[static_cast<std::size_t>(i)] - w[static_cast<std::size_t>(i)]);
            REQUIRE(w[static_cast<std::size_t>(i)] >= 0.0);
        }
        REQUIRE(std::fabs(sum - 1.0) <= 1e-12);
        for (int k = 0; k < 20; ++k) {  // random feasible competitors (Dirichlet-like) are never closer
            Vec c(static_cast<std::size_t>(n));
            double cs = 0;
            for (double& x : c) {
                x = rng.exponential();
                cs += x;
            }
            double dc = 0;
            for (int i = 0; i < n; ++i) {
                const double ci = c[static_cast<std::size_t>(i)] / cs - v[static_cast<std::size_t>(i)];
                dc += ci * ci;
            }
            REQUIRE(d2 <= dc + 1e-12);
        }
    }
}

TEST_CASE("project_box") {
    const Vec v = {-2, 0.5, 9};
    const Vec lo = {-1, 0, 0}, hi = {1, 1, 5};
    const Vec w = project_box(v, lo, hi);
    CHECK(w[0] == -1);
    CHECK(w[1] == 0.5);
    CHECK(w[2] == 5);
    CHECK_THROWS_AS((void)project_box(v, lo, Vec{1, 1}), std::invalid_argument);
    CHECK_THROWS_AS((void)project_box(v, hi, lo), std::invalid_argument);
}
