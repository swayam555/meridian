// Quantile binning and histogram construction for the GBT.
#include <algorithm>
#include <cmath>
#include <stdexcept>

#include <qc/parallel.hpp>

#include "meridian/ml/gbt.hpp"

namespace meridian::ml::detail {

Binned make_bins(const Mat& X, int max_bins) {
    if (max_bins < 2 || max_bins > 256) throw std::invalid_argument("make_bins: max_bins must be in [2, 256]");
    if (X.rows < 1 || X.cols < 1) throw std::invalid_argument("make_bins: empty matrix");
    Binned B;
    B.n = X.rows;
    B.p = X.cols;
    B.bins.assign(static_cast<std::size_t>(B.n) * static_cast<std::size_t>(B.p), 0);
    B.thr.resize(static_cast<std::size_t>(B.p));
    std::vector<double> v(static_cast<std::size_t>(B.n));
    for (int f = 0; f < B.p; ++f) {
        for (int i = 0; i < B.n; ++i) {
            const double x = X(i, f);
            if (!std::isfinite(x)) throw std::invalid_argument("make_bins: non-finite feature value");
            v[static_cast<std::size_t>(i)] = x;
        }
        std::sort(v.begin(), v.end());
        std::vector<double> u = v;
        u.erase(std::unique(u.begin(), u.end()), u.end());
        auto& thr = B.thr[static_cast<std::size_t>(f)];
        if (static_cast<int>(u.size()) <= max_bins) {
            thr.assign(u.begin() + (u.empty() ? 0 : 1), u.end());
        } else {
            for (int k = 1; k < max_bins; ++k) {
                const double t = v[static_cast<std::size_t>((static_cast<std::int64_t>(k) * B.n) / max_bins)];
                if (t > v.front() && (thr.empty() || t > thr.back())) thr.push_back(t);
            }
        }
        std::uint8_t* col = B.bins.data() + static_cast<std::size_t>(f) * static_cast<std::size_t>(B.n);
        for (int i = 0; i < B.n; ++i)
            col[i] = static_cast<std::uint8_t>(std::upper_bound(thr.begin(), thr.end(), X(i, f)) - thr.begin());
    }
    return B;
}

void build_hist(const Binned& B, std::span<const int> rows, std::span<const double> g, std::span<const double> h,
                std::vector<HistBin>& out, unsigned threads) {
    out.assign(static_cast<std::size_t>(B.p) * kHistStride, HistBin{});
    const auto one = [&](std::int64_t f) {
        HistBin* hb = out.data() + f * kHistStride;
        const std::uint8_t* col = B.bins.data() + static_cast<std::size_t>(f) * static_cast<std::size_t>(B.n);
        for (const int r : rows) {
            HistBin& b = hb[col[r]];
            b.g += g[static_cast<std::size_t>(r)];
            b.h += h[static_cast<std::size_t>(r)];
            ++b.n;
        }
    };
    if (threads > 1 && rows.size() * static_cast<std::size_t>(B.p) >= 200000)
        qc::parallel_blocks(B.p, threads, one);  // each block owns one feature's histogram
    else
        for (int f = 0; f < B.p; ++f) one(f);
}

}  // namespace meridian::ml::detail
