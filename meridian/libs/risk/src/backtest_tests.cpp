#include <cmath>
#include <stdexcept>

#include "meridian/risk/backtest.hpp"

namespace meridian::risk {
namespace {
// k ln(p) with 0 ln 0 = 0.
double xlogy(double k, double p) { return k == 0.0 ? 0.0 : k * std::log(p); }
}  // namespace

double kupiec_lr(std::int64_t n, std::int64_t x, double p) {
    if (n < 1 || x < 0 || x > n || !(p > 0.0 && p < 1.0)) throw std::invalid_argument("kupiec_lr: need 0 <= x <= n, 0 < p < 1");
    const double N = static_cast<double>(n), X = static_cast<double>(x), ph = X / N;
    const double null_ll = xlogy(N - X, 1.0 - p) + xlogy(X, p);
    const double alt_ll = xlogy(N - X, 1.0 - ph) + xlogy(X, ph);
    return std::fmax(0.0, -2.0 * null_ll + 2.0 * alt_ll);
}

double christoffersen_ind_lr(const std::vector<int>& hits) {
    double n[2][2] = {{0, 0}, {0, 0}};
    for (std::size_t t = 1; t < hits.size(); ++t) {
        const int a = hits[t - 1], b = hits[t];
        if ((a != 0 && a != 1) || (b != 0 && b != 1)) throw std::invalid_argument("christoffersen: hits must be 0 or 1");
        n[a][b] += 1.0;
    }
    const double n0 = n[0][0] + n[0][1], n1 = n[1][0] + n[1][1], tot = n0 + n1;
    if (tot == 0.0) return 0.0;
    const double pi = (n[0][1] + n[1][1]) / tot;
    const double pi01 = n0 > 0.0 ? n[0][1] / n0 : 0.0, pi11 = n1 > 0.0 ? n[1][1] / n1 : 0.0;
    const double ll0 = xlogy(n[0][0] + n[1][0], 1.0 - pi) + xlogy(n[0][1] + n[1][1], pi);
    const double ll1 = xlogy(n[0][0], 1.0 - pi01) + xlogy(n[0][1], pi01) + xlogy(n[1][0], 1.0 - pi11) + xlogy(n[1][1], pi11);
    return std::fmax(0.0, -2.0 * ll0 + 2.0 * ll1);
}

double christoffersen_cc_lr(const std::vector<int>& hits, double p) {
    std::int64_t x = 0;
    for (const int h : hits) x += h;
    return kupiec_lr(static_cast<std::int64_t>(hits.size()), x, p) + christoffersen_ind_lr(hits);
}

BaselZone basel_zone(std::int64_t e) {
    if (e < 0) throw std::invalid_argument("basel_zone: negative exception count");
    return e <= 4 ? BaselZone::Green : e <= 9 ? BaselZone::Yellow : BaselZone::Red;
}

}  // namespace meridian::risk
