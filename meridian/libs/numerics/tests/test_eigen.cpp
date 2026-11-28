// Jacobi symmetric eigendecomposition and expm_sym. Oracles [H]: residual/orthogonality bounds, exact diagonal input,
// closed forms for 2x2.
#include <qc/test.hpp>

#include <algorithm>
#include <cmath>

#include "meridian/numerics/eigen.hpp"
#include "test_util.hpp"

using namespace meridian::numerics;

TEST_CASE("sym_eigen: random symmetric 1..50 [H]") {
    const bool ok = meridian::testing::for_all<Mat>(
        "sym_eigen", 7101, 50, 50, [](qc::RngStream& rng, int n) { return numtest::symmetric(rng, n); },
        [](const Mat& a, std::string& why) {
            const SymEig e = sym_eigen(a);
            const int n = a.rows;
            const double an = mat_norm_inf(a);
            const Mat av = matmul(a, e.vectors);
            Mat vl(n, n);
            for (int i = 0; i < n; ++i) {
                for (int j = 0; j < n; ++j) vl(i, j) = e.vectors(i, j) * e.values[static_cast<std::size_t>(j)];
            }
            if (numtest::max_abs_diff(av, vl) > 1e-11 * an) {  // residual bound from the plan
                why = "AV != V Lambda";
                return false;
            }
            if (numtest::max_abs_diff(matmul(transpose(e.vectors), e.vectors), Mat::identity(n)) > 1e-12) {
                why = "V'V != I";
                return false;
            }
            if (!std::is_sorted(e.values.begin(), e.values.end())) {
                why = "not ascending";
                return false;
            }
            for (int c = 0; c < n; ++c) {  // sign convention: first component above 1e-10 is positive
                for (int r = 0; r < n; ++r) {
                    if (std::fabs(e.vectors(r, c)) > 1e-10) {
                        if (e.vectors(r, c) < 0) {
                            why = "sign convention";
                            return false;
                        }
                        break;
                    }
                }
            }
            double tr = 0, sum = 0;
            for (int i = 0; i < n; ++i) tr += a(i, i);
            for (double v : e.values) sum += v;
            if (std::fabs(tr - sum) > 1e-11 * an) {
                why = "trace";
                return false;
            }
            return true;
        },
        [](const Mat& a) { return "n=" + std::to_string(a.rows); });
    CHECK(ok);
}

TEST_CASE("sym_eigen: diag(3,1,2) gives exactly (1,2,3)") {
    Mat a(3, 3);
    a(0, 0) = 3;
    a(1, 1) = 1;
    a(2, 2) = 2;
    const SymEig e = sym_eigen(a);
    CHECK(e.values[0] == 1.0);
    CHECK(e.values[1] == 2.0);
    CHECK(e.values[2] == 3.0);
    CHECK(e.sweeps == 0);
    CHECK(e.vectors(1, 0) == 1.0);  // eigenvector of 1 is e_2
    CHECK(e.vectors(2, 1) == 1.0);
    CHECK(e.vectors(0, 2) == 1.0);
}

TEST_CASE("sym_eigen: closed forms and degenerate spectra") {
    Mat a(2, 2);  // [[2,1],[1,2]]: eigenvalues 1, 3 with eigenvectors (1,-1)/sqrt2, (1,1)/sqrt2
    a(0, 0) = a(1, 1) = 2;
    a(0, 1) = a(1, 0) = 1;
    const SymEig e = sym_eigen(a);
    CHECK(qc::test::close(e.values[0], 1.0, 1e-15));
    CHECK(qc::test::close(e.values[1], 3.0, 1e-15));
    CHECK(qc::test::close(e.vectors(0, 1), std::sqrt(0.5), 1e-15));
    CHECK(qc::test::close(e.vectors(1, 1), std::sqrt(0.5), 1e-15));
    CHECK(qc::test::close(e.vectors(0, 0), std::sqrt(0.5), 1e-15));
    CHECK(qc::test::close(e.vectors(1, 0), -std::sqrt(0.5), 1e-15));
    const SymEig id = sym_eigen(Mat::identity(5));  // repeated eigenvalue
    for (double v : id.values) CHECK(v == 1.0);
    CHECK(sym_eigen(Mat(0, 0)).values.empty());
    CHECK_THROWS_AS((void)sym_eigen(Mat(2, 3)), std::invalid_argument);
    Mat bad(2, 2);
    bad(0, 0) = std::nan("");
    CHECK_THROWS_AS((void)sym_eigen(bad), std::invalid_argument);
}

TEST_CASE("sym_eigen: Hilbert-like graded matrix keeps relative residual") {
    const int n = 8;
    Mat h(n, n);
    for (int i = 0; i < n; ++i) {
        for (int j = 0; j < n; ++j) h(i, j) = 1.0 / (i + j + 1.0);
    }
    const SymEig e = sym_eigen(h);
    Mat vl(n, n);
    for (int i = 0; i < n; ++i) {
        for (int j = 0; j < n; ++j) vl(i, j) = e.vectors(i, j) * e.values[static_cast<std::size_t>(j)];
    }
    CHECK(numtest::max_abs_diff(matmul(h, e.vectors), vl) <= 1e-11 * mat_norm_inf(h));
    CHECK(e.values.front() > 0);  // Hilbert matrix is SPD
}

TEST_CASE("expm_sym: closed forms and inverse identity [H]") {
    Mat a(2, 2);
    a(0, 1) = a(1, 0) = 1;  // exp([[0,1],[1,0]]) = [[cosh 1, sinh 1],[sinh 1, cosh 1]]
    const Mat ex = expm_sym(a);
    CHECK(qc::test::close(ex(0, 0), std::cosh(1.0), 1e-14));
    CHECK(qc::test::close(ex(0, 1), std::sinh(1.0), 1e-14));
    CHECK(qc::test::close(ex(1, 0), std::sinh(1.0), 1e-14));
    CHECK(qc::test::close(ex(1, 1), std::cosh(1.0), 1e-14));
    const Mat z = expm_sym(Mat(4, 4));
    CHECK(numtest::max_abs_diff(z, Mat::identity(4)) == 0.0);
    for (int n : {3, 10, 25}) {
        qc::RngStream rng = numtest::stream(7102, static_cast<std::uint64_t>(n));
        Mat s = numtest::symmetric(rng, n);
        for (double& v : s.a) v *= 0.3;
        Mat neg = s;
        for (double& v : neg.a) v = -v;
        // exp(A) exp(-A) = I; the entries stay O(10) so 1e-11 is ~100 eps
        CHECK(numtest::max_abs_diff(matmul(expm_sym(s), expm_sym(neg)), Mat::identity(n)) <= 1e-11);
    }
}
