// Batched micro-benchmark harness. One clock pair per batch (the pair costs ~1.4 us on this machine), so
// per-op figures below ~20 ns are amortised averages, not tail latencies.
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

namespace meridian::core {

struct BenchStats {
    double ns_per_op_p50 = 0, ns_per_op_p90 = 0, ns_per_op_p99 = 0, mops = 0;
    std::int64_t batches = 0, batch_size = 0;
};

// warmup_batches untimed calls, then `batches` timed calls of run_batch(batch_size). Percentiles (nearest rank) are
// taken across the per-batch ns/op values; mops = total ops / total timed time.
BenchStats bench_batched(const std::function<void(std::int64_t batch_size)>& run_batch, std::int64_t batch_size,
                         std::int64_t batches, std::int64_t warmup_batches);

// Appends a row to `path`. Writes the header `name,ns_p50,ns_p90,ns_p99,mops,batches,batch_size` if the file is
// empty or missing. bench_truncate_csv removes any existing file so one run owns the whole CSV.
void bench_write_csv(const std::string& path, std::string_view name, const BenchStats& s);
void bench_truncate_csv(const std::string& path);

// Compares current to baseline by row name: returns 1 if any current ns_p50 > 1.5 x baseline ns_p50, else 0.
// Rows missing from the baseline are reported (not failed); rows faster than 0.5 x are reported as stale. Throws
// std::invalid_argument if a file cannot be read. Report lines go to stdout.
int bench_compare(const std::string& baseline_csv, const std::string& current_csv);

// Keeps a value (and pending stores) alive so the optimiser cannot delete the benchmarked work.
template <class T>
inline void bench_keep(const T& v) noexcept {
    asm volatile("" : : "r,m"(v) : "memory");
}

}  // namespace meridian::core
