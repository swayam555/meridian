// Soft-check helpers (TESTPLAN 2.2). A soft check logs "SOFT PASS/FAIL ..." with doctest MESSAGE and appends a row
// to $MERIDIAN_SOFT_CSV (default: soft_checks.csv in the working directory, which ctest sets to build/<preset>).
// It never fails the test. Use it for every number WORKPLAN tags [S]. CSV row: name,kind,got,want,tol,pass.
#pragma once
#include <qc/test.hpp>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>
#include <string_view>

namespace meridian::testing {
namespace detail {
inline void soft_record(std::string_view name, const char* kind, double got, double want, double tol, bool pass,
                        std::string_view detail = {}) {
    char buf[512];
    std::snprintf(buf, sizeof buf, "SOFT %s %.*s: kind=%s got=%.12g want=%.12g tol=%.6g%s%.*s", pass ? "PASS" : "FAIL",
                  static_cast<int>(name.size()), name.data(), kind, got, want, tol, detail.empty() ? "" : " ",
                  static_cast<int>(detail.size()), detail.data());
    MESSAGE(buf);
    static std::mutex mu;
    const std::lock_guard<std::mutex> lock(mu);
    const char* env = std::getenv("MERIDIAN_SOFT_CSV");
    std::FILE* f = std::fopen(env && *env ? env : "soft_checks.csv", "a");
    if (f) {
        std::fprintf(f, "%.*s,%s,%.17g,%.17g,%.17g,%d\n", static_cast<int>(name.size()), name.data(), kind, got, want,
                     tol, pass ? 1 : 0);
        std::fclose(f);
    }
}
}  // namespace detail

// |got - want| <= abs_tol + rel_tol * max(|got|, |want|). NaN never passes.
inline bool soft_near(std::string_view name, double got, double want, double abs_tol, double rel_tol = 0) {
    const double tol = abs_tol + rel_tol * std::fmax(std::fabs(got), std::fabs(want));
    const bool ok = std::fabs(got - want) <= tol;
    detail::soft_record(name, "near", got, want, tol, ok);
    return ok;
}

// lo <= got <= hi. The CSV "want" column holds the band midpoint and "tol" the half-width.
inline bool soft_in(std::string_view name, double got, double lo, double hi) {
    const bool ok = got >= lo && got <= hi;
    detail::soft_record(name, "in", got, 0.5 * (lo + hi), 0.5 * (hi - lo), ok);
    return ok;
}

inline bool soft_true(std::string_view name, bool cond, std::string_view detail = {}) {
    detail::soft_record(name, "true", cond ? 1.0 : 0.0, 1.0, 0.0, cond, detail);
    return cond;
}
}  // namespace meridian::testing
