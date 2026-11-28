// Triple-barrier labelling (Lopez de Prado, AFML ch. 3) on a price path.
#pragma once
#include <span>
#include <vector>

#include <meridian/eval/cv.hpp>

namespace meridian::ml {

struct TripleBarrier {
    std::vector<int> label;                // +1 upper barrier first, -1 lower barrier first, 0 vertical (no touch)
    std::vector<eval::Interval> span;      // [t, t_touch] inclusive sample indices, usable directly by eval::purged_kfold
};
// One event per index t = 0 .. n-1. Barriers: upper = px[t] (1 + up), lower = px[t] (1 - down), vertical = t +
// max_hold. The path is scanned j = t+1 .. min(t + max_hold, n-1); the first j with px[j] >= upper (label +1) or
// px[j] <= lower (label -1) ends the event; if both would be hit at the same j (a gap) the upper wins. With no touch
// the label is 0 and the span ends at the vertical barrier, or at n-1 if the path ends first (those truncated events
// are labelled 0; drop the last max_hold events when that matters). up, down > 0 and max_hold >= 1, prices > 0 and
// finite (std::invalid_argument otherwise).
[[nodiscard]] TripleBarrier triple_barrier(std::span<const double> px, double up, double down, int max_hold);

}  // namespace meridian::ml
