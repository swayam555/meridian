// Butterfly (Durrleman g >= 0) and calendar (w non-decreasing in T) checks on a k grid.
#include "meridian/pricing/arbitrage.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace meridian::pricing {
namespace {
void check_grid(double k_lo, double k_hi, int n) {
    if (!(k_hi > k_lo) || n < 2) throw std::invalid_argument("arbitrage check: need k_hi > k_lo and n >= 2");
}
double grid_k(double lo, double hi, int n, int i) { return lo + (hi - lo) * i / (n - 1); }

void butterfly(const SviRaw& s, double lo, double hi, int n, ArbReport& r, bool& first) {
    for (int i = 0; i < n; ++i) {
        const double k = grid_k(lo, hi, n, i);
        const double g = svi_g(s, k);
        if (first || g < r.min_g || std::isnan(g)) r.min_g = g;
        first = false;
        if (!(g >= -kButterflyTol)) {
            r.butterfly_ok = false;
            if (r.bad_points.size() < 1000) r.bad_points.emplace_back(k, g);
        }
    }
}
void calendar(const std::vector<SviRaw>& s, double lo, double hi, int n, ArbReport& r) {
    for (std::size_t j = 0; j + 1 < s.size(); ++j) {
        for (int i = 0; i < n; ++i) {
            const double k = grid_k(lo, hi, n, i);
            r.max_calendar_violation = std::max(r.max_calendar_violation, svi_w(s[j], k) - svi_w(s[j + 1], k));
        }
    }
    r.calendar_ok = r.max_calendar_violation <= kCalendarTol;
}
}  // namespace

ArbReport check_svi_slice(const SviRaw& s, double k_lo, double k_hi, int n) {
    check_grid(k_lo, k_hi, n);
    ArbReport r;
    bool first = true;
    butterfly(s, k_lo, k_hi, n, r, first);
    return r;
}

ArbReport check_surface(const std::vector<double>& T, const std::vector<SviRaw>& slices, double k_lo, double k_hi, int n) {
    check_grid(k_lo, k_hi, n);
    if (T.size() != slices.size() || slices.empty()) throw std::invalid_argument("check_surface: T and slices sizes differ");
    for (std::size_t i = 1; i < T.size(); ++i) {
        if (!(T[i] > T[i - 1])) throw std::invalid_argument("check_surface: T must be strictly ascending");
    }
    ArbReport r;
    bool first = true;
    for (const auto& s : slices) butterfly(s, k_lo, k_hi, n, r, first);
    calendar(slices, k_lo, k_hi, n, r);
    return r;
}

ArbReport check_ssvi(const SsviParams& p, const std::vector<double>& thetas, double k_lo, double k_hi, int n) {
    std::vector<SviRaw> raw;
    std::vector<double> T;
    for (std::size_t i = 0; i < thetas.size(); ++i) {
        raw.push_back(ssvi_to_raw(p, thetas[i]));
        T.push_back(static_cast<double>(i));  // only the order matters for the check
    }
    return check_surface(T, raw, k_lo, k_hi, n);
}

}  // namespace meridian::pricing
