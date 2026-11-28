#include "meridian/core/bench.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <vector>

#include <qc/timer.hpp>

namespace meridian::core {
namespace {

double percentile(const std::vector<double>& sorted, double q) {  // nearest rank
    const auto n = static_cast<std::int64_t>(sorted.size());
    auto r = static_cast<std::int64_t>(std::ceil(q * static_cast<double>(n)));
    r = std::clamp<std::int64_t>(r, 1, n);
    return sorted[static_cast<std::size_t>(r - 1)];
}

struct Row {
    double p50 = 0;
};

std::map<std::string, Row> read_csv(const std::string& path) {
    std::ifstream in(path);
    if (!in) throw std::invalid_argument("bench: cannot read '" + path + "'");
    std::map<std::string, Row> rows;
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty() || line.rfind("name,", 0) == 0) continue;
        std::stringstream ss(line);
        std::string name, f;
        std::getline(ss, name, ',');
        std::getline(ss, f, ',');
        if (name.empty() || f.empty()) continue;
        rows[name].p50 = std::strtod(f.c_str(), nullptr);
    }
    return rows;
}

}  // namespace

BenchStats bench_batched(const std::function<void(std::int64_t)>& run_batch, std::int64_t batch_size,
                         std::int64_t batches, std::int64_t warmup_batches) {
    if (batch_size <= 0 || batches <= 0 || warmup_batches < 0)
        throw std::invalid_argument("bench_batched: batch_size and batches must be positive");
    for (std::int64_t i = 0; i < warmup_batches; ++i) run_batch(batch_size);
    std::vector<double> per_op;
    per_op.reserve(static_cast<std::size_t>(batches));
    double total_ns = 0;
    for (std::int64_t i = 0; i < batches; ++i) {
        const std::uint64_t t0 = qc::now_ns();
        run_batch(batch_size);
        const std::uint64_t t1 = qc::now_ns();
        const auto ns = static_cast<double>(t1 - t0);
        total_ns += ns;
        per_op.push_back(ns / static_cast<double>(batch_size));
    }
    std::sort(per_op.begin(), per_op.end());
    BenchStats s;
    s.ns_per_op_p50 = percentile(per_op, 0.50);
    s.ns_per_op_p90 = percentile(per_op, 0.90);
    s.ns_per_op_p99 = percentile(per_op, 0.99);
    s.mops = total_ns > 0 ? static_cast<double>(batches) * static_cast<double>(batch_size) / total_ns * 1e3 : 0;
    s.batches = batches;
    s.batch_size = batch_size;
    return s;
}

void bench_truncate_csv(const std::string& path) { std::ofstream(path, std::ios::trunc); }

void bench_write_csv(const std::string& path, std::string_view name, const BenchStats& s) {
    bool need_header = true;
    {
        std::ifstream probe(path, std::ios::binary);
        need_header = !probe || probe.peek() == std::ifstream::traits_type::eof();
    }
    std::ofstream out(path, std::ios::app);
    if (!out) throw std::invalid_argument("bench: cannot write '" + path + "'");
    if (need_header) out << "name,ns_p50,ns_p90,ns_p99,mops,batches,batch_size\n";
    char buf[256];
    std::snprintf(buf, sizeof buf, ",%.4f,%.4f,%.4f,%.4f,%lld,%lld\n", s.ns_per_op_p50, s.ns_per_op_p90,
                  s.ns_per_op_p99, s.mops, static_cast<long long>(s.batches), static_cast<long long>(s.batch_size));
    out << name << buf;
}

int bench_compare(const std::string& baseline_csv, const std::string& current_csv) {
    const auto base = read_csv(baseline_csv);
    const auto cur = read_csv(current_csv);
    int rc = 0;
    for (const auto& [name, row] : cur) {
        const auto it = base.find(name);
        if (it == base.end()) {
            std::printf("NEW      %-28s p50=%.2f ns (not in baseline)\n", name.c_str(), row.p50);
            continue;
        }
        const double b = it->second.p50;
        const double ratio = b > 0 ? row.p50 / b : (row.p50 > 0 ? INFINITY : 1.0);
        if (row.p50 > 1.5 * b) {
            std::printf("REGRESS  %-28s p50=%.2f ns baseline=%.2f ns ratio=%.3f\n", name.c_str(), row.p50, b, ratio);
            rc = 1;
        } else if (row.p50 < 0.5 * b) {
            std::printf("STALE    %-28s p50=%.2f ns baseline=%.2f ns ratio=%.3f (baseline stale)\n", name.c_str(),
                        row.p50, b, ratio);
        } else {
            std::printf("OK       %-28s p50=%.2f ns baseline=%.2f ns ratio=%.3f\n", name.c_str(), row.p50, b, ratio);
        }
    }
    for (const auto& [name, row] : base)
        if (!cur.count(name)) std::printf("MISSING  %-28s (in baseline, not in current)\n", name.c_str());
    return rc;
}

}  // namespace meridian::core
