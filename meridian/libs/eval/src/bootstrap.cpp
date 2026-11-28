#include "meridian/eval/bootstrap.hpp"

#include <qc/parallel.hpp>
#include <qc/rng.hpp>

#include <cmath>
#include <cstddef>
#include <stdexcept>

namespace meridian::eval {
namespace {
constexpr std::uint16_t kPurposeBootstrap = 6;  // core::RngPurpose::Bootstrap (eval may not depend on core)
}

std::vector<double> stationary_bootstrap_means(std::span<const double> x, double mean_block, int reps,
                                               std::uint64_t seed, unsigned threads) {
    if (x.empty()) throw std::invalid_argument("stationary_bootstrap_means: empty sample");
    if (!(mean_block >= 1.0) || !std::isfinite(mean_block)) {
        throw std::invalid_argument("stationary_bootstrap_means: mean_block must be >= 1");
    }
    if (reps < 0) throw std::invalid_argument("stationary_bootstrap_means: reps < 0");
    const std::size_t n = x.size();
    const auto last = static_cast<std::int64_t>(n) - 1;
    const double jump = 1.0 / mean_block;
    std::vector<double> out(static_cast<std::size_t>(reps), 0.0);
    qc::parallel_blocks(reps, threads, [&](std::int64_t r) {
        qc::RngStream rng(seed, static_cast<std::uint64_t>(r), kPurposeBootstrap);
        auto i = static_cast<std::size_t>(rng.uniform_int(0, last));
        double sum = x[i];
        for (std::size_t t = 1; t < n; ++t) {
            if (rng.uniform() < jump) {
                i = static_cast<std::size_t>(rng.uniform_int(0, last));
            } else {
                i = i + 1 == n ? 0 : i + 1;
            }
            sum += x[i];
        }
        out[static_cast<std::size_t>(r)] = sum / static_cast<double>(n);
    });
    return out;
}

}  // namespace meridian::eval
