// WP-05 rejected stops, pegs, icebergs, AtOpen/AtClose and auction phases with Unsupported. WP-07 implements them;
// what is left of Unsupported (peg icebergs, modifying a stop, out-of-range enums) must still leave state unchanged.
#include "scenario_util.hpp"

using namespace scn;

namespace {
void expect_reject(Engine& e, Command c, Reject want, const char* what) {
    const std::uint64_t h = e.state_hash();
    VectorSink s;
    const OrderId id = e.submit(c, s);
    CHECK_MESSAGE(id == 0, what);
    REQUIRE_MESSAGE(s.events.size() == 1, what);
    CHECK_MESSAGE(s.events[0].kind == Event::Kind::Rejected, what);
    CHECK_MESSAGE(s.events[0].reject == want, what);
    CHECK_MESSAGE(e.state_hash() == h, what);
    CHECK_MESSAGE(check_invariants(e, 1).ok, what);
}
}  // namespace

TEST_CASE("what is still Unsupported leaves the state hash unchanged") {
    Rig r;
    r.run("B 5@99 o1");
    r.run("S 5@101 o2");
    Engine& e = r.eng;
    Command c = parse("BP 10 pri+0 d5 o3", 1);
    expect_reject(e, c, Reject::Unsupported, "peg iceberg");
    c = parse("B 5@100 o3", 1);
    c.n.type = static_cast<OrdType>(9);
    expect_reject(e, c, Reject::Unsupported, "type out of range");
    c = parse("B 5@100 o3", 1);
    c.n.tif = static_cast<Tif>(9);
    expect_reject(e, c, Reject::Unsupported, "tif out of range");
    c = parse("PH 3", 1);
    c.p.sym = 1;
    c.p.phase = static_cast<Phase>(9);
    expect_reject(e, c, Reject::Unsupported, "phase out of range");
    r.book("5@99", "5@101");
}

TEST_CASE("former WP-05 Unsupported cases are now validated or accepted") {
    Rig r;
    r.step("B 5@100 atopen o3", {"R:WrongPhase"});
    r.step("B 5@100 atclose o3", {"R:WrongPhase"});
    r.step("BS 5 o3", {"R:BadPx"});
    r.step("BL 5@100 o3", {"R:BadPx"});
    r.step("BP 5 o3", {"R:BadPx"});
    r.step("B 5@100 d2 o3", {"A#1 B 5@100 o3"});
    r.step("B 5@90 d5 o3", {"A#2 B 5@90 o3"});  // display == qty is a plain order
    for (const int p : {0, 1, 2, 4, 5, 6, 3}) r.run("PH " + std::to_string(p));
    CHECK(r.eng.book(1).phase() == Phase::Continuous);
}

TEST_CASE("an unknown symbol still takes precedence") {
    Rig r;
    Command c = parse("BP 10 pri+0 d5 o3", 1);
    VectorSink s;
    r.eng.submit(c, s);
    CHECK(s.events.at(0).reject == Reject::Unsupported);
    c.n.sym = 9;
    VectorSink s2;
    r.eng.submit(c, s2);
    CHECK(s2.events.at(0).reject == Reject::UnknownSymbol);
}

TEST_CASE("SetPhase Continuous on a continuous book is a no-op and reported") {
    Rig r;
    r.step("PH 3", {"PH3"});
    r.run("B 5@100 o1");
    r.step("PH 3", {"PH3"});
    r.book("5@100", "-");
}

TEST_CASE("a rejected command in the middle of a run does not disturb later behaviour") {
    Rig a, b;
    for (const char* c : {"B 5@100 o1", "S 3@100 o2", "B 4@99 o3"}) a.run(c), b.run(c);
    const Command bad = parse("BP 10 pri+0 d5 o3", 1);
    VectorSink s;
    a.eng.submit(bad, s);
    a.ref.submit(bad, s);
    for (const char* c : {"S 9@98 o4", "B 2@101 o5"}) {
        const auto ea = a.run(c);
        const auto eb = b.run(c);
        CHECK(ea == eb);
    }
    CHECK(a.eng.state_hash() == b.eng.state_hash());
}
