// Seeded strategy-return matrices for the PBO tests.
#pragma once
#include <qc/rng.hpp>

#include "meridian/numerics/linalg.hpp"

namespace evaltest {

// T x N iid N(0,1); column 0 gets an extra drift of `edge` (in sd per period).
inline meridian::numerics::Mat noise_matrix(std::uint64_t seed, int T, int N, double edge = 0.0) {
    meridian::numerics::Mat m(T, N);
    for (int j = 0; j < N; ++j) {
        qc::RngStream rng(seed, static_cast<std::uint64_t>(j), 10);  // 10 = RngPurpose::TestData
        for (int t = 0; t < T; ++t) m(t, j) = rng.normal() + (j == 0 ? edge : 0.0);
    }
    return m;
}

}  // namespace evaltest
