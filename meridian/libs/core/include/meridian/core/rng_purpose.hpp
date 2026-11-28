// One registry of RngStream purpose ids so streams drawn for different jobs never collide.
#pragma once
#include <cstdint>

#include <qc/rng.hpp>

namespace meridian::core {

enum class RngPurpose : std::uint16_t {
    Agent = 1, Latency = 2, QueueModel = 3, Hawkes = 4, MonteCarlo = 5, Bootstrap = 6,
    MlShuffle = 7, MlInit = 8, Fuzz = 9, TestData = 10, Crowd = 11, Strategy = 12
};

// The only sanctioned way to make a stream: qc::RngStream(seed, stream_id, purpose).
[[nodiscard]] qc::RngStream make_stream(std::uint64_t seed, std::uint64_t stream_id, RngPurpose p);

}  // namespace meridian::core
