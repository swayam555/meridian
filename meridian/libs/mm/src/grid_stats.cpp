#include "meridian/mm/grid_stats.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

#include <qc/stats.hpp>

#include "meridian/numerics/special.hpp"

namespace meridian::mm {
namespace {
constexpr double kEulerGamma = 0.57721566490153286, kE = 2.71828182845904524;

double sr_of(const std::vector<double>& x, const std::vector<std::size_t>& blocks, std::size_t T, int S) {
    double n = 0, sum = 0, sum2 = 0;
    for (const std::size_t b : blocks) {
        const std::size_t a = T * b / static_cast<std::size_t>(S), e = T * (b + 1) / static_cast<std::size_t>(S);
        for (std::size_t i = a; i < e; ++i) n += 1, sum += x[i], sum2 += x[i] * x[i];
    }
    const double mean = sum / n, var = (sum2 - n * mean * mean) / (n - 1.0);
    // flat series (variance below 1e-14 of the mean square) have Sharpe 0
    return var > 1e-14 * (sum2 / n) ? mean / std::sqrt(var) : 0.0;
}
}  // namespace

SharpeStats sharpe_stats(std::span<const double> r) {
    if (r.size() < 2) throw std::invalid_argument("sharpe_stats: need at least 2 returns");
    const double n = static_cast<double>(r.size());
    double sum = 0, lo = r[0], hi = r[0];
    for (const double v : r) sum += v, lo = std::min(lo, v), hi = std::max(hi, v);
    if (lo == hi) return {0.0, 0.0, 3.0, static_cast<std::int64_t>(r.size())};
    const double mean = sum / n;
    double m2 = 0, m3 = 0, m4 = 0;
    for (const double v : r) {
        const double d = v - mean;
        m2 += d * d, m3 += d * d * d, m4 += d * d * d * d;
    }
    const double sd = std::sqrt(m2 / (n - 1.0));
    m2 /= n, m3 /= n, m4 /= n;
    return {mean / sd, m3 / (m2 * std::sqrt(m2)), m4 / (m2 * m2), static_cast<std::int64_t>(r.size())};
}

double psr(double sr, double sr0, std::int64_t n, double skew, double kurt) {
    if (n < 2) throw std::invalid_argument("psr: n must be at least 2");
    const double v = 1.0 - skew * sr + 0.25 * (kurt - 1.0) * sr * sr;
    if (!(v > 0.0)) return std::numeric_limits<double>::quiet_NaN();
    return qc::norm_cdf((sr - sr0) * std::sqrt(static_cast<double>(n - 1)) / std::sqrt(v));
}

double expected_max_sr(std::int64_t n_trials, double var_sr) {
    if (n_trials < 1 || !(var_sr >= 0.0)) throw std::invalid_argument("expected_max_sr: need n_trials >= 1 and var_sr >= 0");
    if (n_trials == 1) return 0.0;
    const double N = static_cast<double>(n_trials);
    const double z1 = -numerics::norm_inv(1.0 / N), z2 = -numerics::norm_inv(1.0 / (N * kE));
    return std::sqrt(var_sr) * ((1.0 - kEulerGamma) * z1 + kEulerGamma * z2);
}

double dsr(double sr, std::int64_t n, double skew, double kurt, std::int64_t n_trials, double var_sr) {
    return psr(sr, expected_max_sr(n_trials, var_sr), n, skew, kurt);
}

PboOut pbo_cscv(const std::vector<std::vector<double>>& cols, int S) {
    const std::size_t N = cols.size();
    if (S < 2 || S > 16 || S % 2 != 0 || N < 2) throw std::invalid_argument("pbo_cscv: need even 2 <= S <= 16 and >= 2 columns");
    const std::size_t T = cols[0].size();
    for (const auto& c : cols)
        if (c.size() != T) throw std::invalid_argument("pbo_cscv: columns of different length");
    if (T < static_cast<std::size_t>(2 * S)) throw std::invalid_argument("pbo_cscv: need T >= 2 S");
    int splits = 0, le0 = 0, loss = 0;
    std::vector<double> is(N), oos(N);
    for (unsigned mask = 0; mask < (1u << S); ++mask) {
        if (__builtin_popcount(mask) != S / 2) continue;
        std::vector<std::size_t> in, out;
        for (int b = 0; b < S; ++b) ((mask >> b) & 1u ? in : out).push_back(static_cast<std::size_t>(b));
        for (std::size_t j = 0; j < N; ++j) is[j] = sr_of(cols[j], in, T, S), oos[j] = sr_of(cols[j], out, T, S);
        const std::size_t best = static_cast<std::size_t>(std::max_element(is.begin(), is.end()) - is.begin());
        double below = 0, equal = 0;
        for (std::size_t j = 0; j < N; ++j) below += oos[j] < oos[best], equal += oos[j] == oos[best];
        const double rank = below + 0.5 * (equal + 1.0);  // average rank, 1 = worst
        const double w = rank / (static_cast<double>(N) + 1.0);
        le0 += std::log(w / (1.0 - w)) <= 0.0;
        loss += oos[best] < 0.0;
        ++splits;
    }
    return {static_cast<double>(le0) / splits, static_cast<double>(loss) / splits, splits};
}

}  // namespace meridian::mm
