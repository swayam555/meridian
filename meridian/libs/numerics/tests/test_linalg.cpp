// Cholesky, LDLT, QR, lstsq, inverse_spd, basic products. Oracles: reconstruction and backward-stability bounds [H].
#include <qc/test.hpp>

#include <cmath>

#include "meridian/numerics/linalg.hpp"
#include "test_util.hpp"

using namespace meridian::numerics;
using numtest::randn;
using numtest::randn_vec;
using numtest::spd;
using numtest::vinf;

TEST_CASE("basic products, norms and shape errors") {
    Mat a(2, 3), b(3, 2);
    const double av[6] = {1, 2, 3, 4, 5, 6}, bv[6] = {7, 8, 9, 10, 11, 12};
    std::copy(av, av + 6, a.a.begin());
    std::copy(bv, bv + 6, b.a.begin());
    const Mat c = matmul(a, b);  // exact small-integer products
    CHECK(c(0, 0) == 58);
    CHECK(c(0, 1) == 64);
    CHECK(c(1, 0) == 139);
    CHECK(c(1, 1) == 154);
    const Mat t = transpose(a);
    CHECK(t.rows == 3);
    CHECK(t(2, 1) == 6);
    const Vec x = {1, 0, -1};
    const Vec y = matvec(a, x);
    CHECK(y[0] == -2);
    CHECK(y[1] == -2);
    CHECK(dot(x, x) == 2);
    CHECK(qc::test::close(norm2(Vec{3, 4}), 5.0, 1e-15));
    CHECK(qc::test::close(norm2(Vec{3e200, 4e200}), 5e200, 0, 1e-15));  // no overflow in the scaled norm
    CHECK(norm_inf(Vec{1, -7, 3}) == 7);
    CHECK(mat_norm_inf(a) == 15);
    CHECK_THROWS_AS((void)matmul(a, a), std::invalid_argument);
    CHECK_THROWS_AS((void)matvec(a, Vec{1, 2}), std::invalid_argument);
    CHECK_THROWS_AS((void)dot(Vec{1}, Vec{1, 2}), std::invalid_argument);
}

TEST_CASE("cholesky: reconstruction and solve on random SPD 1..60 [H]") {
    // The 1e-12 reconstruction bound is the plan's; Cholesky is backward stable with error ~ n eps ||A||.
    const bool ok = meridian::testing::for_all<Mat>(
        "cholesky_spd", 7001, 60, 60,
        [](qc::RngStream& rng, int n) { return spd(rng, n, 1.0); },
        [](const Mat& a, std::string& why) {
            const auto l = cholesky(a);
            if (!l) {
                why = "not SPD";
                return false;
            }
            const Mat rec = matmul(*l, transpose(*l));
            const double an = mat_norm_inf(a);
            if (numtest::max_abs_diff(rec, a) > 1e-12 * an) {
                why = "reconstruction";
                return false;
            }
            qc::RngStream r2 = numtest::stream(7002, static_cast<std::uint64_t>(a.rows));
            const Vec b = randn_vec(r2, a.rows);
            const Vec x = cholesky_solve(*l, b);
            Vec res = matvec(a, x);
            for (std::size_t i = 0; i < res.size(); ++i) res[i] -= b[i];
            // normwise backward error: ||b - Ax|| <= 1e-11 (||A|| ||x|| + ||b||)
            if (vinf(res) > 1e-11 * (an * vinf(x) + vinf(b))) {
                why = "solve residual";
                return false;
            }
            return true;
        },
        [](const Mat& a) { return "n=" + std::to_string(a.rows); });
    CHECK(ok);
}

TEST_CASE("cholesky rejects non-SPD input") {
    Mat a(2, 2);
    a(0, 0) = 1;
    a(0, 1) = a(1, 0) = 2;
    a(1, 1) = 1;  // indefinite
    CHECK_FALSE(cholesky(a).has_value());
    CHECK_FALSE(cholesky(Mat(2, 3)).has_value());
    Mat z(2, 2);  // singular PSD
    CHECK_FALSE(cholesky(z).has_value());
    CHECK_THROWS_AS((void)inverse_spd(a), std::invalid_argument);
}

TEST_CASE("ldlt: SPD and quasi-definite KKT matrices, reconstruction and solve [H]") {
    const bool ok = meridian::testing::for_all<Mat>(
        "ldlt_kkt", 7003, 50, 40,
        [](qc::RngStream& rng, int n) {
            // [H + I, B'; B, -D] with H PSD and D > 0: the quasi-definite shape used by the ADMM solver
            const int p = 1 + n / 2, m = n - p + 1;
            const Mat h = spd(rng, p, 1.0), b = randn(rng, m, p);
            Mat k(p + m, p + m);
            for (int i = 0; i < p; ++i) {
                for (int j = 0; j < p; ++j) k(i, j) = h(i, j);
            }
            for (int i = 0; i < m; ++i) {
                for (int j = 0; j < p; ++j) k(p + i, j) = k(j, p + i) = b(i, j);
                k(p + i, p + i) = -(0.01 + rng.uniform());
            }
            return k;
        },
        [](const Mat& a, std::string& why) {
            const Ldlt f = ldlt(a);
            if (!f.ok) {
                why = "not ok";
                return false;
            }
            const int n = a.rows;
            Mat ld(n, n);  // L D L'
            for (int i = 0; i < n; ++i) {
                for (int j = 0; j < n; ++j) {
                    double s = 0;
                    for (int k = 0; k <= std::min(i, j); ++k) s += f.L(i, k) * f.d[static_cast<std::size_t>(k)] * f.L(j, k);
                    ld(i, j) = s;
                }
            }
            Mat pap(n, n);
            for (int i = 0; i < n; ++i) {
                for (int j = 0; j < n; ++j) pap(i, j) = a(f.perm[static_cast<std::size_t>(i)], f.perm[static_cast<std::size_t>(j)]);
            }
            const double an = mat_norm_inf(a);
            if (numtest::max_abs_diff(ld, pap) > 1e-12 * an) {
                why = "P A P' != L D L'";
                return false;
            }
            qc::RngStream r2 = numtest::stream(7004, static_cast<std::uint64_t>(n));
            const Vec b = randn_vec(r2, n);
            const Vec x = ldlt_solve(f, b);
            Vec res = matvec(a, x);
            for (std::size_t i = 0; i < res.size(); ++i) res[i] -= b[i];
            if (vinf(res) > 1e-10 * (an * vinf(x) + vinf(b))) {
                why = "solve residual";
                return false;
            }
            return true;
        },
        [](const Mat& a) { return "n=" + std::to_string(a.rows); });
    CHECK(ok);
}

