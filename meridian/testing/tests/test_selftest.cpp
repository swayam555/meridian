// Self-test of soft.hpp and prop.hpp.
#include <meridian/testing/prop.hpp>
#include <meridian/testing/soft.hpp>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <vector>

using namespace meridian::testing;

TEST_CASE("soft checks return their verdict and never fail the test") {
    const char* path = "meridian_selftest_soft.csv";
    std::remove(path);
    setenv("MERIDIAN_SOFT_CSV", path, 1);
    CHECK(soft_near("soft_near_pass", 1.0, 1.05, 0.1));
    CHECK_FALSE(soft_near("soft_near_fail", 1.0, 2.0, 0.1));
    CHECK(soft_near("soft_near_rel", 100.0, 101.0, 0.0, 0.02));
    CHECK_FALSE(soft_near("soft_near_nan", std::nan(""), 1.0, 1e9));
    CHECK(soft_in("soft_in_pass", 0.5, 0.0, 1.0));
    CHECK_FALSE(soft_in("soft_in_fail", 1.5, 0.0, 1.0));
    CHECK(soft_true("soft_true_pass", true));
    CHECK_FALSE(soft_true("soft_true_fail", false, "detail text"));
    std::ifstream in(path);
    int rows = 0;
    std::string line, all;
    while (std::getline(in, line)) { ++rows; all += line + "\n"; }
    CHECK(rows == 8);
    CHECK(all.find("soft_near_fail,near,1,2,") != std::string::npos);
    unsetenv("MERIDIAN_SOFT_CSV");
    std::remove(path);
}

TEST_CASE("for_all passes a true property and is deterministic per case") {
    using V = std::vector<int>;
    const auto gen = [](qc::RngStream& r, int n) {
        V v(static_cast<std::size_t>(n));
        for (auto& x : v) x = static_cast<int>(r.uniform_int(-100, 100));
        return v;
    };
    int calls = 0;
    const bool ok = for_all<V>(
        "sum_is_order_independent", 42, 50, 20, gen,
        [&](const V& v, std::string&) { ++calls; V w(v.rbegin(), v.rend()); long a = 0, b = 0;
                                       for (int x : v) a += x; for (int x : w) b += x; return a == b; },
        [](const V& v) { return std::to_string(v.size()) + " items"; });
    CHECK(ok);
    CHECK(calls == 50);
    qc::RngStream r1(42, 7, kPropPurposeTestData), r2(42, 7, kPropPurposeTestData);
    CHECK(gen(r1, 9) == gen(r2, 9));
}

TEST_CASE("find_failure shrinks a failing case to the smallest failing size") {
    using V = std::vector<int>;
    const auto gen = [](qc::RngStream&, int n) { return V(static_cast<std::size_t>(n), 0); };
    // Property fails for size >= 5. The first failing case has some size >= 5; halving keeps going while it still fails.
    const auto prop = [](const V& v, std::string& why) {
        if (v.size() >= 5) { why = "too long"; return false; }
        return true;
    };
    const auto show = [](const V& v) { return std::to_string(v.size()) + " zeros"; };
    const PropFailure f = find_failure<V>(1, 30, 64, gen, prop, show);
    REQUIRE(f.failed);
    CHECK(f.size >= 5);
    CHECK(f.size / 2 < 5);  // the next halving no longer fails, so this is the smallest size in the halving chain
    CHECK(f.why == "too long");
    CHECK(f.input == std::to_string(f.size) + " zeros");
    // No failure when the property always holds.
    CHECK_FALSE(find_failure<V>(1, 30, 64, gen, [](const V&, std::string&) { return true; }, show).failed);
}
