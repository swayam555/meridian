// mer_benchcmp baseline.csv current.csv : exit 1 if any ns_p50 regressed by more than 1.5x.
#include <cstdio>
#include <exception>

#include "meridian/core/bench.hpp"

int main(int argc, char** argv) {
    if (argc != 3) {
        std::fprintf(stderr, "usage: mer_benchcmp baseline.csv current.csv\n");
        return 2;
    }
    try {
        return meridian::core::bench_compare(argv[1], argv[2]);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "mer_benchcmp: %s\n", e.what());
        return 2;
    }
}
