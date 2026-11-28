// MoldUDP64 framing and the file framing.
#include <qc/test.hpp>

#include <cstdio>
#include <cstring>
#include <fstream>

#include "../apps/samples.hpp"
#include "meridian/feed/itch_file.hpp"
#include "meridian/feed/mold.hpp"

using namespace meridian::feed;

namespace {
std::vector<std::vector<std::byte>> messages(std::size_t n) {
    const auto each = samples::one_of_each(9);
    std::vector<std::vector<std::byte>> v;
    for (std::size_t i = 0; i < n; ++i) v.push_back(each[i % each.size()]);
    return v;
}

void round_trip(std::size_t n, std::uint16_t count) {
    const auto msgs = messages(n);
    const std::vector<std::span<const std::byte>> in(msgs.begin(), msgs.end());
    MoldHeader h;
    std::memcpy(h.session, "SESSION001", 10);
    h.seq = 0x0102030405060708ULL, h.count = count;
    std::vector<std::byte> pkt(8192);
    const std::size_t len = mold_encode(h, in, pkt);
    std::size_t want = kMoldHeaderBytes;
    for (const auto& m : msgs) want += 2 + m.size();
    REQUIRE(len == want);
    pkt.resize(len);
    MoldHeader got;
    std::vector<std::vector<std::byte>> out;
    const DecodeResult r = mold_decode(pkt, got, [&](std::span<const std::byte> m) { out.emplace_back(m.begin(), m.end()); });
    CHECK(r.err == DecodeError::None);
    CHECK(r.consumed == len);
    CHECK(got == h);
    CHECK(out == msgs);
}
}  // namespace

TEST_CASE("mold: 0, 1 and 50 messages, heartbeat, end of session") {
    round_trip(0, kMoldHeartbeat);
    round_trip(1, 1);
    round_trip(50, 50);
    round_trip(0, kMoldEndOfSession);
}

TEST_CASE("mold: header layout (session 10, sequence 8, count 2)") {
    MoldHeader h;
    std::memcpy(h.session, "ABCDEFGHIJ", 10);
    h.seq = 5, h.count = 0;
    std::array<std::byte, 20> pkt{};
    REQUIRE(mold_encode(h, {}, pkt) == 20);
    const unsigned char want[20] = {'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 0, 0, 0, 0, 0, 0, 0, 5, 0, 0};
    CHECK(std::memcmp(pkt.data(), want, 20) == 0);
}

TEST_CASE("mold: inconsistent arguments and malformed packets") {
    const auto msgs = messages(2);
    const std::vector<std::span<const std::byte>> in(msgs.begin(), msgs.end());
    std::vector<std::byte> pkt(4096);
    MoldHeader h;
    h.count = 3;
    CHECK(mold_encode(h, in, pkt) == 0);
    h.count = kMoldEndOfSession;
    CHECK(mold_encode(h, in, pkt) == 0);
    h.count = 2;
    CHECK(mold_encode(h, in, std::span(pkt).first(30)) == 0);
    const std::size_t len = mold_encode(h, in, pkt);
    REQUIRE(len > 0);
    int delivered = 0;
    const auto sink = [&](std::span<const std::byte>) { ++delivered; };
    MoldHeader got;
    for (std::size_t n = 0; n < len; ++n)
        REQUIRE(mold_decode(std::span<const std::byte>(pkt.data(), n), got, sink).err == DecodeError::Truncated);
    CHECK(mold_decode(std::span<const std::byte>(pkt.data(), len + 1), got, sink).err == DecodeError::BadLength);
    CHECK(delivered == 0);  // all or nothing
}

TEST_CASE("file framing round trip, tail following and truncation") {
    const std::string path = "mold_test_frames.itch";
    const auto msgs = messages(23);
    {
        ItchFileWriter w(path);
        for (const auto& m : msgs) w.write(m);
        CHECK_THROWS_AS(w.write({}), std::invalid_argument);
    }
    {
        ItchFileReader r(path);
        std::span<const std::byte> m;
        for (const auto& want : msgs) {
            REQUIRE(r.next(m));
            CHECK(std::vector<std::byte>(m.begin(), m.end()) == want);
        }
        CHECK_FALSE(r.next(m));
        CHECK_FALSE(r.truncated());
        // Half a record appears, then the rest.
        std::ofstream add(path, std::ios::binary | std::ios::app);
        add.put(0).put(3).put('a');
        add.flush();
        CHECK_FALSE(r.next(m));
        CHECK(r.truncated());
        add.put('b').put('c');
        add.flush();
        REQUIRE(r.next(m));
        CHECK(m.size() == 3);
        CHECK(static_cast<char>(m[2]) == 'c');
    }
    std::remove(path.c_str());
    CHECK_THROWS_AS(ItchFileReader("no/such/file"), std::invalid_argument);
}