TEST_CASE("ldlt on SPD agrees with cholesky_solve; singular reported") {
    qc::RngStream rng = numtest::stream(7005, 0);
    const Mat a = spd(rng, 12, 1.0);
    const Vec b = randn_vec(rng, 12);
    const Vec x1 = ldlt_solve(ldlt(a), b), x2 = cholesky_solve(*cholesky(a), b);
    for (std::size_t i = 0; i < x1.size(); ++i) CHECK(qc::test::close(x1[i], x2[i], 1e-11, 1e-11));
    const Mat zero(3, 3);
    CHECK_FALSE(ldlt(zero).ok);
}

TEST_CASE("inverse_spd: A inv(A) = I and exact symmetry") {
    for (int n = 1; n <= 40; n += 3) {
        qc::RngStream rng = numtest::stream(7006, static_cast<std::uint64_t>(n));
        const Mat a = spd(rng, n, static_cast<double>(n));  // cond <= ~ 5, so the 1e-12 bound is far from tight
        const Mat inv = inverse_spd(a);
        CHECK(numtest::max_abs_diff(matmul(a, inv), Mat::identity(n)) <= 1e-12);
        bool sym = true;
        for (int i = 0; i < n; ++i) {
            for (int j = 0; j < i; ++j) sym = sym && inv(i, j) == inv(j, i);
        }
        CHECK(sym);
    }
}

TEST_CASE("qr_householder and lstsq on random tall matrices [H]") {
    const bool ok = meridian::testing::for_all<Mat>(
        "qr", 7007, 40, 40,
        [](qc::RngStream& rng, int n) { return randn(rng, n + static_cast<int>(rng.uniform_int(0, 10)), n); },
        [](const Mat& a, std::string& why) {
            const Qr f = qr_householder(a);
            const double an = mat_norm_inf(a);
            if (numtest::max_abs_diff(matmul(f.Q, f.R), a) > 1e-12 * an) {
                why = "QR != A";
                return false;
            }
            if (numtest::max_abs_diff(matmul(transpose(f.Q), f.Q), Mat::identity(a.rows)) > 1e-12) {
                why = "Q'Q != I";
                return false;
            }
            for (int i = 0; i < f.R.rows; ++i) {
                for (int j = 0; j < std::min(i, f.R.cols); ++j) {
                    if (f.R(i, j) != 0.0) {
                        why = "R not upper trapezoidal";
                        return false;
                    }
                }
            }
            // consistent system: lstsq recovers x0 (the conditioning of a Gaussian tall matrix is modest)
            qc::RngStream r2 = numtest::stream(7008, static_cast<std::uint64_t>(a.rows * 100 + a.cols));
            const Vec x0 = randn_vec(r2, a.cols);
            const Vec b = matvec(a, x0);
            const Vec x = lstsq(a, b);
            for (std::size_t i = 0; i < x.size(); ++i) {
                if (std::fabs(x[i] - x0[i]) > 1e-8 * (1.0 + std::fabs(x0[i]))) {
                    why = "lstsq consistent";
                    return false;
                }
            }
            // inconsistent system: the residual is orthogonal to the column space (normal equations hold)
            Vec b2 = b;
            for (double& v : b2) v += r2.normal();
            const Vec x2 = lstsq(a, b2);
            Vec r = matvec(a, x2);
            for (std::size_t i = 0; i < r.size(); ++i) r[i] = b2[i] - r[i];
            const Vec g = matvec(transpose(a), r);
            if (vinf(g) > 1e-10 * (an * vinf(r) + 1.0)) {
                why = "normal equations";
                return false;
            }
            return true;
        },
        [](const Mat& a) { return std::to_string(a.rows) + "x" + std::to_string(a.cols); });
    CHECK(ok);
}

TEST_CASE("lstsq input validation") {
    CHECK_THROWS_AS((void)lstsq(Mat(2, 3), Vec{1, 2}), std::invalid_argument);   // underdetermined
    CHECK_THROWS_AS((void)lstsq(Mat(3, 2), Vec{1, 2}), std::invalid_argument);   // size mismatch
    CHECK_THROWS_AS((void)lstsq(Mat(3, 2), Vec{1, 2, 3}), std::invalid_argument);  // zero matrix is rank deficient
}
