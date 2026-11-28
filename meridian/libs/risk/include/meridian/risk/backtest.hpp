// VaR backtests: Kupiec POF, Christoffersen independence and conditional coverage, Basel traffic light.
#pragma once
#include <cstdint>
#include <vector>

namespace meridian::risk {

// LR_uc = -2 ln[(1-p)^(n-x) p^x] + 2 ln[(1-x/n)^(n-x) (x/n)^x], 0 ln 0 = 0; ~ chi2(1). p is the exception probability.
[[nodiscard]] double kupiec_lr(std::int64_t n, std::int64_t x, double p);
// hits[t] in {0, 1}. Transition counts n_ij over consecutive pairs; LR_ind ~ chi2(1). Empty denominators contribute 0.
[[nodiscard]] double christoffersen_ind_lr(const std::vector<int>& hits);
// LR_cc = LR_uc(n = hits.size(), x = sum hits, p) + LR_ind ~ chi2(2).
[[nodiscard]] double christoffersen_cc_lr(const std::vector<int>& hits, double p);
enum class BaselZone { Green, Yellow, Red };
// 0-4 exceptions green, 5-9 yellow, >= 10 red (250 days, 99%). Throws on a negative count.
[[nodiscard]] BaselZone basel_zone(std::int64_t exceptions_250);

}  // namespace meridian::risk
