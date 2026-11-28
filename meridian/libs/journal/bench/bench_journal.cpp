// mer_bench_journal [--quick] [--out FILE]: append 64 B / 256 B / 1 KiB, append + flush per batch, replay 1e6 KV
// records. Journals live under ./bench_journal_tmp (the build directory, not a tmpfs) and are deleted afterwards.
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include "meridian/core/bench.hpp"
#include "meridian/journal/reader.hpp"
#include "meridian/journal/replay.hpp"
#include "meridian/journal/writer.hpp"

using namespace meridian;
using namespace meridian::journal;
namespace fs = std::filesystem;

namespace {
std::string g_out = "bench_journal.csv";
double g_scale = 1.0;
const std::string kDir = "bench_journal_tmp";

void report(const char* name, const core::BenchStats& s, double bytes_per_op) {
    std::printf("%-18s p50=%9.1f ns  p90=%9.1f  p99=%9.1f  %8.2f Mops/s  %8.1f MB/s  (%lld x %lld)\n", name,
                s.ns_per_op_p50, s.ns_per_op_p90, s.ns_per_op_p99, s.mops, s.mops * bytes_per_op,
                static_cast<long long>(s.batches), static_cast<long long>(s.batch_size));
    core::bench_write_csv(g_out, name, s);
}
std::int64_t nb(std::int64_t n) { return std::max<std::int64_t>(5, static_cast<std::int64_t>(static_cast<double>(n) * g_scale)); }

core::BenchStats bench_append(std::size_t payload, std::int64_t batch, std::int64_t batches, bool flush) {
    std::error_code ec;
    fs::remove_all(kDir, ec);
    Options o;
    o.dir = kDir;  // default 64 MiB segments
    auto w = Writer::open(o);
    const std::vector<std::byte> pl(payload, std::byte{0x5A});
    const core::BenchStats s = core::bench_batched(
        [&](std::int64_t b) {
            for (std::int64_t i = 0; i < b; ++i) core::bench_keep(w->append(1, 1, i, pl));
            if (flush) w->flush();
        },
        batch, batches, 2);
    w.reset();
    fs::remove_all(kDir, ec);
    return s;
}

core::BenchStats bench_replay(std::int64_t n) {
    std::error_code ec;
    fs::remove_all(kDir, ec);
    Options o;
    o.dir = kDir;
    {
        auto w = Writer::open(o);
        for (std::int64_t i = 0; i < n; ++i) {
            const auto p = KvStateMachine::encode(KvStateMachine::Add, static_cast<std::uint64_t>(i % 5000), i);
            w->append(KvStateMachine::kType, KvStateMachine::kVer, i, std::span<const std::byte>(p.data(), p.size()));
        }
    }
    auto r = Reader::open(kDir);
    const core::BenchStats s = core::bench_batched(
        [&](std::int64_t) {
            KvStateMachine sm;
            const ReplayResult res = replay(*r, sm);
            core::bench_keep(res.state_hash);
        },
        n, 7, 1);
    r.reset();
    fs::remove_all(kDir, ec);
    return s;
}
}  // namespace

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--quick") == 0) g_scale = 0.05;
        else if (std::strcmp(argv[i], "--out") == 0 && i + 1 < argc) g_out = argv[++i];
    }
    core::bench_truncate_csv(g_out);
    report("append_64b", bench_append(64, 1000, nb(600), false), 64);
    report("append_256b", bench_append(256, 1000, nb(400), false), 256);
    report("append_1k", bench_append(1024, 500, nb(300), false), 1024);
    report("append_flush_batch", bench_append(64, 1000, nb(600), true), 64);
    report("replay_1e6", bench_replay(1000000), 24);
    return 0;
}
