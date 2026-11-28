// Save/load: a loaded engine is indistinguishable from the original from then on; malformed input is rejected
// without touching the target engine.
#include <qc/test.hpp>

#include <stdexcept>
#include <vector>

#include "../apps/full_flow.hpp"
#include "scenario_util.hpp"

using namespace meridian;
using namespace meridian::exchange;

namespace {
Engine fresh(std::uint32_t cap = 1u << 12) {
    Engine e({cap});
    for (const auto& s : flow::specs()) e.add_symbol(s);
    return e;
}
std::vector<std::byte> saved(const Engine& e) {
    std::vector<std::byte> v;
    e.save(v);
    return v;
}
}  // namespace

TEST_CASE("save -> load at random points, then identical events, hashes and bytes") {
    for (std::uint64_t seed = 1; seed <= 10; ++seed) {
        auto rng = core::make_stream(seed, 7, core::RngPurpose::TestData);
        Engine a = fresh();
        flow::Flow f(seed);
        Engine b = fresh();
        bool twin = false;
        std::int64_t next_swap = rng.uniform_int(1, 400);
        for (std::int64_t i = 0; i < 4000; ++i) {
            if (i == next_swap) {
                const auto bytes = saved(a);
                Engine loaded({1u << 12});  // no symbols: load brings them
                loaded.load(bytes);
                REQUIRE(loaded.state_hash() == a.state_hash());
                REQUIRE(loaded.next_seq() == a.next_seq());
                REQUIRE(saved(loaded) == bytes);  // canonical: save(load(x)) == x
                for (SymbolId s = 1; s <= 3; ++s) REQUIRE(check_invariants(loaded, s).ok);
                b = std::move(loaded);
                twin = true;
                next_swap += rng.uniform_int(1, 400);
            }
            const Command c = f.next(i);
            VectorSink sa, sb;
            const OrderId ia = a.submit(c, sa);
            f.observe(c, ia);
            if (!twin) continue;
            const OrderId ib = b.submit(c, sb);
            REQUIRE(ia == ib);
            REQUIRE(sa.events == sb.events);
            REQUIRE(a.state_hash() == b.state_hash());
        }
        CHECK(twin);
        CHECK(saved(a) == saved(b));
    }
}

TEST_CASE("save/load keeps symbol specs, phase, last trade and queue order") {
    scn::Rig r;
    for (const char* c : {"B 5@100 o1 g2 cn", "B 3@100 o2", "S 2@100 o3", "S 9@104 o4"}) r.run(c);
    Engine e({16});
    e.load(saved(r.eng));
    CHECK(e.book(1).last_trade_px() == 100);
    CHECK(e.book(1).phase() == Phase::Continuous);
    CHECK(e.book(1).queue_ahead(2) == 3);
    CHECK(e.order(1) == r.eng.order(1));
    VectorSink s;
    e.submit(scn::parse("S 1@100 o5 g2 cn", 1), s);  // STP group survived: the taker meets order 1 of group 2
    REQUIRE(s.events.size() == 2);
    CHECK(scn::fmt(s.events[1]) == "C#5 1 Stp");
}

TEST_CASE("every strict prefix and any trailing byte is rejected, and the target engine is unchanged") {
    scn::Rig r;
    for (const char* c : {"B 5@100 o1", "B 3@99 o2", "S 9@104 o4"}) r.run(c);
    const auto bytes = saved(r.eng);
    Engine target = fresh();
    VectorSink s;
    target.submit(scn::parse("B 7@90 o1", 1), s);
    const auto before = target.state_hash();
    for (std::size_t n = 0; n < bytes.size(); ++n)
        REQUIRE_THROWS_AS(target.load(std::span(bytes).first(n)), std::invalid_argument);
    auto longer = bytes;
    longer.push_back(std::byte{0});
    CHECK_THROWS_AS(target.load(longer), std::invalid_argument);
    CHECK(target.state_hash() == before);
}

