#include "meridian/eval/metrics.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace meridian::eval {

double max_drawdown(std::span<const double> equity) {
    double peak = 0.0, worst = 0.0;
    bool first = true;
    for (const double e : equity) {
        if (!std::isfinite(e)) throw std::invalid_argument("max_drawdown: non-finite equity");
        peak = first ? e : std::max(peak, e);
        first = false;
        worst = std::max(worst, peak - e);
    }
    return worst;
}

double annualise_sr(double sr_per_period, double periods_per_year) {
    if (!(periods_per_year > 0.0)) throw std::invalid_argument("annualise_sr: periods_per_year must be positive");
    return sr_per_period * std::sqrt(periods_per_year);
}

}  // namespace meridian::eval
