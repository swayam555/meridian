#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <vector>

#include <qc/parallel.hpp>
#include <qc/rng.hpp>

#include "meridian/numerics/linalg.hpp"
#include "meridian/risk/var.hpp"

namespace meridian::risk {
namespace {
constexpr std::uint16_t kPurposeMonteCarlo = 5;  // core::RngPurpose::MonteCarlo (risk may not depend on core)
constexpr std::int64_t kBlock = 1024;
}  // namespace

VarEs monte_carlo(const numerics::Vec& w, const numerics::Vec& mu, const numerics::Mat& cov, double c, int paths,
                  std::uint64_t seed, unsigned threads) {
    const int p = static_cast<int>(w.size());
    if (p == 0 || mu.size() != w.size() || cov.rows != p || cov.cols != p) {
        throw std::invalid_argument("monte_carlo: shape mismatch");
    }
    if (paths < 2) throw std::invalid_argument("monte_carlo: need at least 2 paths");
    const auto L = numerics::cholesky(cov);
    if (!L) throw std::invalid_argument("monte_carlo: covariance is not SPD");
    // w'X = w'mu + (L'w)' z, so each path costs p normals and one dot product.
    numerics::Vec a(w.size(), 0.0);
    for (int i = 0; i < p; ++i) {
        for (int j = 0; j <= i; ++j) a[static_cast<std::size_t>(j)] += (*L)(i, j) * w[static_cast<std::size_t>(i)];
    }
    const double m = numerics::dot(w, mu);
    std::vector<double> pnl(static_cast<std::size_t>(paths));
    const std::int64_t blocks = (paths + kBlock - 1) / kBlock;
    qc::parallel_blocks(blocks, std::max(1u, threads), [&](std::int64_t b) {
        qc::RngStream rng(seed, static_cast<std::uint64_t>(b), kPurposeMonteCarlo);
        const std::int64_t lo = b * kBlock, hi = std::min<std::int64_t>(paths, lo + kBlock);
        for (std::int64_t i = lo; i < hi; ++i) {
            double s = m;
            for (int j = 0; j < p; ++j) s += a[static_cast<std::size_t>(j)] * rng.normal();
            pnl[static_cast<std::size_t>(i)] = s;
        }
    });
    return historical(pnl, c);
}

}  // namespace meridian::risk
