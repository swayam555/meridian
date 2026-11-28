// Microprice estimation.
#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "meridian/flow/microprice.hpp"
#include "meridian/numerics/linalg.hpp"

namespace meridian::flow {

using numerics::Mat;

double queue_imbalance(Qty bid, Qty ask) noexcept {
    const double s = static_cast<double>(bid) + static_cast<double>(ask);
    return s > 0.0 ? (static_cast<double>(bid) - static_cast<double>(ask)) / s : 0.0;
}

namespace {
// Mirror-symmetric buckets: bucket_of(-x) = n - 1 - bucket_of(x). Without the mirror and the 1e-9 nudge, edge values
// such as +-0.2 (2 vs 3 lots) round to different sides in floating point and bias a symmetric market.
int bucket_of(double imb, int n) {
    if (imb < 0.0) return n - 1 - bucket_of(-imb, n);
    return std::clamp(static_cast<int>(std::floor(0.5 * (imb + 1.0) * n + 1e-9)), 0, n - 1);
}
}  // namespace

MicropriceModel microprice_fit(const std::vector<double>& imbalance, const std::vector<int>& spread_ticks,
                               const std::vector<double>& next_mid_change, int n_imb, int n_spread, int iters,
                               bool symmetrise) {
    const std::size_t rows = imbalance.size();
    if (rows < 2 || spread_ticks.size() != rows || next_mid_change.size() != rows || n_imb < 1 || n_spread < 1 ||
        iters < 1 || n_imb * n_spread > 1000)
        throw std::invalid_argument("microprice_fit: bad input");
    const int n = n_imb * n_spread;
    const auto un = static_cast<std::size_t>(n);
    Mat Q(n, n), T(n, n);  // transition counts without / with a mid change
    std::vector<double> move(un, 0.0), count(un, 0.0);
    auto add = [&](int x, int y, double dm) {
        count[static_cast<std::size_t>(x)] += 1.0;
        if (dm == 0.0) {
            Q(x, y) += 1.0;
        } else {
            T(x, y) += 1.0;
            move[static_cast<std::size_t>(x)] += dm;
        }
    };
    auto spread_index = [&](std::size_t t) { return std::clamp(spread_ticks[t], 1, n_spread) - 1; };
    for (std::size_t t = 0; t + 1 < rows; ++t) {
        const int i = bucket_of(imbalance[t], n_imb), j = bucket_of(imbalance[t + 1], n_imb);
        const int s = spread_index(t) * n_imb, u = spread_index(t + 1) * n_imb;
        add(s + i, u + j, next_mid_change[t]);
        if (symmetrise) add(s + n_imb - 1 - i, u + n_imb - 1 - j, -next_mid_change[t]);
    }
    Mat A = Mat::identity(n);
    for (int x = 0; x < n; ++x) {
        const double c = count[static_cast<std::size_t>(x)];
        if (c == 0.0) continue;
        move[static_cast<std::size_t>(x)] /= c;
        for (int y = 0; y < n; ++y) {
            // The 1e-12 leak keeps I - Q invertible for a (rare) class of states that never saw a mid move.
            A(x, y) -= Q(x, y) / c * (1.0 - 1e-12);
            T(x, y) /= c;
        }
    }
    MicropriceModel m;
    m.n_imb = n_imb, m.n_spread = n_spread;
    m.g1 = qc::solve_lu(A, move);
    Mat B(n, n);
    for (int y = 0; y < n; ++y) {
        std::vector<double> col(un);
        for (int x = 0; x < n; ++x) col[static_cast<std::size_t>(x)] = T(x, y);
        col = qc::solve_lu(A, col);
        for (int x = 0; x < n; ++x) B(x, y) = col[static_cast<std::size_t>(x)];
    }
    m.g_star = m.g1;
    std::vector<double> term = m.g1;
    for (int k = 1; k < iters; ++k) {
        term = numerics::matvec(B, term);
        for (std::size_t x = 0; x < un; ++x) m.g_star[x] += term[x];
    }
    for (double v : term) m.last_increment = std::max(m.last_increment, std::fabs(v));
    return m;
}

double microprice(const MicropriceModel& m, double mid, double imbalance, int spread_ticks) {
    if (m.n_imb < 1 || m.g_star.size() != static_cast<std::size_t>(m.n_imb) * static_cast<std::size_t>(m.n_spread))
        throw std::invalid_argument("microprice: empty model");
    const int s = (std::clamp(spread_ticks, 1, m.n_spread) - 1) * m.n_imb;
    const double u = std::clamp(0.5 * (imbalance + 1.0) * m.n_imb - 0.5, 0.0, static_cast<double>(m.n_imb - 1));
    const int i = static_cast<int>(u);
    const int j = std::min(i + 1, m.n_imb - 1);
    const double w = u - i;
    return mid + (1.0 - w) * m.g_star[static_cast<std::size_t>(s + i)] + w * m.g_star[static_cast<std::size_t>(s + j)];
}

void QuoteRecorder::on_command_end(Ts) {
    const exchange::BookView b = engine_.book(sym_);
    const Px bid = b.best_bid(), ask = b.best_ask();
    if (bid == kNoPx || ask == kNoPx) return;
    const Qty bq = b.bid_qty_at(bid), aq = b.ask_qty_at(ask);
    if (bid == bid_ && ask == ask_ && bq == bq_ && aq == aq_) return;
    if (!next_mid_change.empty()) next_mid_change.back() = 0.5 * static_cast<double>((bid + ask) - (bid_ + ask_));
    imbalance.push_back(queue_imbalance(bq, aq));
    spread.push_back(static_cast<int>(ask - bid));
    next_mid_change.push_back(0.0);
    bid_ = bid, ask_ = ask, bq_ = bq, aq_ = aq;
}

}  // namespace meridian::flow
