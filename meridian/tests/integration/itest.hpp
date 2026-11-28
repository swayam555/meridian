// Shared helpers of the integration scenarios (TESTPLAN section 8): digests go to results/integration/<id>.csv under
// the working directory (ctest runs in build/<preset>).
#pragma once
#include <qc/test.hpp>

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "meridian/core/hash.hpp"

namespace itest {

inline void write_digests(const std::string& id, const std::vector<std::pair<std::string, std::uint64_t>>& d) {
    std::filesystem::create_directories("results/integration");
    std::FILE* f = std::fopen(("results/integration/" + id + ".csv").c_str(), "w");
    REQUIRE(f != nullptr);
    std::fprintf(f, "name,digest\n");
    for (const auto& [n, v] : d) std::fprintf(f, "%s,%016llx\n", n.c_str(), static_cast<unsigned long long>(v));
    std::fclose(f);
}

// A scratch directory under the working directory, removed on destruction.
struct Scratch {
    std::string path;
    explicit Scratch(const std::string& tag) : path("mer_it_" + tag + "_" + std::to_string(::getpid())) {
        std::filesystem::remove_all(path);
        std::filesystem::create_directories(path);
    }
    ~Scratch() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
    Scratch(const Scratch&) = delete;
    Scratch& operator=(const Scratch&) = delete;
};

}  // namespace itest
