// Integer slicing: largest-remainder rounding, VWAP and TWAP slices, POV child sizing.
#pragma once
#include <span>
#include <vector>

#include "meridian/core/types.hpp"

namespace meridian::exec {

// Rounds the non-negative weights, scaled to sum to `total`, to integers that sum to `total` exactly: floors first,
// then one extra lot to the largest fractional remainders (ties to the lower index). Each result is within 1 of its
// ideal share. Throws std::invalid_argument for total < 0, a negative or non-finite weight, or all-zero weights.
[[nodiscard]] std::vector<Qty> round_largest_remainder(std::span<const double> target, Qty total);
// X lots over a volume profile (one weight per slice).
[[nodiscard]] std::vector<Qty> vwap_slices(Qty X, std::span<const double> volume_profile);
// X lots in `slices` equal parts (the first X mod slices parts are one lot larger).
[[nodiscard]] std::vector<Qty> twap_slices(Qty X, int slices);

// Participation rate in (0, 1) of total volume, own volume included: with `observed` = market volume since the last
// child (NOT including our own fills), the child is rate / (1 - rate) * observed.
struct PovConfig {
    double rate = 0.1;
    Qty max_child = 1'000'000;
    Qty min_child = 1;
};
// Rounded to the nearest lot, capped by max_child and `remaining`. Below min_child it returns 0 (the caller keeps
// accumulating volume) unless the whole remainder is smaller than min_child, which is then sent in one piece.
[[nodiscard]] Qty pov_child(const PovConfig&, Qty observed_volume_since_last, Qty remaining);

}  // namespace meridian::exec
