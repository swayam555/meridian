// Ridge regression against OLS by QR and against an independent closed form.
#include <qc/rng.hpp>
#include <qc/test.hpp>

#include <cmath>
#include <stdexcept>

#include "meridian/ml/linear.hpp"

using namespace meridian::ml;
namespace num = meridian::numerics;

namespace {
struct Data { Mat X; Vec y; };
Data make(int n, int p, std::uint64_t seed, double noise = 0.3) {
    qc::RngStream rng(seed, 0, 10);
    Data d{Mat(n, p), Vec(static_cast<std::size_t>(n))};
    for (int i = 0; i < n; ++i) {
        double t = 1.5;  // true intercept
        for (int j = 0; j < p; ++j) {
            d.X(i, j) = rng.normal() + 0.5 * j;  // non-zero column means
            t += (j + 1) * 0.4 * d.X(i, j) * (j % 2 ? -1 : 1);
        }
        d.y[static_cast<std::size_t>(i)] = t + noise * rng.normal();
    }
    return d;
}
}  // namespace

TEST_CASE("ridge lambda=0 equals OLS by Householder QR") {
    const Data d = make(200, 5, 11);
    const LinearModel m = ridge(d.X, d.y, 0.0);
    Mat A(200, 6);
    for (int i = 0; i < 200; ++i) {
        A(i, 0) = 1.0;
        for (int j = 0; j < 5; ++j) A(i, j + 1) = d.X(i, j);
    }
    const Vec beta = num::lstsq(A, d.y);
    // abs 1e-10: both are well-conditioned (cond ~ 10) double solves; normal equations lose about cond^2 * 1e-16.
    CHECK(qc::test::close(m.b, beta[0], 1e-10));
    for (int j = 0; j < 5; ++j) CHECK(qc::test::close(m.w[static_cast<std::size_t>(j)], beta[static_cast<std::size_t>(j + 1)], 1e-10));
}

TEST_CASE("ridge equals (X'X + lambda I)^-1 X'y on centred data") {
    const Data d = make(150, 4, 12);
    const double lam = 7.5;
    // Independent route: explicit centring, explicit inverse, matvec.
    Vec xm(4, 0.0);
    double ym = 0.0;
    for (int i = 0; i < 150; ++i) {
        ym += d.y[static_cast<std::size_t>(i)] / 150;
        for (int j = 0; j < 4; ++j) xm[static_cast<std::size_t>(j)] += d.X(i, j) / 150;
    }
    Mat Xc(150, 4);
    Vec yc(150);
    for (int i = 0; i < 150; ++i) {
        yc[static_cast<std::size_t>(i)] = d.y[static_cast<std::size_t>(i)] - ym;
        for (int j = 0; j < 4; ++j) Xc(i, j) = d.X(i, j) - xm[static_cast<std::size_t>(j)];
    }
    Mat A = num::matmul(num::transpose(Xc), Xc);
    for (int j = 0; j < 4; ++j) A(j, j) += lam;
    const Vec w = num::matvec(num::inverse_spd(A), num::matvec(num::transpose(Xc), yc));
    const LinearModel m = ridge(d.X, d.y, lam);
    // abs 1e-10: same linear system solved by Cholesky vs explicit inverse, cond(A) < 1e3.
    for (int j = 0; j < 4; ++j) CHECK(qc::test::close(m.w[static_cast<std::size_t>(j)], w[static_cast<std::size_t>(j)], 1e-10));
    CHECK(qc::test::close(m.b, ym - num::dot(xm, w), 1e-10));
}

TEST_CASE("the intercept is not penalised: shifting y shifts only b; lambda -> inf gives mean(y)") {
    const Data d = make(100, 3, 13);
    Vec y2 = d.y;
    for (double& v : y2) v += 1000.0;
    const LinearModel a = ridge(d.X, d.y, 5.0), b = ridge(d.X, y2, 5.0);
    for (int j = 0; j < 3; ++j) CHECK(qc::test::close(a.w[static_cast<std::size_t>(j)], b.w[static_cast<std::size_t>(j)], 1e-9));
    CHECK(qc::test::close(b.b - a.b, 1000.0, 1e-8));
    const LinearModel huge = ridge(d.X, d.y, 1e15);
    double ym = 0;
    for (double v : d.y) ym += v / 100;
    CHECK(qc::test::close(huge.b, ym, 1e-6));
    const Vec pred = a.predict(d.X);
    CHECK(pred.size() == 100);
}

TEST_CASE("ridge input validation") {
    const Data d = make(10, 3, 14);
    CHECK_THROWS_AS((void)ridge(d.X, Vec(5), 1.0), std::invalid_argument);
    CHECK_THROWS_AS((void)ridge(d.X, d.y, -1.0), std::invalid_argument);
    Mat dup(10, 2);  // identical columns: singular at lambda = 0
    for (int i = 0; i < 10; ++i) dup(i, 0) = dup(i, 1) = i * 0.5;
    CHECK_THROWS_AS((void)ridge(dup, d.y, 0.0), std::invalid_argument);
    CHECK_NOTHROW((void)ridge(dup, d.y, 1e-3));
}

TEST_CASE("Standardizer: zero mean, unit population sd, constant column safe") {
    Mat X(4, 2);
    const double c0[] = {1, 2, 3, 6}, c1[] = {5, 5, 5, 5};
    for (int i = 0; i < 4; ++i) { X(i, 0) = c0[i]; X(i, 1) = c1[i]; }
    Standardizer s;
    s.fit(X);
    const Mat Z = s.transform(X);
    double m = 0, v = 0;
    for (int i = 0; i < 4; ++i) m += Z(i, 0) / 4;
    for (int i = 0; i < 4; ++i) v += (Z(i, 0) - m) * (Z(i, 0) - m) / 4;
    CHECK(qc::test::close(m, 0.0, 1e-15));
    CHECK(qc::test::close(v, 1.0, 1e-14));
    CHECK(s.sd[1] == 1.0);
    for (int i = 0; i < 4; ++i) CHECK(Z(i, 1) == 0.0);
    Mat bad(2, 3);
    CHECK_THROWS_AS((void)s.transform(bad), std::invalid_argument);
}
