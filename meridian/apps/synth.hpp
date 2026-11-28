// Synthetic data shared by demo act 9 and the I-6 integration test: GARCH(1,1) returns with unit-variance Student-t4
// innovations, and a one-factor panel of them.
#pragma once
#include <cmath>
#include <cstdint>
#include <vector>

#include "meridian/core/rng_purpose.hpp"
#include "meridian/numerics/linalg.hpp"

namespace meridian::demo {

// t4 has variance 2, so Z / sqrt(chi2_4 / 4) is divided by sqrt(2).
inline double unit_t4(qc::RngStream& r) {
    const double z = r.normal();
    double chi = 0.0;
    for (int i = 0; i < 4; ++i) {
        const double u = r.normal();
        chi += u * u;
    }
    return z / std::sqrt(chi / 4.0) / std::sqrt(2.0);
}

// r_t = sqrt(h_t) e_t, h_{t+1} = omega + alpha r_t^2 + beta h_t, started at the stationary variance.
inline std::vector<double> garch_t4(std::int64_t n, std::uint64_t seed, std::uint64_t stream, double omega = 1e-6,
                                    double alpha = 0.08, double beta = 0.90) {
    auto rng = core::make_stream(seed, stream, core::RngPurpose::TestData);
    std::vector<double> r(static_cast<std::size_t>(n));
    double h = omega / (1.0 - alpha - beta);
    for (double& x : r) {
        x = std::sqrt(h) * unit_t4(rng);
        h = omega + alpha * x * x + beta * h;
    }
    return r;
}

// T x p returns: loading_j * factor + idio_j * own, loadings and idiosyncratic scales rising with j.
inline numerics::Mat factor_panel(int T, int p, std::uint64_t seed) {
    const std::vector<double> f = garch_t4(T, seed, 1000);
    numerics::Mat X(T, p);
    for (int j = 0; j < p; ++j) {
        const std::vector<double> e = garch_t4(T, seed, static_cast<std::uint64_t>(j));
        const double load = 0.4 + 0.8 * j / (p - 1), idio = 0.5 + 1.0 * ((j * 7) % p) / (p - 1);
        for (int t = 0; t < T; ++t)
            X(t, j) = 0.0002 * (1.0 + j % 5) + load * f[static_cast<std::size_t>(t)] + idio * e[static_cast<std::size_t>(t)];
    }
    return X;
}

}  // namespace meridian::demo
