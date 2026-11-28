// Replay + snapshot protocol with the KV state machine (integration scenario I-1 at the unit level, D-20).
#include <qc/test.hpp>

#include <cstring>

#include "jtest.hpp"
#include "meridian/core/crc32c.hpp"
#include "meridian/core/hash.hpp"
#include "meridian/journal/replay.hpp"

using namespace jt;
using meridian::core::make_stream;
using meridian::core::RngPurpose;

namespace {
struct Cmd {
    KvStateMachine::Op op;
    std::uint64_t key;
    std::int64_t value;
};
std::vector<Cmd> gen_cmds(int n, std::uint64_t seed) {
    auto rs = make_stream(seed, 0, RngPurpose::TestData);
    std::vector<Cmd> v;
    for (int i = 0; i < n; ++i) {
        const auto o = rs.uniform_int(0, 9);
        v.push_back({o < 5 ? KvStateMachine::Set : o < 8 ? KvStateMachine::Add : KvStateMachine::Erase,
                     static_cast<std::uint64_t>(rs.uniform_int(0, 999)), rs.uniform_int(-1000000, 1000000)});
    }
    return v;
}
Options opts(const std::string& d) {
    Options o;
    o.dir = d;
    o.segment_bytes = 1 << 18;
    return o;
}
void write_cmds(const std::string& dir, const std::vector<Cmd>& cmds) {
    auto w = Writer::open(opts(dir));
    REQUIRE(w.has_value());
    for (const Cmd& c : cmds) {
        const auto p = KvStateMachine::encode(c.op, c.key, c.value);
        REQUIRE(w->append(KvStateMachine::kType, KvStateMachine::kVer, 0, std::span<const std::byte>(p.data(), p.size())) != 0);
    }
}
// Applies commands to a state machine directly (no journal): the independent implementation for D-20.
void apply_direct(KvStateMachine& sm, const std::vector<Cmd>& cmds, std::size_t from, std::size_t to) {
    for (std::size_t i = from; i < to; ++i) {
        const auto p = KvStateMachine::encode(cmds[i].op, cmds[i].key, cmds[i].value);
        sm.apply(RecordView{KvStateMachine::kType, 1, i + 1, 0, std::span<const std::byte>(p.data(), p.size())});
    }
}
}  // namespace

TEST_CASE("KvStateMachine semantics: set, add (wrapping), erase, ignored records") {
    KvStateMachine sm;
    const auto ap = [&](std::uint16_t type, KvStateMachine::Op op, std::uint64_t k, std::int64_t v) {
        const auto p = KvStateMachine::encode(op, k, v);
        sm.apply(RecordView{type, 1, 1, 0, std::span<const std::byte>(p.data(), p.size())});
    };
    ap(1, KvStateMachine::Set, 5, 10);
    ap(1, KvStateMachine::Add, 5, 7);
    ap(1, KvStateMachine::Add, 6, -3);  // add to a missing key starts from 0
    CHECK(sm.data().at(5) == 17);
    CHECK(sm.data().at(6) == -3);
    ap(1, KvStateMachine::Set, 9, std::numeric_limits<std::int64_t>::max());
    ap(1, KvStateMachine::Add, 9, 1);
    CHECK(sm.data().at(9) == std::numeric_limits<std::int64_t>::min());  // two's complement wrap, no UB
    ap(1, KvStateMachine::Erase, 5, 0);
    CHECK(sm.data().count(5) == 0);
    ap(2, KvStateMachine::Set, 1, 1);  // other record type: ignored
    CHECK(sm.data().count(1) == 0);
    CHECK(sm.applied() == 6);  // set, add, add, set, add, erase
    CHECK(sm.ignored() == 1);
    const std::byte junk[3]{};
    sm.apply(RecordView{1, 1, 1, 0, std::span<const std::byte>(junk, 3)});  // wrong size
    CHECK(sm.ignored() == 2);
}

TEST_CASE("state_hash equals FNV-1a over the documented field sequence (independent computation)") {
    KvStateMachine sm;
    auto le = [](Bytes& b, std::uint64_t v) {
        for (int i = 0; i < 8; ++i) b.push_back(static_cast<std::byte>((v >> (8 * i)) & 0xFF));
    };
    Bytes empty;
    le(empty, 0);
    le(empty, 0);
    le(empty, 0);
    CHECK(sm.state_hash() == meridian::core::fnv1a64(sp(empty)));
    apply_direct(sm, {{KvStateMachine::Set, 9, -1}, {KvStateMachine::Set, 2, 5}, {KvStateMachine::Set, 2, 6}}, 0, 3);
    Bytes b;
    le(b, 3);  // applied
    le(b, 0);  // ignored
    le(b, 2);  // size
    le(b, 2);
    le(b, 6);
    le(b, 9);
    le(b, static_cast<std::uint64_t>(-1));
    CHECK(sm.state_hash() == meridian::core::fnv1a64(sp(b)));  // exact: keys in ascending order
}

TEST_CASE("save/load round trip and malformed state is rejected") {
    KvStateMachine a;
    const auto cmds = gen_cmds(5000, 7);
    apply_direct(a, cmds, 0, cmds.size());
    Bytes s;
    a.save(s);
    KvStateMachine b;
    b.load(sp(s));
    CHECK(b.state_hash() == a.state_hash());
    CHECK(b.data() == a.data());
    CHECK(b.applied() == a.applied());
    CHECK_THROWS_AS(b.load(std::span<const std::byte>(s.data(), 10)), std::invalid_argument);
    CHECK_THROWS_AS(b.load(std::span<const std::byte>(s.data(), s.size() - 1)), std::invalid_argument);
    Bytes dup = s;
    if (a.data().size() >= 2) {  // make key[1] == key[0]
        std::memcpy(dup.data() + 24 + 16, dup.data() + 24, 8);
        CHECK_THROWS_AS(b.load(sp(dup)), std::invalid_argument);
    }
    CHECK(b.state_hash() == a.state_hash());  // a failed load leaves the state untouched
}