TEST_CASE("every order state survives save/load: phases, stops, pending cascade, pegs, icebergs, auction queue") {
    for (std::uint64_t seed = 1; seed <= 10; ++seed) {
        auto rng = core::make_stream(seed, 8, core::RngPurpose::TestData);
        Engine a({1u << 12}), b({1u << 12});
        for (const auto& s : flow::full_specs()) a.add_symbol(s);
        flow::FullFlow f(seed);
        bool twin = false;
        std::int64_t next_swap = rng.uniform_int(1, 200);
        for (std::int64_t i = 0; i < 6000; ++i) {
            if (i == next_swap) {
                const auto bytes = saved(a);
                Engine loaded({1u << 12});
                loaded.load(bytes);
                REQUIRE(loaded.state_hash() == a.state_hash());
                REQUIRE(saved(loaded) == bytes);
                for (SymbolId s = 1; s <= 3; ++s) {
                    REQUIRE(check_invariants(loaded, s).ok);
                    REQUIRE(loaded.book(s).phase() == a.book(s).phase());
                }
                b = std::move(loaded);
                twin = true;
                next_swap += rng.uniform_int(1, 200);
            }
            const Command c = f.next(i);
            VectorSink sa, sb;
            const OrderId ia = a.submit(c, sa);
            f.observe(c, ia);
            if (!twin) continue;
            REQUIRE(b.submit(c, sb) == ia);
            REQUIRE(sa.events == sb.events);
            REQUIRE(a.state_hash() == b.state_hash());
        }
        CHECK(twin);
        CHECK(saved(a) == saved(b));
    }
}

TEST_CASE("single-bit corruption of a snapshot with every order state is rejected or consistent, and stays usable") {
    scn::Rig r;
    for (const char* c : {"B 5@99 o1", "S 5@101 o2", "S 30@102 d5 o3", "BS 2 ^105 o4", "SL 2@90 ^95 o4", "BP 3 pri+0 o5",
                          "SP 3 mid+0 o5"})
        r.run(c);
    r.run("X o2 #2");
    r.run("PH 2");
    r.run("BM 3 o6");
    const auto bytes = saved(r.eng);
    int loaded = 0;
    for (std::size_t bit = 0; bit < bytes.size() * 8; ++bit) {
        auto m = bytes;
        m[bit / 8] ^= static_cast<std::byte>(1 << (bit % 8));
        Engine e({64});
        try {
            e.load(m);
        } catch (const std::invalid_argument&) {
            continue;
        }
        ++loaded;
        VectorSink s;
        for (const char* c : {"PH 3", "S 4@99 o7", "B 40@103 o8"}) e.submit(scn::parse(c, 1), s);
        const auto rep = check_invariants(e, 1);
        if (rep.what != "unknown symbol") CHECK_MESSAGE(rep.ok, "bit " << bit << ": " << rep.what);
    }
    CHECK(loaded > 0);
}

TEST_CASE("a snapshot with more orders than the pool holds is rejected") {
    scn::Rig r;
    for (const char* c : {"B 5@100 o1", "B 3@99 o2", "S 9@104 o4"}) r.run(c);
    Engine small({2});
    CHECK_THROWS_AS(small.load(saved(r.eng)), std::invalid_argument);
}

TEST_CASE("single-bit corruption either throws or yields an engine whose invariants hold") {
    scn::Rig r;
    for (const char* c : {"B 5@100 o1", "B 3@100 o2", "B 2@98 o3", "S 9@104 o4", "S 1@103 o5"}) r.run(c);
    const auto bytes = saved(r.eng);
    int loaded = 0, rejected = 0;
    for (std::size_t bit = 0; bit < bytes.size() * 8; ++bit) {
        auto m = bytes;
        m[bit / 8] ^= static_cast<std::byte>(1 << (bit % 8));
        Engine e({64});
        try {
            e.load(m);
        } catch (const std::invalid_argument&) {
            ++rejected;
            continue;
        }
        ++loaded;
        for (SymbolId s = 1; s <= 1; ++s) {
            const auto rep = check_invariants(e, s);
            if (e.book(s).phase() != Phase::Closed || rep.what != "unknown symbol") {
                CHECK_MESSAGE((rep.ok || rep.what == "unknown symbol"), "bit " << bit << ": " << rep.what);
            }
        }
    }
    CHECK(loaded > 0);
    CHECK(rejected > 0);
}
