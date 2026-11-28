// mer_bench_feed [--quick] [--out FILE]: ITCH decode / encode throughput and L3 builder apply rate over a message mix
// produced by a seeded engine session. 1e7 decodes in a full run (1/10 with --quick).
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "../apps/session.hpp"
#include "meridian/core/bench.hpp"

using namespace meridian;
using namespace meridian::feed;

namespace {
struct Sum final : Handler {
    std::uint64_t v = 0;
    void on_add(const AddOrder& m) override { v += m.ref + m.shares + m.px4; }
    void on_executed(const OrderExecuted& m) override { v += m.ref + m.shares; }
    void on_cancel(const OrderCancel& m) override { v += m.ref + m.shares; }
    void on_delete(const OrderDelete& m) override { v += m.ref; }
    void on_replace(const OrderReplace& m) override { v += m.new_ref + m.px4; }
};

// Keeps the decoded messages so that encoding can be timed on realistic values.
struct Collect final : Handler {
    std::vector<AddOrder> a;
    std::vector<OrderExecuted> e;
    std::vector<OrderCancel> x;
    std::vector<OrderDelete> d;
    std::vector<OrderReplace> u;
    std::vector<std::uint8_t> order;
    void on_add(const AddOrder& m) override { a.push_back(m), order.push_back(0); }
    void on_executed(const OrderExecuted& m) override { e.push_back(m), order.push_back(1); }
    void on_cancel(const OrderCancel& m) override { x.push_back(m), order.push_back(2); }
    void on_delete(const OrderDelete& m) override { d.push_back(m), order.push_back(3); }
    void on_replace(const OrderReplace& m) override { u.push_back(m), order.push_back(4); }
};

void row(const std::string& out, const char* name, const core::BenchStats& s) {
    std::printf("%-18s p50=%7.2f ns  p90=%7.2f  p99=%7.2f  %8.2f M msg/s\n", name, s.ns_per_op_p50, s.ns_per_op_p90,
                s.ns_per_op_p99, s.mops);
    core::bench_write_csv(out, name, s);
}
}  // namespace

int main(int argc, char** argv) {
    std::string out = "bench_feed.csv";
    bool quick = false;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--quick")) quick = true;
        else if (!std::strcmp(argv[i], "--out") && i + 1 < argc) out = argv[++i];
    }
    constexpr std::int64_t kBatch = 8192;
    const std::int64_t batches = quick ? 122 : 1221, warm = batches / 10 + 1;  // 1e7 decodes in a full run
    const std::size_t want = quick ? 200'000 : 1'000'000;

    // The wire stream: concatenated messages plus their offsets.
    std::vector<std::byte> bytes;
    std::vector<std::size_t> at;
    {
        session::Session s(77, [&](std::span<const std::byte> m) {
            at.push_back(bytes.size());
            bytes.insert(bytes.end(), m.begin(), m.end());
        });
        while (at.size() < want) s.step();
    }
    const std::size_t n = at.size();
    at.push_back(bytes.size());
    core::bench_truncate_csv(out);

    Sum sum;
    std::size_t i = 0;
    row(out, "itch_decode_mix", core::bench_batched(
                                    [&](std::int64_t b) {
                                        for (std::int64_t k = 0; k < b; ++k) {
                                            decode_one(std::span(bytes).subspan(at[i]), sum);
                                            if (++i == n) i = 0;
                                        }
                                        core::bench_keep(sum.v);
                                    },
                                    kBatch, batches, warm));

    Collect c;
    for (std::size_t k = 0; k < n; ++k) decode_one(std::span(bytes).subspan(at[k]), c);
    std::array<std::byte, kMaxMessageBytes> buf{};
    std::size_t j = 0, next[5] = {};
    row(out, "itch_encode_mix", core::bench_batched(
                                    [&](std::int64_t b) {
                                        for (std::int64_t k = 0; k < b; ++k) {
                                            const std::uint8_t t = c.order[j];
                                            const std::size_t q = next[t]++;
                                            switch (t) {
                                                case 0: encode(c.a[q], buf); break;
                                                case 1: encode(c.e[q], buf); break;
                                                case 2: encode(c.x[q], buf); break;
                                                case 3: encode(c.d[q], buf); break;
                                                default: encode(c.u[q], buf); break;
                                            }
                                            core::bench_keep(buf);
                                            if (++j == c.order.size()) j = 0, std::memset(next, 0, sizeof next);
                                        }
                                    },
                                    kBatch, batches, warm));

    // The builder replays the stream in order; one pass, so the batch count is bounded by the stream length.
    constexpr std::int64_t kApply = 1024;
    const std::int64_t total = static_cast<std::int64_t>(n) / kApply, apply_warm = total / 10;
    auto book = std::make_unique<L3BookBuilder>();
    std::size_t m = 0;
    row(out, "l3_apply", core::bench_batched(
                             [&](std::int64_t b) {
                                 for (std::int64_t k = 0; k < b; ++k) decode_one(std::span(bytes).subspan(at[m++]), *book);
                             },
                             kApply, total - apply_warm, apply_warm));
    std::printf("(stream %zu messages, %zu bytes; l3 end: %zu orders, %llu unknown refs)\n", n, bytes.size(),
                book->order_count(), (unsigned long long)book->unknown_refs());
    return 0;
}
