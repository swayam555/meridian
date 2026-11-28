#include "meridian/eval/pbo.hpp"

#include <cmath>
#include <cstddef>
#include <limits>
#include <stdexcept>

#include "meridian/numerics/special.hpp"

namespace meridian::eval {
namespace {

// Per block and column: count, sum and sum of squares of (x - centre), centre = first value of the column.
struct BlockSums {
    int S = 0, N = 0;
    std::vector<double> count, centre, s1, s2;  // count[b], centre[j], s1/s2[b * N + j]

    // Sharpe of every column over the blocks whose mask entry equals `side`.
    void sharpe(const std::vector<char>& mask, char side, std::vector<double>& out) const {
        for (int j = 0; j < N; ++j) {
            double n = 0.0, a = 0.0, q = 0.0;
            for (int b = 0; b < S; ++b) {
                if (mask[static_cast<std::size_t>(b)] != side) continue;
                const auto k = static_cast<std::size_t>(b) * static_cast<std::size_t>(N) + static_cast<std::size_t>(j);
                n += count[static_cast<std::size_t>(b)];
                a += s1[k];
                q += s2[k];
            }
            const double mean = centre[static_cast<std::size_t>(j)] + a / n;
            const double var = (q - a * a / n) / (n - 1.0);
            // Relative floor: rounding in q - a^2/n must not turn a flat series into a huge Sharpe.
            out[static_cast<std::size_t>(j)] = var > 1e-14 * (q / n) ? mean / std::sqrt(var) : 0.0;
        }
    }
};

BlockSums block_sums(const numerics::Mat& perf, int S) {
    const int T = perf.rows, N = perf.cols;
    BlockSums bs;
    bs.S = S;
    bs.N = N;
    bs.count.assign(static_cast<std::size_t>(S), 0.0);
    bs.centre.resize(static_cast<std::size_t>(N));
    for (int j = 0; j < N; ++j) bs.centre[static_cast<std::size_t>(j)] = perf(0, j);
    bs.s1.assign(static_cast<std::size_t>(S) * static_cast<std::size_t>(N), 0.0);
    bs.s2 = bs.s1;
    for (int b = 0; b < S; ++b) {
        const int lo = static_cast<int>(static_cast<long long>(T) * b / S);
        const int hi = static_cast<int>(static_cast<long long>(T) * (b + 1) / S);
        bs.count[static_cast<std::size_t>(b)] = hi - lo;
        for (int t = lo; t < hi; ++t) {
            for (int j = 0; j < N; ++j) {
                const double x = perf(t, j);
                if (!std::isfinite(x)) throw std::invalid_argument("pbo_cscv: non-finite return");
                const double d = x - bs.centre[static_cast<std::size_t>(j)];
                const auto k = static_cast<std::size_t>(b) * static_cast<std::size_t>(N) + static_cast<std::size_t>(j);
                bs.s1[k] += d;
                bs.s2[k] += d * d;
            }
        }
    }
    return bs;
}

double slope(const std::vector<double>& x, const std::vector<double>& y) {
    const double n = static_cast<double>(x.size());
    double mx = 0.0, my = 0.0;
    for (std::size_t i = 0; i < x.size(); ++i) {
        mx += x[i];
        my += y[i];
    }
    mx /= n;
    my /= n;
    double sxx = 0.0, sxy = 0.0;
    for (std::size_t i = 0; i < x.size(); ++i) {
        sxx += (x[i] - mx) * (x[i] - mx);
        sxy += (x[i] - mx) * (y[i] - my);
    }
    return sxx > 0.0 ? sxy / sxx : std::numeric_limits<double>::quiet_NaN();
}

}  // namespace

PboResult pbo_cscv(const numerics::Mat& perf, int S) {
    if (S < 2 || S % 2 != 0 || S > kMaxPboPartitions) {
        throw std::invalid_argument("pbo_cscv: S must be even and in [2, 20]");
    }
    const int T = perf.rows, N = perf.cols;
    if (N < 2) throw std::invalid_argument("pbo_cscv: need at least 2 strategies");
    if (T < 2 * S) throw std::invalid_argument("pbo_cscv: need at least 2 S rows");
    const BlockSums bs = block_sums(perf, S);

    const auto combos = static_cast<std::size_t>(numerics::binomial(S, S / 2));
    PboResult res{0.0, {}, 0.0, 0.0};
    res.logits.reserve(combos);
    std::vector<double> is_best, oos_best;
    is_best.reserve(combos);
    oos_best.reserve(combos);

    const int half = S / 2;
    std::vector<int> pick(static_cast<std::size_t>(half));
    for (int i = 0; i < half; ++i) pick[static_cast<std::size_t>(i)] = i;
    std::vector<char> mask(static_cast<std::size_t>(S));
    std::vector<double> is(static_cast<std::size_t>(N)), oos(static_cast<std::size_t>(N));
    std::size_t overfit = 0, losses = 0;
    for (;;) {
        mask.assign(static_cast<std::size_t>(S), 0);
        for (const int b : pick) mask[static_cast<std::size_t>(b)] = 1;
        bs.sharpe(mask, 1, is);
        bs.sharpe(mask, 0, oos);
        std::size_t best = 0;
        for (std::size_t j = 1; j < is.size(); ++j) {
            if (is[j] > is[best]) best = j;
        }
        int below = 0, equal = 0;  // equal counts the winner itself
        for (const double v : oos) {
            below += v < oos[best] ? 1 : 0;
            equal += v == oos[best] ? 1 : 0;
        }
        const double rank = below + 0.5 * (equal + 1);
        const double omega = rank / (N + 1.0);
        const double logit = std::log(omega / (1.0 - omega));
        res.logits.push_back(logit);
        overfit += logit <= 0.0 ? 1 : 0;
        losses += oos[best] < 0.0 ? 1 : 0;
        is_best.push_back(is[best]);
        oos_best.push_back(oos[best]);

        // next combination in lexicographic order
        int i = half - 1;
        while (i >= 0 && pick[static_cast<std::size_t>(i)] == S - half + i) --i;
        if (i < 0) break;
        ++pick[static_cast<std::size_t>(i)];
        for (int k = i + 1; k < half; ++k) pick[static_cast<std::size_t>(k)] = pick[static_cast<std::size_t>(k - 1)] + 1;
    }
    const double total = static_cast<double>(res.logits.size());
    res.pbo = static_cast<double>(overfit) / total;
    res.prob_loss = static_cast<double>(losses) / total;
    res.perf_degradation_slope = slope(is_best, oos_best);
    return res;
}

}  // namespace meridian::eval
