// Internal: Longstaff-Schwartz engine shared by the put and the max-call. Deterministic for every thread count:
// paths are drawn in fixed blocks (one Philox stream per block) and every reduction runs in block order.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

#include <qc/parallel.hpp>
#include <qc/rng.hpp>

#include "meridian/pricing/lsm.hpp"

namespace meridian::pricing::detail {

inline constexpr int kLsmBlock = 1024;  // paths per block (even: antithetic pairs never straddle blocks)
inline constexpr int kLsmMaxBasis = 8;
inline constexpr std::uint16_t kPurposeLsmFit = 17, kPurposeLsmPrice = 18;

// Streaming least squares by Givens rotations: keeps R (upper triangular) and Q'y. No normal equations.
struct GivensLs {
    std::array<std::array<double, kLsmMaxBasis>, kLsmMaxBasis> R{};
    std::array<double, kLsmMaxBasis> z{};
    std::int64_t rows = 0;

    void add(std::array<double, kLsmMaxBasis> x, double y, int p) {
        for (int i = 0; i < p; ++i) {
            if (x[i] == 0.0) continue;
            const double h = std::sqrt(R[i][i] * R[i][i] + x[i] * x[i]);
            const double c = R[i][i] / h, s = x[i] / h;
            R[i][i] = h;
            for (int j = i + 1; j < p; ++j) {
                const double a = R[i][j], b = x[j];
                R[i][j] = c * a + s * b;
                x[j] = c * b - s * a;
            }
            const double a = z[i];
            z[i] = c * a + s * y;
            y = c * y - s * a;
        }
        ++rows;
    }
    void merge(const GivensLs& o, int p) {
        const std::int64_t total = rows + o.rows;
        for (int i = 0; i < p; ++i) {
            if (o.rows > 0) add(o.R[i], o.z[i], p);
        }
        rows = total;
    }
    // Back substitution; directions with a negligible pivot get coefficient 0.
    [[nodiscard]] std::array<double, kLsmMaxBasis> solve(int p) const {
        double big = 0.0;
        for (int i = 0; i < p; ++i) big = std::max(big, std::fabs(R[i][i]));
        std::array<double, kLsmMaxBasis> beta{};
        for (int i = p - 1; i >= 0; --i) {
            double s = z[i];
            for (int j = i + 1; j < p; ++j) s -= R[i][j] * beta[j];
            beta[i] = std::fabs(R[i][i]) > 1e-12 * big ? s / R[i][i] : 0.0;
        }
        return beta;
    }
};

// A Bermudan problem under correlated GBM with up to 2 assets.
struct LsmProblem {
    int assets = 1;
    std::array<double, 2> S0{};
    double K = 1.0, drift = 0.0, vol = 0.0, corr = 0.0;  // drift and vol of ln S over ONE exercise interval
    double disc = 1.0;                                            // discount factor over one exercise interval
    int dates = 1, p = 4;                                         // exercise dates, basis size
    double (*payoff)(const double* s, double K) = nullptr;
    void (*basis)(const double* s, double K, int p, std::array<double, kLsmMaxBasis>& x) = nullptr;
};

// Runs the regression pass and (optionally) the independent pricing pass; returns the time-0 value of continuing.
[[nodiscard]] McPrice lsm_run(const LsmProblem& pb, const LsmConfig& cfg);
void lsm_check(const LsmConfig& cfg);

}  // namespace meridian::pricing::detail
