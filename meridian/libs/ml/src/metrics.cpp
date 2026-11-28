#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <vector>

#include "meridian/ml/metrics.hpp"

namespace meridian::ml {
namespace {
void need(std::size_t a, std::size_t b) {
    if (a != b || a == 0) throw std::invalid_argument("metrics: size mismatch or empty input");
}
}  // namespace

double auc(std::span<const double> score, std::span<const double> y01) {
    need(score.size(), y01.size());
    const std::size_t n = score.size();
    std::vector<std::size_t> ord(n);
    std::iota(ord.begin(), ord.end(), std::size_t{0});
    std::stable_sort(ord.begin(), ord.end(), [&](std::size_t a, std::size_t b) { return score[a] < score[b]; });
    double rank_sum_pos = 0.0, n1 = 0.0;
    for (std::size_t i = 0; i < n;) {
        std::size_t j = i;
        while (j < n && score[ord[j]] == score[ord[i]]) ++j;
        const double mid = 0.5 * (static_cast<double>(i + 1) + static_cast<double>(j));  // midrank, 1-based
        for (std::size_t k = i; k < j; ++k)
            if (y01[ord[k]] > 0.5) {
                rank_sum_pos += mid;
                n1 += 1.0;
            }
        i = j;
    }
    const double n0 = static_cast<double>(n) - n1;
    if (n1 == 0.0 || n0 == 0.0) return std::numeric_limits<double>::quiet_NaN();
    return (rank_sum_pos - n1 * (n1 + 1.0) / 2.0) / (n1 * n0);
}

double logloss(std::span<const double> p, std::span<const double> y01) {
    need(p.size(), y01.size());
    double s = 0.0;
    for (std::size_t i = 0; i < p.size(); ++i) {
        const double q = std::clamp(p[i], 1e-15, 1.0 - 1e-15);
        s -= y01[i] > 0.5 ? std::log(q) : std::log1p(-q);
    }
    return s / static_cast<double>(p.size());
}

double accuracy(std::span<const double> p, std::span<const double> y01, double thr) {
    need(p.size(), y01.size());
    std::size_t ok = 0;
    for (std::size_t i = 0; i < p.size(); ++i) ok += ((p[i] >= thr) == (y01[i] > 0.5)) ? 1 : 0;
    return static_cast<double>(ok) / static_cast<double>(p.size());
}

double r2(std::span<const double> yhat, std::span<const double> y) {
    need(yhat.size(), y.size());
    double m = 0.0;
    for (const double v : y) m += v;
    m /= static_cast<double>(y.size());
    double sse = 0.0, sst = 0.0;
    for (std::size_t i = 0; i < y.size(); ++i) {
        sse += (y[i] - yhat[i]) * (y[i] - yhat[i]);
        sst += (y[i] - m) * (y[i] - m);
    }
    return sst > 0.0 ? 1.0 - sse / sst : std::numeric_limits<double>::quiet_NaN();
}

}  // namespace meridian::ml
