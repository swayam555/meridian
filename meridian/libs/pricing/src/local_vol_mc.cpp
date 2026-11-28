// Local-vol Monte Carlo: deterministic (blocked Philox streams, ordered reduction) and parallel.
#include <algorithm>
#include <cmath>
#include <stdexcept>

#include <qc/parallel.hpp>
#include <qc/rng.hpp>

#include "meridian/pricing/local_vol.hpp"

namespace meridian::pricing {
namespace {
constexpr int kBlock = 1024;
constexpr std::uint16_t kPurposeLv = 16;
constexpr double kVarFloor = 1e-8, kVarCap = 25.0;
}  // namespace

std::vector<McEstimate> local_vol_mc_strip(const TotalVarianceSurface& s, double S, std::span<const double> K, double T,
                                           double r, double q, bool call, int paths, int steps, std::uint64_t seed,
                                           unsigned threads) {
    if (!(S > 0.0) || !(T > 0.0) || paths < 1 || steps < 1 || K.empty()) {
        throw std::invalid_argument("local_vol_mc_strip: need S, T > 0, paths >= 1, steps >= 1 and >= 1 strike");
    }
    const std::size_t nk = K.size();
    const std::int64_t blocks = (paths + kBlock - 1) / kBlock;
    // per block and strike: sum and sum of squares of the undiscounted payoff
    std::vector<double> sum(static_cast<std::size_t>(blocks) * nk, 0.0), sq(sum.size(), 0.0);
    const double dt = T / steps, sdt = std::sqrt(dt), F_T = S * std::exp((r - q) * T);
    qc::parallel_blocks(blocks, std::max(1u, threads), [&](std::int64_t b) {
        qc::RngStream rng(seed, static_cast<std::uint64_t>(b), kPurposeLv);
        const int n = static_cast<int>(std::min<std::int64_t>(kBlock, paths - b * kBlock));
        double* bs = &sum[static_cast<std::size_t>(b) * nk];
        double* bq = &sq[static_cast<std::size_t>(b) * nk];
        for (int p = 0; p < n; ++p) {
            double X = 0.0;
            for (int i = 0; i < steps; ++i) {
                double v = dupire_local_var(s, X, (i + 0.5) * dt);
                v = std::isnan(v) ? kVarFloor : std::clamp(v, kVarFloor, kVarCap);
                X += -0.5 * v * dt + std::sqrt(v) * sdt * rng.normal();
            }
            const double ST = F_T * std::exp(X);
            for (std::size_t j = 0; j < nk; ++j) {
                const double pay = call ? std::max(ST - K[j], 0.0) : std::max(K[j] - ST, 0.0);
                bs[j] += pay;
                bq[j] += pay * pay;
            }
        }
    });
    const double disc = std::exp(-r * T), N = paths;
    std::vector<McEstimate> out(nk);
    for (std::size_t j = 0; j < nk; ++j) {
        double a = 0.0, c = 0.0;
        for (std::int64_t b = 0; b < blocks; ++b) {  // fixed order: independent of the thread count
            a += sum[static_cast<std::size_t>(b) * nk + j];
            c += sq[static_cast<std::size_t>(b) * nk + j];
        }
        const double mean = a / N, var = std::max(0.0, (c / N - mean * mean) * N / std::max(1.0, N - 1.0));
        out[j] = {disc * mean, disc * std::sqrt(var / N)};
    }
    return out;
}

double local_vol_mc_price(const TotalVarianceSurface& s, double S, double K, double T, double r, double q, bool call,
                          int paths, int steps, std::uint64_t seed, unsigned threads, double* se) {
    const auto r1 = local_vol_mc_strip(s, S, std::span<const double>(&K, 1), T, r, q, call, paths, steps, seed, threads);
    if (se) *se = r1[0].se;
    return r1[0].price;
}

}  // namespace meridian::pricing
