// I-9: the TESTPLAN 5.2 components at small size and the demo acts 1, 4, 6 and 7 (also 8 and 9b: alpha grid, LSM) at mini size, with threads 1, 4 and 16:
// bit-identical digests, and identical CSVs after dropping every column whose name ends in _ns or _ms.
#include <unistd.h>

#include <cmath>
#include <fstream>
#include <map>
#include <sstream>

#include "../../apps/demo_acts.hpp"
#include "itest.hpp"
#include "meridian/core/rng_purpose.hpp"
#include "meridian/eval/bootstrap.hpp"
#include "meridian/ml/gbt.hpp"
#include "meridian/risk/var.hpp"

using namespace meridian;

namespace {
// Digest of a CSV file without its timing columns. No quoted commas occur in the files compared here.
std::uint64_t csv_digest(const std::string& path) {
    std::ifstream f(path);
    std::vector<bool> skip;
    core::StateHasher h;
    bool header = true;
    for (std::string line; std::getline(f, line);) {
        if (line.empty() || line[0] == '#') {
            h.str(line);
            continue;
        }
        std::stringstream ss(line);
        std::size_t i = 0;
        for (std::string cell; std::getline(ss, cell, ','); ++i) {
            if (header) skip.push_back(cell.ends_with("_ns") || cell.ends_with("_ms"));
            if (i >= skip.size() || !skip[i]) h.str(cell), h.str(",");
        }
        header = false;
    }
    return h.digest();
}

std::map<std::string, std::uint64_t> matrix(unsigned threads, const std::string& dir) {
    std::map<std::string, std::uint64_t> d;
    {  // Monte Carlo VaR
        numerics::Mat cov(2, 2);
        cov(0, 0) = 1.0, cov(1, 1) = 2.0, cov(0, 1) = cov(1, 0) = 0.3;
        const auto v = risk::monte_carlo({0.5, 0.5}, {0.0, 0.0}, cov, 0.99, 50'000, 3, threads);
        core::StateHasher h;
        h.f64(v.var), h.f64(v.es);
        d["risk_mc_var"] = h.digest();
    }
    {  // GBT fit and stationary bootstrap
        auto rng = core::make_stream(9, 0, core::RngPurpose::TestData);
        numerics::Mat X(2000, 4);
        numerics::Vec y(2000);
        for (int i = 0; i < 2000; ++i) {
            for (int j = 0; j < 4; ++j) X(i, j) = rng.normal();
            y[i] = X(i, 0) + 0.5 * X(i, 1) * X(i, 2) + rng.normal() > 0 ? 1.0 : 0.0;
        }
        ml::GbtConfig cfg;
        cfg.n_trees = 20, cfg.loss = ml::GbtConfig::Loss::Logistic, cfg.threads = threads;
        ml::Gbt model;
        model.fit(X, y, cfg);
        core::StateHasher h;
        h.u64(model.model_hash());
        for (double p : model.predict(X)) h.f64(p);
        d["ml_gbt"] = h.digest();
        std::vector<double> r(500);
        for (double& v : r) v = rng.normal();
        core::StateHasher hb;
        for (double v : eval::stationary_bootstrap_means(r, 10.0, 500, 4, threads)) hb.f64(v);
        d["eval_bootstrap"] = hb.digest();
    }
    const std::pair<const char*, demo::ActResult (*)(const demo::Ctx&)> acts[] = {
        {"act1_price", demo::act_price}, {"act4_gateway", demo::act_gateway}, {"act6_mm", demo::act_mm},
        {"act7_exec", demo::act_exec},   {"act8_alpha", demo::act_alpha}, {"act9b_american", demo::act_american}};
    demo::Ctx ctx;
    ctx.mini = true, ctx.threads = threads, ctx.out = dir;
    for (const auto& [name, fn] : acts) {
#ifdef MERIDIAN_TSAN
        if (std::string(name) == "act7_exec" || std::string(name) == "act6_mm") continue;  // their own tsan tests cover them
#endif
        const auto r = fn(ctx);
        CHECK_MESSAGE(r.ok, name);
        d[name] = r.digest;
    }
    for (const char* f : {"h1_cos_convergence.csv", "h6_impact.csv", "h7_mm.csv", "h8_alpha.csv", "h9_american.csv"}) {
        if (std::filesystem::exists(dir + "/" + f)) d[std::string("csv_") + f] = csv_digest(dir + "/" + f);
    }
    return d;
}
}  // namespace

TEST_CASE("I-9: determinism matrix over threads 1, 4, 16") {
    const itest::Scratch dir("i9");
    const auto one = matrix(1, dir.path + "/t1");
    for (const unsigned t : {4u, 16u}) {
        const auto other = matrix(t, dir.path + "/t" + std::to_string(t));
        REQUIRE(other.size() == one.size());
        for (const auto& [name, v] : one) {
            INFO("component " << name << " threads " << t);
            CHECK(other.at(name) == v);
        }
    }
    std::vector<std::pair<std::string, std::uint64_t>> out(one.begin(), one.end());
    itest::write_digests("I-9", out);
}
