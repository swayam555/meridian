#include <qc/test.hpp>

#include <cstdio>
#include <fstream>
#include <string>

#include "meridian/core/bench.hpp"

using namespace meridian::core;

namespace {
void write_rows(const std::string& path, const char* rows) {
    std::ofstream f(path, std::ios::trunc);
    f << "name,ns_p50,ns_p90,ns_p99,mops,batches,batch_size\n" << rows;
}
}  // namespace

TEST_CASE("bench_compare: 1.49x passes, 1.51x fails (ratio rule, exact)") {
    write_rows("test_core_base.csv", "x,100,110,120,10,5,64\ny,50,60,70,20,5,64\n");
    write_rows("test_core_ok.csv", "x,149,150,151,10,5,64\ny,50,60,70,20,5,64\n");
    write_rows("test_core_bad.csv", "x,100,110,120,10,5,64\ny,75.5,80,90,20,5,64\n");  // 1.51x on y
    CHECK(bench_compare("test_core_base.csv", "test_core_ok.csv") == 0);
    CHECK(bench_compare("test_core_base.csv", "test_core_bad.csv") == 1);
    // New rows are reported, not failed; faster rows are stale, not failed.
    write_rows("test_core_new.csv", "x,10,11,12,10,5,64\nz,5000,5000,5000,1,5,64\n");
    CHECK(bench_compare("test_core_base.csv", "test_core_new.csv") == 0);
    CHECK_THROWS_AS((void)bench_compare("test_core_base.csv", "no_such_file.csv"), std::invalid_argument);
    for (const char* f : {"test_core_base.csv", "test_core_ok.csv", "test_core_bad.csv", "test_core_new.csv"}) std::remove(f);
}

TEST_CASE("bench_batched: counts, percentile order, CSV round trip") {
    std::int64_t calls = 0, last_size = 0;
    volatile std::uint64_t sink = 0;
    const BenchStats s = bench_batched(
        [&](std::int64_t b) {
            ++calls;
            last_size = b;
            std::uint64_t acc = 0;
            for (std::int64_t i = 0; i < b * 50; ++i) acc += static_cast<std::uint64_t>(i);
            sink = acc;
        },
        100, 40, 3);
    CHECK(calls == 43);  // exact: 3 warmup + 40 timed
    CHECK(last_size == 100);
    CHECK(s.batches == 40);
    CHECK(s.batch_size == 100);
    CHECK(s.ns_per_op_p50 > 0);
    CHECK(s.ns_per_op_p50 <= s.ns_per_op_p90);
    CHECK(s.ns_per_op_p90 <= s.ns_per_op_p99);
    CHECK(s.mops > 0);

    const std::string p = "test_core_bench_out.csv";
    bench_truncate_csv(p);
    bench_write_csv(p, "row1", s);
    bench_write_csv(p, "row2", s);
    std::ifstream in(p);
    std::string l0, l1, l2, l3;
    std::getline(in, l0);
    std::getline(in, l1);
    std::getline(in, l2);
    CHECK_FALSE(std::getline(in, l3));
    CHECK(l0 == "name,ns_p50,ns_p90,ns_p99,mops,batches,batch_size");  // exact
    CHECK(l1.rfind("row1,", 0) == 0);
    CHECK(l2.rfind("row2,", 0) == 0);
    CHECK(l1.substr(l1.size() - 7) == ",40,100");
    std::remove(p.c_str());
    CHECK_THROWS_AS((void)bench_batched([](std::int64_t) {}, 0, 5, 0), std::invalid_argument);
}
