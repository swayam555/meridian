// I-10: a child process runs Sequencer + journal over 1e5 commands, writes (seq, state hash) checkpoints every 1000
// commands to a side file with fsync, and is SIGKILLed at 5 seeded points; also the last segment is truncated at 7
// seeded byte offsets. Recovery always returns a prefix whose replay matches the recorded checkpoint. Power loss is out
// of scope: the page cache survives a process kill.
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdio>
#include <map>

#include "../../libs/exchange/apps/full_flow.hpp"
#include "itest.hpp"
#include "meridian/gateway/sequencer.hpp"
#include "meridian/journal/format.hpp"
#include "meridian/journal/reader.hpp"
#include "meridian/journal/recovery.hpp"
#include "meridian/journal/replay.hpp"
#include "meridian/journal/writer.hpp"

using namespace meridian;
namespace fs = std::filesystem;

namespace {
constexpr std::int64_t kCommands = 100'000;
constexpr exchange::EngineConfig kEngine{1u << 14};

journal::Options options(const std::string& dir) {
    journal::Options o;
    o.dir = dir;
    o.segment_bytes = 1 << 20;
    return o;
}

// Runs the command stream. Kills itself after `kill_at` commands (0: never).
void produce(const std::string& wal_dir, const std::string& side, std::int64_t kill_at) {
    auto wal = journal::Writer::open(options(wal_dir));
    if (!wal) ::_exit(3);
    exchange::Engine engine(kEngine);
    gateway::Sequencer seq(engine, &*wal);
    for (const auto& s : exchange::flow::full_specs()) seq.add_symbol(s);
    exchange::flow::FullFlow flow(77);
    const int fd = ::open(side.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd < 0) ::_exit(3);
    for (std::int64_t i = 0; i < kCommands; ++i) {
        const auto c = flow.next(1000 + 10 * i);
        flow.observe(c, seq.submit(c));
        if ((i + 1) % 1000 == 0) {
            char line[64];
            const int n = std::snprintf(line, sizeof line, "%llu %llu\n", static_cast<unsigned long long>(wal->next_seq() - 1),
                                        static_cast<unsigned long long>(engine.state_hash()));
            if (::write(fd, line, static_cast<std::size_t>(n)) != n || ::fsync(fd) != 0) ::_exit(3);
        }
        if (i + 1 == kill_at) ::raise(SIGKILL);
    }
    ::close(fd);
}

std::map<Seq, std::uint64_t> checkpoints(const std::string& side) {
    std::map<Seq, std::uint64_t> m;
    std::FILE* f = std::fopen(side.c_str(), "r");
    if (!f) return m;
    unsigned long long s = 0, h = 0;
    while (std::fscanf(f, "%llu %llu", &s, &h) == 2) m[s] = h;
    std::fclose(f);
    return m;
}

// Replays the recovered journal: every checkpoint inside the prefix must match. Returns the number checked.
std::size_t verify_prefix(const std::string& wal, const std::map<Seq, std::uint64_t>& cps, Seq last) {
    auto reader = journal::Reader::open(wal);
    REQUIRE(reader.has_value());
    exchange::Engine e(kEngine);
    gateway::Sequencer sm(e, nullptr);
    std::size_t checked = 0;
    Seq at = 0;
    for (const auto& [seq, hash] : cps) {
        if (seq > last) break;
        journal::replay(*reader, sm, at + 1, seq);
        at = seq;
        CHECK(sm.state_hash() == hash);
        ++checked;
    }
    return checked;
}
}  // namespace

TEST_CASE("I-10: 5 SIGKILLs and 7 truncations recover a committed prefix") {
    const itest::Scratch dir("i10");
    auto rng = core::make_stream(10, 0, core::RngPurpose::TestData);
    std::size_t checked = 0;
    core::StateHasher h;
    for (int k = 0; k < 5; ++k) {
        const std::string wal = dir.path + "/kill" + std::to_string(k), side = wal + ".checkpoints";
        const std::int64_t kill_at = rng.uniform_int(2000, kCommands - 1);
        const pid_t pid = ::fork();
        REQUIRE(pid >= 0);
        if (pid == 0) {
            ::alarm(60);
            produce(wal, side, kill_at);
            ::_exit(4);
        }
        int st = 0;
        REQUIRE(::waitpid(pid, &st, 0) == pid);
        REQUIRE(WIFSIGNALED(st));
        CHECK(WTERMSIG(st) == SIGKILL);
        const auto rep = journal::recover(wal);
        CHECK_FALSE(rep.had_crc_error);  // a process kill cannot damage committed bytes
        CHECK(rep.last_seq >= static_cast<Seq>(kill_at));
        const auto cps = checkpoints(side);
        REQUIRE_FALSE(cps.empty());
        CHECK(cps.rbegin()->first <= rep.last_seq);  // every checkpoint written is inside the recovered prefix
        checked += verify_prefix(wal, cps, rep.last_seq);
        h.u64(rep.last_seq);
        fs::remove_all(wal);
    }
    const std::string base = dir.path + "/torn", side = base + ".checkpoints";
    produce(base, side, 0);
    const auto cps = checkpoints(side);
    for (int k = 0; k < 7; ++k) {
        const std::string wal = dir.path + "/cut" + std::to_string(k);
        fs::copy(base, wal, fs::copy_options::recursive);
        std::string last_segment;
        for (const auto& f : fs::directory_iterator(wal))
            if (f.path().extension() == ".mjl") last_segment = std::max(last_segment, f.path().string());
        REQUIRE_FALSE(last_segment.empty());
        // Cut inside the written part of the segment: find its last non-zero byte first.
        std::FILE* f = std::fopen(last_segment.c_str(), "rb");
        REQUIRE(f != nullptr);
        std::int64_t used = 0, pos = 0;
        for (int ch = std::fgetc(f); ch != EOF; ch = std::fgetc(f), ++pos)
            if (ch != 0) used = pos + 1;
        std::fclose(f);
        const std::int64_t cut = rng.uniform_int(static_cast<std::int64_t>(journal::kSegmentHeaderBytes), used - 1);
        REQUIRE(::truncate(last_segment.c_str(), cut) == 0);
        const auto rep = journal::recover(wal);
        INFO("cut " << k << " at byte " << cut << " of " << used);
        CHECK(rep.records > 0);
        CHECK(rep.records == rep.last_seq);  // gapless prefix
        checked += verify_prefix(wal, cps, rep.last_seq);
        h.u64(rep.last_seq);
        fs::remove_all(wal);
    }
    std::printf("I-10: 5 SIGKILLs and 7 truncations, %zu checkpoint hashes verified\n", checked);
    CHECK(checked > 100);
    itest::write_digests("I-10", {{"recovered", h.digest()}});
}
