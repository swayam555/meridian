// I-1: 2e5 seeded commands (every order type, TIF and phase; 3 symbols) through gateway::Sequencer with a journal whose
// segments roll at 1 MiB. Replay equals the live engine, twice; snapshot plus tail equals full replay; a range replay
// after loading snapshot k1 equals the hash recorded live at k2. All exact.
#include <unistd.h>

#include <array>

#include "../../libs/exchange/apps/full_flow.hpp"
#include "itest.hpp"
#include "meridian/gateway/sequencer.hpp"
#include "meridian/journal/reader.hpp"
#include "meridian/journal/replay.hpp"
#include "meridian/journal/writer.hpp"

using namespace meridian;

TEST_CASE("I-1: journal replay, snapshots and range replay reproduce the live engine") {
    const itest::Scratch dir("i1");
    constexpr std::int64_t kCommands = 200'000;
    constexpr exchange::EngineConfig kEngine{1u << 14};
    const std::array<std::int64_t, 5> points = {1, 1000, 50'000, 150'000, kCommands};
    std::vector<journal::Snapshot> snaps;
    std::vector<std::uint64_t> live_at;
    std::uint64_t live = 0;
    {
        journal::Options opt;
        opt.dir = dir.path + "/wal";
        opt.segment_bytes = 1 << 20;
        auto wal = journal::Writer::open(opt);
        REQUIRE(wal.has_value());
        exchange::Engine engine(kEngine);
        gateway::Sequencer seq(engine, &*wal);
        for (const auto& s : exchange::flow::full_specs()) seq.add_symbol(s);
        exchange::flow::FullFlow flow(1001);
        for (std::int64_t i = 0; i < kCommands; ++i) {
            const auto c = flow.next(1000 + 10 * i);
            flow.observe(c, seq.submit(c));
            for (const std::int64_t p : points)
                if (p == i + 1) {
                    snaps.push_back(journal::take_snapshot(seq, wal->next_seq() - 1));
                    live_at.push_back(engine.state_hash());
                }
        }
        live = engine.state_hash();
        CHECK(wal->segment_count() > 10);
    }
    REQUIRE(snaps.size() == points.size());
    auto reader = journal::Reader::open(dir.path + "/wal");
    REQUIRE(reader.has_value());
    for (int pass = 0; pass < 2; ++pass) {  // (a), (b)
        exchange::Engine e(kEngine);
        gateway::Sequencer sm(e, nullptr);
        reader->rewind();
        CHECK(journal::replay(*reader, sm).state_hash == live);
    }
    for (std::size_t k = 0; k < snaps.size(); ++k) {  // (c)
        exchange::Engine e(kEngine);
        gateway::Sequencer sm(e, nullptr);
        sm.load(snaps[k].state);
        CHECK(sm.state_hash() == live_at[k]);
        reader->rewind();
        journal::replay(*reader, sm, snaps[k].at + 1);
        CHECK(sm.state_hash() == live);
    }
    for (std::size_t k = 0; k + 1 < snaps.size(); ++k) {  // (d)
        exchange::Engine e(kEngine);
        gateway::Sequencer sm(e, nullptr);
        sm.load(snaps[k].state);
        reader->rewind();
        journal::replay(*reader, sm, snaps[k].at + 1, snaps[k + 1].at);
        CHECK(sm.state_hash() == live_at[k + 1]);
    }
    itest::write_digests("I-1", {{"live_state_hash", live}});
}
