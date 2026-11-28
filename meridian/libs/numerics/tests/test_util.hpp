// Shared helpers for the numerics tests: seeded random matrices and norms. Test-only.
#pragma once
#include <qc/rng.hpp>

#include <cmath>
#include <vector>

#include "meridian/numerics/linalg.hpp"
#include "meridian/testing/prop.hpp"

namespace numtest {
using meridian::numerics::Mat;
using meridian::numerics::Vec;

// Stream i of a literal seed with the TestData purpose (same convention as meridian::testing::for_all).
inline qc::RngStream stream(std::uint64_t seed, std::uint64_t i) {
    return qc::RngStream(seed, i, meridian::testing::kPropPurposeTestData);
}
inline Mat randn(qc::RngStream& rng, int r, int c) {
    Mat m(r, c);
    for (double& v : m.a) v = rng.normal();
    return m;
}
inline Vec randn_vec(qc::RngStream& rng, int n) {
    Vec v(static_cast<std::size_t>(n));
    for (double& x : v) x = rng.normal();
    return v;
}
// M M' + shift I: symmetric positive definite.
inline Mat spd(qc::RngStream& rng, int n, double shift) {
    const Mat m = randn(rng, n, n);
    Mat a = meridian::numerics::matmul(m, meridian::numerics::transpose(m));
    for (int i = 0; i < n; ++i) a(i, i) += shift;
    return a;
}
inline Mat symmetric(qc::RngStream& rng, int n) {
    Mat a = randn(rng, n, n);
    for (int i = 0; i < n; ++i) {
        for (int j = 0; j < i; ++j) a(i, j) = a(j, i);
    }
    return a;
}
inline double max_abs_diff(const Mat& a, const Mat& b) {
    double m = 0;
    for (std::size_t i = 0; i < a.a.size(); ++i) m = std::fmax(m, std::fabs(a.a[i] - b.a[i]));
    return m;
}
inline double vinf(const Vec& v) {
    double m = 0;
    for (double x : v) m = std::fmax(m, std::fabs(x));
    return m;
}
}  // namespace numtest
