#include "meridian/exec/schedules.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>

namespace meridian::exec {

std::vector<Qty> round_largest_remainder(std::span<const double> target, Qty total) {
    if (total < 0) throw std::invalid_argument("round_largest_remainder: total must be >= 0");
    double sum = 0.0;
    for (double w : target) {
        if (!(w >= 0.0) || !std::isfinite(w)) throw std::invalid_argument("round_largest_remainder: weights must be finite and >= 0");
        sum += w;
    }
    if (target.empty() || !(sum > 0.0)) throw std::invalid_argument("round_largest_remainder: weights sum to zero");
    std::vector<Qty> out(target.size());
    std::vector<double> frac(target.size());
    Qty used = 0;
    for (std::size_t i = 0; i < target.size(); ++i) {
        const double ideal = target[i] / sum * static_cast<double>(total);
        const double fl = std::floor(ideal);
        out[i] = static_cast<Qty>(fl), frac[i] = ideal - fl, used += out[i];
    }
    std::vector<std::size_t> order(target.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return frac[a] > frac[b]; });
    // Floating-point floors can leave `used` off by one or two lots from the true count; fix from the largest
    // remainders upward (or the smallest downward), so the sum is exact.
    Qty left = total - used;
    for (std::size_t k = 0; left > 0; k = (k + 1) % order.size()) ++out[order[k]], --left;
    for (std::size_t k = order.size(); left < 0 && k-- > 0;)
        if (out[order[k]] > 0) --out[order[k]], ++left;
    return out;
}

std::vector<Qty> vwap_slices(Qty X, std::span<const double> volume_profile) { return round_largest_remainder(volume_profile, X); }

std::vector<Qty> twap_slices(Qty X, int slices) {
    if (slices < 1) throw std::invalid_argument("twap_slices: slices must be >= 1");
    const std::vector<double> w(static_cast<std::size_t>(slices), 1.0);
    return round_largest_remainder(w, X);
}

Qty pov_child(const PovConfig& c, Qty observed, Qty remaining) {
    if (!(c.rate > 0.0 && c.rate < 1.0) || c.min_child < 1 || c.max_child < c.min_child)
        throw std::invalid_argument("pov_child: need 0 < rate < 1 and 1 <= min_child <= max_child");
    if (remaining <= 0 || observed < 0) return 0;
    if (remaining < c.min_child) return remaining;
    const auto want = static_cast<Qty>(std::llround(c.rate / (1.0 - c.rate) * static_cast<double>(observed)));
    if (want < c.min_child) return 0;
    return std::min({want, c.max_child, remaining});
}

}  // namespace meridian::exec
