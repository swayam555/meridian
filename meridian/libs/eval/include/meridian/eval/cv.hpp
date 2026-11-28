// Purged K-fold with embargo and combinatorial purged CV (Lopez de Prado, AFML ch. 7 and 12).
// Label intervals are assumed to be known exactly. Purging only looks at labels: features with look-back windows
// must be folded into the interval by the caller.
#pragma once
#include <cstdint>
#include <vector>

namespace meridian::eval {

inline constexpr std::int64_t kMaxCpcvSplits = 100000;

// Label i is observed over [start, end] (inclusive sample index).
struct Interval {
    std::int64_t start, end;
};

struct Split {
    std::vector<std::int64_t> train, test;  // ascending sample indices
};

struct Cpcv {
    std::vector<Split> splits;            // C(N, k) splits, lexicographic in the test-group set
    std::vector<std::vector<int>> paths;  // paths[p][g] = index of the split that supplies group g on path p
    int n_groups, k_test;
};

// Common rules. Samples are in time order: starts must be non-decreasing and end >= start. Fold/group f covers
// samples [floor(T f / K), floor(T (f + 1) / K)). For every maximal contiguous run of test samples, with time range
// [lo, hi] = [min start, max end] over the run, a training sample is removed if its interval overlaps [lo, hi]
// (purge). Then the first ceil(embargo_frac * T) samples whose start is after hi are removed too (embargo), so every
// one of the ceil(embargo_frac * T) indices that follow the test run is excluded from training.
// All functions throw std::invalid_argument on bad arguments.

// 2 <= k <= T, 0 <= embargo_frac < 1.
[[nodiscard]] std::vector<Split> purged_kfold(const std::vector<Interval>& labels, int k, double embargo_frac);

// 1 <= k_test < n_groups <= T and C(n_groups, k_test) <= kMaxCpcvSplits. There are
// phi = C(N - 1, k - 1) = (k / N) C(N, k) paths; the j-th split (in order) that tests group g goes to path j.
[[nodiscard]] Cpcv cpcv(const std::vector<Interval>& labels, int n_groups, int k_test, double embargo_frac);

}  // namespace meridian::eval
