#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "meridian/ml/labels.hpp"

namespace meridian::ml {

TripleBarrier triple_barrier(std::span<const double> px, double up, double down, int max_hold) {
    if (!(up > 0.0) || !(down > 0.0) || max_hold < 1) throw std::invalid_argument("triple_barrier: bad barriers");
    for (const double v : px)
        if (!(v > 0.0) || !std::isfinite(v)) throw std::invalid_argument("triple_barrier: prices must be positive and finite");
    const auto n = static_cast<std::int64_t>(px.size());
    TripleBarrier out;
    out.label.assign(px.size(), 0);
    out.span.resize(px.size());
    for (std::int64_t t = 0; t < n; ++t) {
        const double hi = px[static_cast<std::size_t>(t)] * (1.0 + up), lo = px[static_cast<std::size_t>(t)] * (1.0 - down);
        const std::int64_t last = std::min<std::int64_t>(t + max_hold, n - 1);
        int lab = 0;
        std::int64_t end = last;
        for (std::int64_t j = t + 1; j <= last; ++j) {
            const double v = px[static_cast<std::size_t>(j)];
            if (v >= hi) { lab = 1; end = j; break; }
            if (v <= lo) { lab = -1; end = j; break; }
        }
        out.label[static_cast<std::size_t>(t)] = lab;
        out.span[static_cast<std::size_t>(t)] = {t, end};
    }
    return out;
}

}  // namespace meridian::ml
