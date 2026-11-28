// mer_bench_core [--quick] [--out FILE] : SPSC hop, crc32c, pool, merger, FNV. Rows go to FILE (default
// bench_core.csv in the working directory) and stdout.
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "meridian/core/bench.hpp"
#include "meridian/core/arena.hpp"
#include "meridian/core/crc32c.hpp"
#include "meridian/core/hash.hpp"
#include "meridian/core/merge.hpp"
#include "meridian/core/spsc_ring.hpp"

using namespace meridian::core;

namespace {
std::string g_out = "bench_core.csv";
double g_scale = 1.0;

void report(const char* name, const BenchStats& s) {
    std::printf("%-14s p50=%9.2f ns  p90=%9.2f  p99=%9.2f  %9.2f Mops/s  (%lld x %lld)\n", name, s.ns_per_op_p50,
                s.ns_per_op_p90, s.ns_per_op_p99, s.mops, static_cast<long long>(s.batches),
                static_cast<long long>(s.batch_size));
    bench_write_csv(g_out, name, s);
}
std::int64_t nb(std::int64_t n) { return std::max<std::int64_t>(5, static_cast<std::int64_t>(static_cast<double>(n) * g_scale)); }

// Producer and consumer ping a counter through a ring in batches of 64: the timed thread pushes 64 items and then
// waits for the consumer to have drained them all, so one batch covers 64 pushes plus the cross-core hand-over.
BenchStats bench_spsc_hop() {
    SpscRing<std::uint64_t> ring(1024);
    std::atomic<std::uint64_t> consumed{0};
    std::atomic<bool> stop{false};
    std::thread consumer([&] {
        std::uint64_t v, n = 0;
        while (!stop.load(std::memory_order_relaxed)) {
            if (ring.try_pop(v)) consumed.store(++n, std::memory_order_release);
        }
    });
    std::uint64_t sent = 0;
    const BenchStats s = bench_batched(
        [&](std::int64_t b) {
            for (std::int64_t i = 0; i < b; ++i) {
                while (!ring.try_push(sent)) {}
                ++sent;
            }
            while (consumed.load(std::memory_order_acquire) != sent) {}
        },
        64, nb(20000), 2000);
    stop.store(true);
    consumer.join();
    return s;
}
}  // namespace

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--quick")) g_scale = 0.1;
        else if (!std::strcmp(argv[i], "--out") && i + 1 < argc) g_out = argv[++i];
    }
    bench_truncate_csv(g_out);

    report("spsc_hop_b64", bench_spsc_hop());

    {  // crc32c over 4 KiB; ns_per_op is ns per 4 KiB buffer
        std::vector<std::byte> buf(4096);
        for (std::size_t i = 0; i < buf.size(); ++i) buf[i] = static_cast<std::byte>(i * 31u + 7u);
        std::uint32_t acc = 0;
        const BenchStats s = bench_batched(
            [&](std::int64_t b) {
                for (std::int64_t i = 0; i < b; ++i) acc = crc32c(buf, acc);
                bench_keep(acc);
            },
            256, nb(2000), 200);
        report("crc32c_4k", s);
        std::printf("               crc32c throughput: %.2f GB/s\n", 4096.0 / s.ns_per_op_p50);
    }
    {  // pool acquire + release
        Pool<std::uint64_t> pool(1024);
        const BenchStats s = bench_batched(
            [&](std::int64_t b) {
                for (std::int64_t i = 0; i < b; ++i) {
                    const auto idx = pool.acquire();
                    pool[idx] = static_cast<std::uint64_t>(i);
                    bench_keep(pool[idx]);
                    pool.release(idx);
                }
            },
            4096, nb(5000), 200);
        report("pool_acq_rel", s);
    }
    {  // merger: push one item per source then pop one (3 sources, steady state)
        DeterministicMerger<std::uint64_t> m(3);
        std::int64_t ts = 0;
        std::uint64_t seq = 0, out = 0;
        for (std::uint32_t s = 0; s < 3; ++s) m.push(s, {ts++, s, seq++}, 0);
        std::uint32_t src = 0;
        const BenchStats s = bench_batched(
            [&](std::int64_t b) {
                for (std::int64_t i = 0; i < b; ++i) {
                    m.push(src, {ts++, src, seq++}, static_cast<std::uint64_t>(i));
                    src = (src + 1) % 3;
                    while (m.pop_ready(out)) bench_keep(out);
                }
            },
            2048, nb(2000), 100);
        report("merge_pop", s);
    }
    {  // FNV-1a over 64 bytes
        std::byte buf[64];
        for (std::size_t i = 0; i < 64; ++i) buf[i] = static_cast<std::byte>(i);
        std::uint64_t h = kFnvOffset;
        const BenchStats s = bench_batched(
            [&](std::int64_t b) {
                for (std::int64_t i = 0; i < b; ++i) h = fnv1a64(buf, h);
                bench_keep(h);
            },
            2048, nb(2000), 100);
        report("fnv_64b", s);
    }
    return 0;
}
