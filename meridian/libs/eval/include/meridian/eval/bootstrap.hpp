// Stationary bootstrap (Politis and Romano 1994) of the sample mean, circular, deterministic on any thread count.
#pragma once
#include <cstdint>
#include <span>
#include <vector>

namespace meridian::eval {

// reps resampled means. Each resample has x.size() points: it starts at a uniform index and, at every later step,
// jumps to a new uniform index with probability 1 / mean_block, otherwise takes the next index (wrapping).
// Block lengths are therefore geometric with mean mean_block. Replication r uses RngStream(seed, r, Bootstrap),
// so the output does not depend on `threads` (0 is treated as 1).
// Throws std::invalid_argument if x is empty, mean_block < 1 or reps < 0.
[[nodiscard]] std::vector<double> stationary_bootstrap_means(std::span<const double> x, double mean_block, int reps,
                                                             std::uint64_t seed, unsigned threads);

}  // namespace meridian::eval
