// Level-wise tree growth on binned data.
#include <algorithm>
#include <cmath>

#include "meridian/ml/gbt.hpp"

namespace meridian::ml::detail {

Split best_split_feature(const HistBin* hist, int nb, int f, double G, double H, std::int64_t N, const GbtConfig& cfg) {
    Split best;
    best.feature = -1;
    const double parent = G * G / (H + cfg.lambda);
    double GL = 0, HL = 0;
    std::int64_t NL = 0;
    for (int b = 0; b + 1 < nb; ++b) {
        GL += hist[b].g;
        HL += hist[b].h;
        NL += hist[b].n;
        if (NL < cfg.min_child || N - NL < cfg.min_child) continue;
        const double GR = G - GL, HR = H - HL;
        const double gain = 0.5 * (GL * GL / (HL + cfg.lambda) + GR * GR / (HR + cfg.lambda) - parent) - cfg.gamma;
        if (gain > best.gain) best = {f, b, gain};
    }
    return best;
}

namespace {
struct Work { int node, lo, hi, depth; };
}

std::vector<GbtNode> grow_tree(const Binned& B, std::vector<int>& rows, std::span<const double> g,
                               std::span<const double> h, const GbtConfig& cfg, std::vector<double>& gain) {
    std::vector<GbtNode> nodes(1);
    std::vector<Work> queue{{0, 0, static_cast<int>(rows.size()), 0}};
    std::vector<HistBin> hist;
    std::vector<int> tmp(rows.size());
    const auto uz = [](int i) { return static_cast<std::size_t>(i); };
    for (std::size_t qi = 0; qi < queue.size(); ++qi) {
        const Work w = queue[qi];
        double G = 0, H = 0;
        for (int i = w.lo; i < w.hi; ++i) {
            G += g[uz(rows[uz(i)])];
            H += h[uz(rows[uz(i)])];
        }
        nodes[uz(w.node)].value = -cfg.eta * G / (H + cfg.lambda);
        if (w.depth >= cfg.max_depth || w.hi - w.lo < 2 * cfg.min_child) continue;
        const std::span<const int> sub(rows.data() + w.lo, uz(w.hi - w.lo));
        build_hist(B, sub, g, h, hist, cfg.threads);
        Split best;
        for (int f = 0; f < B.p; ++f) {
            const Split s = best_split_feature(hist.data() + static_cast<std::size_t>(f) * kHistStride, B.n_bins(f), f, G, H,
                                               w.hi - w.lo, cfg);
            if (s.feature >= 0 && s.gain > best.gain) best = s;  // strict: lowest feature wins ties
        }
        if (best.feature < 0) continue;
        // Stable partition of rows[lo, hi) on bin <= best.bin.
        const std::uint8_t* col = B.bins.data() + static_cast<std::size_t>(best.feature) * static_cast<std::size_t>(B.n);
        int nl = 0, nr = 0;
        for (int i = w.lo; i < w.hi; ++i) {
            const int r = rows[uz(i)];
            if (col[r] <= best.bin) rows[uz(w.lo + nl++)] = r;
            else tmp[uz(nr++)] = r;
        }
        std::copy(tmp.begin(), tmp.begin() + nr, rows.begin() + w.lo + nl);
        GbtNode& nd = nodes[uz(w.node)];
        nd.feature = best.feature;
        nd.threshold = B.thr[uz(best.feature)][uz(best.bin)];
        nd.left = static_cast<int>(nodes.size());
        nd.right = nd.left + 1;
        gain[uz(best.feature)] += best.gain;
        const int l = nd.left, r = nd.right;
        nodes.emplace_back();
        nodes.emplace_back();
        queue.push_back({l, w.lo, w.lo + nl, w.depth + 1});
        queue.push_back({r, w.lo + nl, w.hi, w.depth + 1});
    }
    return nodes;
}

}  // namespace meridian::ml::detail
