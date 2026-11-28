#include "meridian/core/rng_purpose.hpp"

namespace meridian::core {

qc::RngStream make_stream(std::uint64_t seed, std::uint64_t stream_id, RngPurpose p) {
    return qc::RngStream(seed, stream_id, static_cast<std::uint16_t>(p));
}

}  // namespace meridian::core
