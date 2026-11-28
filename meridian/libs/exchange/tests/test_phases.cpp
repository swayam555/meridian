// WP-07 rule 10: the (phase, type, tif) table, 7 x 5 x 6, with the expectation written from the rule text.
#include <string>

#include "scenario_util.hpp"

using namespace scn;

namespace {
bool auction_phase(Phase p) {
    return p == Phase::PreOpen || p == Phase::OpeningAuction || p == Phase::PreClose || p == Phase::ClosingAuction;
}
Reject expected(Phase p, OrdType t, Tif f) {
    if (p == Phase::Closed || p == Phase::Halted) return Reject::WrongPhase;
    if (auction_phase(p) && (f == Tif::Ioc || f == Tif::Fok)) return Reject::WrongPhase;
    if (f == Tif::AtOpen && p != Phase::PreOpen && p != Phase::OpeningAuction) return Reject::WrongPhase;
    if (f == Tif::AtClose && p != Phase::PreClose && p != Phase::ClosingAuction) return Reject::WrongPhase;
    if ((t == OrdType::Stop || t == OrdType::StopLimit || t == OrdType::Peg) && f != Tif::Day && f != Tif::Gtc)
        return Reject::BadTifForType;
    return Reject::None;
}
Command order_of(OrdType t, Tif f) {
    Command c = parse("B 1@105 o3", 1);  // crosses the 105 ask, so Continuous IOC / FOK are fillable
    c.n.type = t;
    c.n.tif = f;
    if (t == OrdType::Market) c.n.px = kNoPx;
    if (t == OrdType::Stop || t == OrdType::StopLimit) c.n.stop_px = 110;
    if (t == OrdType::Peg) c.n.peg = PegRef::Primary;
    return c;
}
Command phase_of(Phase p) {
    Command c;
    c.kind = Command::Kind::Phase;
    c.p = {1, p};
    return c;
}
}  // namespace

TEST_CASE("orders accepted and rejected per rule 10 for every phase x type x tif") {
    int accepted = 0, cells = 0;
    for (int p = 0; p < 7; ++p)
        for (int t = 0; t < 5; ++t)
            for (int f = 0; f < 6; ++f) {
                Rig r;
                r.run("B 5@95 o1");
                r.run("S 5@105 o2");
                VectorSink s0, s1, s2;
                r.eng.submit(phase_of(static_cast<Phase>(p)), s0);
                r.ref.submit(phase_of(static_cast<Phase>(p)), s1);
                REQUIRE(s0.events == s1.events);
                const Command c = order_of(static_cast<OrdType>(t), static_cast<Tif>(f));
                const std::uint64_t before = r.eng.state_hash();
                VectorSink a, b;
                const OrderId ia = r.eng.submit(c, a), ib = r.ref.submit(c, b);
                const std::string cell = "phase " + std::to_string(p) + " type " + std::to_string(t) + " tif " + std::to_string(f);
                REQUIRE_MESSAGE(a.events == b.events, cell);
                REQUIRE(ia == ib);
                REQUIRE(!a.events.empty());
                const Reject want = expected(static_cast<Phase>(p), static_cast<OrdType>(t), static_cast<Tif>(f));
                if (want == Reject::None) {
                    CHECK_MESSAGE(a.events[0].kind == Event::Kind::Accepted, cell);
                    ++accepted;
                    // nothing trades while an auction is collecting
                    if (auction_phase(static_cast<Phase>(p)))
                        for (const Event& e : a.events) CHECK_MESSAGE(e.kind != Event::Kind::Trade, cell);
                } else {
                    CHECK_MESSAGE(a.events.size() == 1, cell);
                    CHECK_MESSAGE(a.events[0].reject == want, cell);
                    CHECK(ia == 0);
                    CHECK(r.eng.state_hash() == before);
                }
                CHECK(check_invariants(r.eng, 1).ok);
                ++cells;
            }
    CHECK(cells == 210);
    // Continuous: Limit and Market 4 tifs, the other three types Day/Gtc. PreOpen..: Limit/Market Day, Gtc and their
    // own auction tif (3), the others 2: 4 * (3 + 3 + 6) = 48, plus 14 in Continuous.
    CHECK(accepted == 62);
}

TEST_CASE("every phase transition is accepted and reported") {
    for (int a = 0; a < 7; ++a)
        for (int b = 0; b < 7; ++b) {
            Rig r;
            r.run("PH " + std::to_string(a));
            r.step("PH " + std::to_string(b), {("PH" + std::to_string(b)).c_str()});
            CHECK(static_cast<int>(r.eng.book(1).phase()) == b);
        }
    Rig r;
    r.step("PH 3 s9", {"R:UnknownSymbol"});
}

TEST_CASE("cancel is allowed in every phase; modify is not in Closed or Halted") {
    for (int p = 0; p < 7; ++p) {
        Rig r;
        r.run("B 5@95 o1");
        r.run("B 5@94 o1");
        r.run("PH " + std::to_string(p));
        const auto m = r.run("M o1 #2 3@94");
        CHECK(m.front() == ((p == 0 || p == 6) ? "R:WrongPhase#2" : "P#2 3@94"));
        CHECK(r.run("X o1 #1").front() == "C#1 5 User");
    }
}