TEST_CASE("replay twice into fresh state machines gives equal state_hash, equal to live and to direct application (D-20)") {
    TmpDir d("rp_twice");
    const auto cmds = gen_cmds(100000, 11);
    write_cmds(d.path, cmds);
    KvStateMachine live;
    apply_direct(live, cmds, 0, cmds.size());
    auto r = Reader::open(d.path);
    REQUIRE(r.has_value());
    KvStateMachine s1, s2;
    const ReplayResult a = replay(*r, s1);
    const ReplayResult b = replay(*r, s2);  // same reader again: replay repositions itself
    CHECK(a.records == 100000);
    CHECK(a.first == 1);
    CHECK(a.last == 100000);
    CHECK(a.state_hash == b.state_hash);
    CHECK(a.state_hash == s1.state_hash());
    CHECK(a.state_hash == live.state_hash());
    CHECK(s1.data() == live.data());
}

TEST_CASE("snapshot at seq s, then replay (s, end] gives the full-replay hash, for 20 values of s") {
    TmpDir d("rp_snap");
    const auto cmds = gen_cmds(20000, 13);
    write_cmds(d.path, cmds);
    auto r = Reader::open(d.path);
    KvStateMachine full;
    const ReplayResult fr = replay(*r, full);
    std::vector<Seq> points{0, 1, 2, 7, 100, 999, 1000, 2500, 4096, 5000, 7777, 10000, 12345, 15000, 17000, 19000, 19999, 20000};
    auto rs = make_stream(13, 1, RngPurpose::TestData);
    while (points.size() < 20) points.push_back(static_cast<Seq>(rs.uniform_int(1, 20000)));
    TmpDir snapdir("rp_snap_files");
    for (const Seq s : points) {
        KvStateMachine head;
        if (s > 0) replay(*r, head, 1, s);
        const Snapshot snap = take_snapshot(head, s);
        const std::string path = snapdir.path + "/snap-" + std::to_string(s) + ".bin";
        write_snapshot(path, snap);
        const auto back = read_snapshot(path);
        REQUIRE(back.has_value());
        CHECK(back->at == s);
        CHECK(back->state_hash == snap.state_hash);
        KvStateMachine tail;
        tail.load(sp(back->state));
        CHECK(tail.state_hash() == back->state_hash);  // load restores exactly the hashed state
        const ReplayResult tr = replay(*r, tail, s + 1);
        CHECK(tr.records == 20000 - s);
        CHECK(tr.state_hash == fr.state_hash);
        CHECK(tail.data() == full.data());
    }
    // replay [k1, k2] after loading snapshot k1-1 equals the head replay up to k2
    KvStateMachine head, mid, ref;
    replay(*r, head, 1, 5000);
    const Snapshot snap = take_snapshot(head, 5000);
    mid.load(sp(snap.state));
    const ReplayResult m = replay(*r, mid, 5001, 12000);
    const ReplayResult x = replay(*r, ref, 1, 12000);
    CHECK(m.records == 7000);
    CHECK(m.first == 5001);
    CHECK(m.last == 12000);
    CHECK(m.state_hash == x.state_hash);
    // from beyond the end applies nothing
    KvStateMachine none;
    CHECK(replay(*r, none, 20001).records == 0);
    CHECK(replay(*r, none, 99999999).records == 0);
}

TEST_CASE("snapshot files: corruption, truncation and absence are detected") {
    TmpDir d("rp_snapfile");
    KvStateMachine sm;
    const auto cmds = gen_cmds(300, 17);
    apply_direct(sm, cmds, 0, cmds.size());
    const std::string p = d.path + "/s.bin";
    write_snapshot(p, take_snapshot(sm, 300));
    CHECK_FALSE(fs::exists(p + ".tmp"));
    REQUIRE(read_snapshot(p).has_value());
    CHECK_FALSE(read_snapshot(d.path + "/missing.bin").has_value());
    const Bytes good = read_file(p);
    for (std::size_t i = 0; i < good.size(); i += 17) {  // flip one bit at many positions
        Bytes b = good;
        b[i] ^= std::byte{0x04};
        write_file(p, b);
        CHECK_FALSE(read_snapshot(p).has_value());
    }
    for (const std::size_t n : {std::size_t{0}, std::size_t{5}, std::size_t{31}, good.size() - 1}) {
        write_file(p, Bytes(good.begin(), good.begin() + static_cast<std::ptrdiff_t>(n)));
        CHECK_FALSE(read_snapshot(p).has_value());
    }
    write_file(p, good);
    CHECK(read_snapshot(p).has_value());
}

TEST_CASE("replay stops at the first record past `to` and tolerates other record types") {
    TmpDir d("rp_types");
    {
        auto w = Writer::open(opts(d.path));
        for (int i = 1; i <= 10; ++i) {
            const auto p = KvStateMachine::encode(KvStateMachine::Set, static_cast<std::uint64_t>(i), i);
            const std::uint16_t type = i % 4 == 0 ? 99 : KvStateMachine::kType;
            w->append(type, 1, 0, std::span<const std::byte>(p.data(), p.size()));
        }
    }
    auto r = Reader::open(d.path);
    KvStateMachine sm;
    const ReplayResult res = replay(*r, sm, 2, 9);
    CHECK(res.records == 8);
    CHECK(res.first == 2);
    CHECK(res.last == 9);
    CHECK(sm.ignored() == 2);  // seq 4 and 8
    CHECK(sm.data().size() == 6);
}
