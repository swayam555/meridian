// Seeded property-based testing (TESTPLAN 4). One template, no third-party framework.
// Case i uses qc::RngStream(seed, i, kTestData) (= core::make_stream(seed, i, RngPurpose::TestData), purpose 10).
// Re-run a single case with `--prop-case=i` on the command line or MERIDIAN_PROP_CASE=i in the environment.
#pragma once
#include <qc/rng.hpp>
#include <qc/test.hpp>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <iterator>
#include <string>
#include <string_view>

namespace meridian::testing {
inline constexpr std::uint16_t kPropPurposeTestData = 10;  // RngPurpose::TestData; core is not a dependency of qc

namespace detail {
// -1 when no single case is requested.
inline long prop_only_case() {
    if (const char* e = std::getenv("MERIDIAN_PROP_CASE"); e && *e) return std::strtol(e, nullptr, 10);
    std::ifstream in("/proc/self/cmdline", std::ios::binary);  // Linux only; absent elsewhere, so we fall through
    const std::string all((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    constexpr std::string_view key = "--prop-case=";
    for (std::size_t p = 0; p < all.size();) {
        const std::size_t e = all.find('\0', p);
        const std::string_view arg(all.data() + p, (e == std::string::npos ? all.size() : e) - p);
        if (arg.substr(0, key.size()) == key) return std::strtol(std::string(arg.substr(key.size())).c_str(), nullptr, 10);
        if (e == std::string::npos) break;
        p = e + 1;
    }
    return -1;
}
}  // namespace detail

struct PropFailure {
    bool failed = false;
    int case_index = -1, size = 0;
    std::string why, input;
};

// The search half of for_all (no CHECK): returns the first failing case, shrunk to the smallest failing size.
template <class In>
PropFailure find_failure(std::uint64_t seed, int cases, int max_size,
                         const std::function<In(qc::RngStream&, int size)>& gen,
                         const std::function<bool(const In&, std::string& why)>& prop,
                         const std::function<std::string(const In&)>& show) {
    const long only = detail::prop_only_case();
    const auto size_of = [&](int i) {
        return cases <= 1 ? max_size : 1 + static_cast<int>((static_cast<std::int64_t>(max_size) - 1) * i / (cases - 1));
    };
    // True if the property holds for case i at the given size; otherwise fills `f` (why, input).
    const auto run = [&](int i, int size, PropFailure& f) {
        qc::RngStream rng(seed, static_cast<std::uint64_t>(i), kPropPurposeTestData);
        const In in = gen(rng, size);
        f.why.clear();
        if (prop(in, f.why)) return true;
        f.input = show(in);
        return false;
    };
    for (int i = 0; i < cases; ++i) {
        if (only >= 0 && i != only) continue;
        PropFailure best, cur;
        const int size = size_of(i);
        if (run(i, size, cur)) continue;
        best = cur;
        best.failed = true;
        best.case_index = i;
        best.size = size;
        for (int s = size / 2; s >= 1; s /= 2) {
            if (!run(i, s, cur)) {
                best = cur;
                best.failed = true;
                best.case_index = i;
                best.size = s;
            }
        }
        return best;
    }
    return {};
}

// Runs `cases` generated inputs. gen(rng, size) builds input i with size growing linearly from 1 to max_size.
// On the first failure it shrinks by retrying sizes size/2, size/4, ... with the same case stream, keeps the smallest
// failing size, reports "PROP FAIL <name> seed=S case=i size=n" plus the printable input, and fails via CHECK.
// Returns true when every case passed.
template <class In>
bool for_all(std::string_view name, std::uint64_t seed, int cases, int max_size,
             const std::function<In(qc::RngStream&, int size)>& gen,
             const std::function<bool(const In&, std::string& why)>& prop,
             const std::function<std::string(const In&)>& show) {
    const PropFailure f = find_failure<In>(seed, cases, max_size, gen, prop, show);
    if (!f.failed) return true;
    const std::string msg = "PROP FAIL " + std::string(name) + " seed=" + std::to_string(seed) +
                            " case=" + std::to_string(f.case_index) + " size=" + std::to_string(f.size) +
                            "\n  why: " + f.why + "\n  input: " + f.input;
    CHECK_MESSAGE(false, msg);
    return false;
}
}  // namespace meridian::testing
