// I-1 at unit size: 1e5 commands (every order type, TIF and phase, 3 symbols) through the Sequencer with a journal,
// then replay into fresh engines: full, twice, and snapshot at 5 points plus the tail. All exact.
#include <qc/test.hpp>

#include <array>

#include "../../exchange/apps/full_flow.hpp"
#include "../apps/crowd.hpp"
#include "meridian/core/hash.hpp"
#include "meridian/exchange/codec.hpp"
#include "meridian/gateway/sequencer.hpp"
#include "meridian/journal/format.hpp"
#include "meridian/journal/replay.hpp"
#include "meridian/journal/writer.hpp"

using namespace meridian;
using namespace meridian::gateway;

namespace {
constexpr std::int64_t kCommands = 100'000;
constexpr exchange::EngineConfig kEngine{1u << 14};

struct EventDigest {
    core::StateHasher h;
    std::uint64_t n = 0;
    void operator()(const exchange::Event& e) {
        std::array<std::byte, exchange::kEventBytes> b{};
        exchange::encode_event(e, b);
        h.bytes(b);
        ++n;
    }
};
}  // namespace

TEST_CASE("journal replay reproduces the live engine; snapshot plus tail equals full replay") {
    const crowd::ScratchDir dir("seq");
    const std::array<Seq, 5> points = {1, 1000, 25'000, 75'000, 0 /* last */};
    std::vector<journal::Snapshot> snaps;
    std::uint64_t live_hash = 0;
    EventDigest live_events;
    Seq last = 0;
    std::uint64_t command_ends = 0;
    {
        journal::Options opt;
        opt.dir = dir.path;
        opt.segment_bytes = 1 << 20;  // forces many segment rolls
        auto wal = journal::Writer::open(opt);
        REQUIRE(wal.has_value());
        exchange::Engine engine(kEngine);
        Sequencer seq(engine, &*wal, [&](const exchange::Event& e) { live_events(e); }, [&] { ++command_ends; });
        for (const auto& s : exchange::flow::full_specs()) seq.add_symbol(s);
        exchange::flow::FullFlow flow(404);
        for (std::int64_t i = 0; i < kCommands; ++i) {
            const exchange::Command c = flow.next(1000 + 10 * i);
            flow.observe(c, seq.submit(c));
            const Seq at = wal->next_seq() - 1;
            for (std::size_t k = 0; k + 1 < points.size(); ++k)
                if (static_cast<std::int64_t>(points[k]) == i + 1) snaps.push_back(journal::take_snapshot(seq, at));
        }
        last = wal->next_seq() - 1;
        snaps.push_back(journal::take_snapshot(seq, last));
        live_hash = seq.state_hash();
        CHECK(wal->segment_count() > 10);
    }
    CHECK(command_ends == kCommands);
    CHECK(last == kCommands + 3);  // three symbol records
    CHECK(live_events.n > kCommands);
    REQUIRE(snaps.size() == points.size());

    auto reader = journal::Reader::open(dir.path);
    REQUIRE(reader.has_value());
    for (int pass = 0; pass < 2; ++pass) {  // replay twice
        exchange::Engine engine(kEngine);
        EventDigest events;
        Sequencer seq(engine, nullptr, [&](const exchange::Event& e) { events(e); });
        const auto res = journal::replay(*reader, seq);
        CHECK(res.records == last);
        CHECK(res.state_hash == live_hash);
        CHECK(events.n == live_events.n);
        CHECK(events.h.digest() == live_events.h.digest());
    }
    for (const journal::Snapshot& s : snaps) {
        exchange::Engine engine(kEngine);
        Sequencer seq(engine, nullptr);
        seq.load(s.state);
        CHECK(seq.state_hash() == s.state_hash);
        const auto res = journal::replay(*reader, seq, s.at + 1);
        CHECK(res.records == last - s.at);
        CHECK(seq.state_hash() == live_hash);
        std::vector<std::byte> resaved;
        seq.save(resaved);
        std::vector<std::byte> final_state = snaps.back().state;
        CHECK(resaved == final_state);  // ids and sequence counters too, not only the hash
    }
}

TEST_CASE("without a journal the sequencer is a plain engine; bad records are refused") {
    exchange::Engine engine(kEngine);
    Sequencer seq(engine, nullptr);
    seq.add_symbol(crowd::symbols(1)[0]);
    exchange::Command c;
    c.n.sym = 1, c.n.owner = 1, c.n.qty = 1, c.n.px = 100;
    CHECK(seq.submit(c) == 1);
    CHECK_THROWS_AS(seq.add_symbol(crowd::symbols(1)[0]), std::invalid_argument);
    std::array<std::byte, 8> junk{};
    journal::RecordView r;
    r.type = kRecordCommand, r.ver = kRecordVersion, r.payload = junk;
    CHECK_THROWS_AS(seq.apply(r), std::invalid_argument);
    r.type = kRecordSymbol;
    CHECK_THROWS_AS(seq.apply(r), std::invalid_argument);
    r.type = 99;
    seq.apply(r);  // ignored
}

TEST_CASE("a record the journal refuses never reaches the engine") {
    const crowd::ScratchDir dir("full");
    journal::Options opt;
    opt.dir = dir.path;
    opt.segment_bytes = journal::kMinSegmentBytes;  // too small for a command record
    auto wal = journal::Writer::open(opt);
    REQUIRE(wal.has_value());
    exchange::Engine engine(kEngine);
    Sequencer seq(engine, &*wal);
    engine.add_symbol(crowd::symbols(1)[0]);
    const std::uint64_t before = engine.state_hash();
    exchange::Command c;
    c.n.sym = 1, c.n.owner = 1, c.n.qty = 1, c.n.px = 100;
    CHECK_THROWS_AS(seq.submit(c), std::runtime_error);
    CHECK(engine.state_hash() == before);
}
