// [H] The 23 message lengths of the TotalView-ITCH 5.0 specification (WORKPLAN WP-08 / ARCHITECTURE 6.5).
#include <qc/test.hpp>

#include <map>

#include "meridian/feed/itch_codec.hpp"

using namespace meridian::feed;

namespace {
// Transcribed from the specification, independently of the library's table.
const std::map<char, std::size_t> kSpec = {
    {'S', 12}, {'R', 39}, {'H', 25}, {'Y', 20}, {'L', 26}, {'V', 35}, {'W', 12}, {'K', 28},
    {'J', 35}, {'h', 21}, {'O', 48}, {'A', 36}, {'F', 40}, {'E', 31}, {'C', 36}, {'X', 23},
    {'D', 19}, {'U', 35}, {'P', 44}, {'Q', 40}, {'B', 19}, {'I', 50}, {'N', 20}};
}  // namespace

TEST_CASE("message_length equals the 23 specification lengths; unknown types are 0") {
    CHECK(kSpec.size() == 23);
    for (int c = -128; c < 128; ++c) {
        const char t = static_cast<char>(c);
        const auto it = kSpec.find(t);
        CHECK(message_length(t) == (it == kSpec.end() ? 0 : it->second));
    }
}

TEST_CASE("per-type field sizes sum to the length") {
    for (const auto& [t, len] : kSpec) {
        CHECK_MESSAGE(field_size_sum(t) == len, "type " << t);
        CHECK(len <= kMaxMessageBytes);
    }
    CHECK(field_size_sum('z') == 0);
    int types = 0;
#define MERIDIAN_X(Name, Type, Method) ++types, CHECK(kSpec.count(Type) == 1), CHECK(Name::kType == Type);
    MERIDIAN_ITCH_MESSAGES(MERIDIAN_X)
#undef MERIDIAN_X
    CHECK(types == 23);
}

TEST_CASE("MsgType values are the wire characters") {
    CHECK(static_cast<char>(MsgType::OperationalHalt) == 'h');
    CHECK(static_cast<char>(MsgType::DirectListing) == 'O');
    CHECK(static_cast<char>(MsgType::AddOrder) == 'A');
    CHECK(static_cast<char>(MsgType::Noii) == 'I');
}
