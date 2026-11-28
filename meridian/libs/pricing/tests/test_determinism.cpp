#include <cstring>
#include <qc/test.hpp>
#include <vector>

#include "meridian/pricing/cos.hpp"
#include "meridian/pricing/rough/rbergomi_pricer.hpp"

using namespace meridian::pricing;
using namespace meridian::pricing::rough;

namespace {
const RBergomiParams<double> kPstar{0.04, 1.5, -0.7, 0.1};
bool bits_equal(double a, double b) { return std::memcmp(&a, &b, sizeof(double)) == 0; }
bool same(const std::vector<PriceResult>& a, const std::vector<PriceResult>& b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (!bits_equal(a[i].otm_price, b[i].otm_price) || !bits_equal(a[i].se, b[i].se) || !bits_equal(a[i].iv, b[i].iv)) {
            return false;
        }
    }
    return true;
}
}  // namespace

TEST_CASE("price_surface is bitwise identical for any thread count") {
    const std::vector<Quote> qs = {{0.5, 0.8}, {0.5, 1.0}, {0.25, 1.2}};
    McConfig cfg;
    cfg.paths = 1 << 12;
    cfg.seed = 99;
    cfg.control_variate = true;
    cfg.threads = 1;
    const auto ref = price_surface(kPstar, 1.0, qs, GridSpec{100}, cfg);
    for (unsigned t : {4u, 16u}) {
        cfg.threads = t;
        CHECK(same(ref, price_surface(kPstar, 1.0, qs, GridSpec{100}, cfg)));
    }
    cfg.estimator = Estimator::Unconditional;
    cfg.threads = 1;
    const auto refu = price_surface(kPstar, 1.0, qs, GridSpec{100}, cfg);
    cfg.threads = 16;
    CHECK(same(refu, price_surface(kPstar, 1.0, qs, GridSpec{100}, cfg)));
}

TEST_CASE("same seed reproduces, different seed differs") {
    const std::vector<Quote> qs = {{0.5, 0.8}, {0.5, 1.0}};
    McConfig cfg;
    cfg.paths = 1 << 12;
    cfg.seed = 7;
    const auto a = price_surface(kPstar, 1.0, qs, GridSpec{100}, cfg);
    const auto b = price_surface(kPstar, 1.0, qs, GridSpec{100}, cfg);
    CHECK(same(a, b));
    cfg.seed = 8;
    CHECK_FALSE(same(a, price_surface(kPstar, 1.0, qs, GridSpec{100}, cfg)));
}

TEST_CASE("price_greeks is bitwise identical for any thread count") {
    const std::vector<Quote> qs = {{0.5, 0.8}, {0.5, 1.0}, {0.25, 1.2}};
    McConfig cfg;
    cfg.paths = 1 << 12;
    cfg.seed = 99;
    cfg.threads = 1;
    const auto ref = price_greeks(kPstar, 1.0, qs, GridSpec{100}, cfg);
    for (unsigned t : {4u, 16u}) {
        cfg.threads = t;
        const auto g = price_greeks(kPstar, 1.0, qs, GridSpec{100}, cfg);
        bool eq = true;
        for (std::size_t i = 0; i < ref.size(); ++i) {
            eq = eq && bits_equal(ref[i].price, g[i].price) && bits_equal(ref[i].se, g[i].se);
            for (std::size_t k = 0; k < 4; ++k) eq = eq && bits_equal(ref[i].d[k], g[i].d[k]) && bits_equal(ref[i].d_se[k], g[i].d_se[k]);
        }
        CHECK(eq);
    }
}

TEST_CASE("cos_strip is bitwise identical across 3 runs (single-threaded by design)") {
    const auto cf = heston_cf(0.01, 0.0, {1.5768, 0.0398, 0.5751, -0.5711, 0.0175}, 1.0);
    const std::vector<double> K{70, 80, 90, 100, 110, 120, 130};
    const CosConfig cfg{256, 12.0, true};
    const auto a = cos_strip(*cf, 100, K, 0.01, 0.0, false, cfg);
    for (int run = 0; run < 2; ++run) {
        const auto b = cos_strip(*cf, 100, K, 0.01, 0.0, false, cfg);
        CHECK(std::memcmp(a.data(), b.data(), a.size() * sizeof(double)) == 0);
    }
}
