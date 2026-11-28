#include "meridian/eval/cv.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <stdexcept>

#include "meridian/numerics/special.hpp"

namespace meridian::eval {
namespace {

std::size_t uz(std::int64_t i) { return static_cast<std::size_t>(i); }

std::int64_t check_labels(const std::vector<Interval>& labels, double embargo_frac) {
    if (labels.empty()) throw std::invalid_argument("cv: no labels");
    for (std::size_t i = 0; i < labels.size(); ++i) {
        if (labels[i].end < labels[i].start) throw std::invalid_argument("cv: interval end before start");
        if (i > 0 && labels[i].start < labels[i - 1].start) {
            throw std::invalid_argument("cv: labels must be sorted by start");
        }
    }
    if (!(embargo_frac >= 0.0 && embargo_frac < 1.0)) throw std::invalid_argument("cv: embargo_frac not in [0, 1)");
    const auto T = static_cast<std::int64_t>(labels.size());
    // The 1e-9 guard stops 0.07 * 100 = 7.000000000000001 from rounding up to 8.
    return static_cast<std::int64_t>(std::ceil(embargo_frac * static_cast<double>(T) - 1e-9));
}

// is_test[i] marks the test samples; fills split.train / split.test with purge and embargo applied.
Split make_split(const std::vector<Interval>& labels, const std::vector<char>& is_test, std::int64_t embargo) {
    const auto T = static_cast<std::int64_t>(labels.size());
    std::vector<char> drop(is_test);
    Split s;
    for (std::int64_t a = 0; a < T;) {
        if (!is_test[uz(a)]) {
            ++a;
            continue;
        }
        std::int64_t b = a, hi = labels[uz(a)].end;
        const std::int64_t lo = labels[uz(a)].start;  // starts are sorted
        for (; b < T && is_test[uz(b)]; ++b) {
            s.test.push_back(b);
            hi = std::max(hi, labels[uz(b)].end);
        }
        for (std::int64_t i = 0; i < T; ++i) {
            if (labels[uz(i)].start <= hi && labels[uz(i)].end >= lo) drop[uz(i)] = 1;
        }
        const auto after = std::upper_bound(labels.begin(), labels.end(), hi,
                                            [](std::int64_t v, const Interval& x) { return v < x.start; });
        const std::int64_t first = after - labels.begin();
        for (std::int64_t i = first; i < std::min(T, first + embargo); ++i) drop[uz(i)] = 1;
        a = b;
    }
    for (std::int64_t i = 0; i < T; ++i) {
        if (!drop[uz(i)]) s.train.push_back(i);
    }
    return s;
}

void mark_group(std::vector<char>& is_test, int g, int n_groups) {
    const auto T = static_cast<std::int64_t>(is_test.size());
    for (std::int64_t i = T * g / n_groups; i < T * (g + 1) / n_groups; ++i) is_test[uz(i)] = 1;
}

}  // namespace

std::vector<Split> purged_kfold(const std::vector<Interval>& labels, int k, double embargo_frac) {
    const std::int64_t embargo = check_labels(labels, embargo_frac);
    if (k < 2 || static_cast<std::size_t>(k) > labels.size()) throw std::invalid_argument("purged_kfold: bad k");
    std::vector<Split> out;
    out.reserve(static_cast<std::size_t>(k));
    for (int f = 0; f < k; ++f) {
        std::vector<char> is_test(labels.size(), 0);
        mark_group(is_test, f, k);
        out.push_back(make_split(labels, is_test, embargo));
    }
    return out;
}

Cpcv cpcv(const std::vector<Interval>& labels, int n_groups, int k_test, double embargo_frac) {
    const std::int64_t embargo = check_labels(labels, embargo_frac);
    if (n_groups < 2 || static_cast<std::size_t>(n_groups) > labels.size() || k_test < 1 || k_test >= n_groups) {
        throw std::invalid_argument("cpcv: need 1 <= k_test < n_groups <= number of samples");
    }
    // n_groups <= 60 keeps numerics::binomial exact; the split cap then bounds the work.
    if (n_groups > 60 || numerics::binomial(n_groups, k_test) > static_cast<double>(kMaxCpcvSplits)) {
        throw std::invalid_argument("cpcv: too many combinations");
    }
    const auto n_splits = static_cast<std::size_t>(numerics::binomial(n_groups, k_test));
    const auto phi = static_cast<std::size_t>(numerics::binomial(n_groups - 1, k_test - 1));
    Cpcv res{{}, std::vector<std::vector<int>>(phi, std::vector<int>(static_cast<std::size_t>(n_groups), -1)),
             n_groups, k_test};
    res.splits.reserve(n_splits);
    std::vector<std::size_t> used(static_cast<std::size_t>(n_groups), 0);  // paths already filled per group
    std::vector<int> pick(static_cast<std::size_t>(k_test));
    for (int i = 0; i < k_test; ++i) pick[static_cast<std::size_t>(i)] = i;
    for (;;) {
        std::vector<char> is_test(labels.size(), 0);
        for (const int g : pick) {
            mark_group(is_test, g, n_groups);
            const std::size_t p = used[static_cast<std::size_t>(g)]++;
            res.paths[p][static_cast<std::size_t>(g)] = static_cast<int>(res.splits.size());
        }
        res.splits.push_back(make_split(labels, is_test, embargo));

        int i = k_test - 1;
        while (i >= 0 && pick[static_cast<std::size_t>(i)] == n_groups - k_test + i) --i;
        if (i < 0) break;
        ++pick[static_cast<std::size_t>(i)];
        for (int j = i + 1; j < k_test; ++j) pick[static_cast<std::size_t>(j)] = pick[static_cast<std::size_t>(j - 1)] + 1;
    }
    return res;
}

}  // namespace meridian::eval
