// Act 9 (DEMO H10): portfolio construction on a GARCH-t panel and 99% VaR backtests (normal, historical, EVT).
// The pricing-III part of act 9 (American, Bermudan, rough Heston) is demo_american.cpp.
#include <algorithm>
#include <cmath>
#include <cstdio>

#include <qc/csv.hpp>
#include <qc/parallel.hpp>
#include <qc/stats.hpp>

#include "demo_acts.hpp"
#include "meridian/numerics/special.hpp"
#include "meridian/portfolio/black_litterman.hpp"
#include "meridian/portfolio/hrp.hpp"
#include "meridian/portfolio/kelly.hpp"
#include "meridian/portfolio/markowitz.hpp"
#include "meridian/portfolio/risk_parity.hpp"
#include "meridian/risk/backtest.hpp"
#include "meridian/risk/evt.hpp"
#include "meridian/risk/garch.hpp"
#include "meridian/risk/shrinkage.hpp"
#include "meridian/risk/var.hpp"
#include "synth.hpp"

namespace meridian::demo {

namespace {
constexpr int kWindow = 250;
constexpr const char* kModels[5] = {"normal", "hist", "evt", "garch_normal", "garch_hist"};

// Exception indicators of the 99% one-day VaR forecasts for days [kWindow, n). The GARCH models refit every 250 days
// on past data only and filter forward with those parameters.
std::vector<std::vector<int>> var_hits(const std::vector<double>& r, int n_models) {
    std::vector<std::vector<int>> hits(static_cast<std::size_t>(n_models));
    risk::Garch11 g{};
    double h_t = 0.0;
    for (std::size_t t = kWindow; t < r.size(); ++t) {
        const std::span<const double> w(r.data() + t - kWindow, kWindow);
        qc::RunningStats s;
        for (double x : w) s.add(x);
        double var[5] = {};
        var[0] = risk::normal_param(s.mean(), s.stddev(), 0.99).var;
        var[1] = risk::historical(w, 0.99).var;
        std::vector<double> loss;
        for (double x : w) loss.push_back(-x);
        var[2] = risk::pot_var_es(risk::pot_fit(loss, 0.90), 0.99).var;
        if (n_models > 3) {
            if ((t - kWindow) % 250 == 0) {
                g = risk::garch_fit({r.data(), t});
                h_t = risk::garch_filter(g, {r.data(), t}).back();
                h_t = g.omega + g.alpha * r[t - 1] * r[t - 1] + g.beta * h_t;
            } else {
                h_t = g.omega + g.alpha * r[t - 1] * r[t - 1] + g.beta * h_t;
            }
            const auto hv = risk::garch_filter(g, {r.data(), t});
            std::vector<double> z;
            for (std::size_t i = t - kWindow; i < t; ++i) z.push_back(r[i] / std::sqrt(hv[i]));
            var[3] = risk::normal_param(0.0, std::sqrt(h_t), 0.99).var;
            var[4] = risk::historical(z, 0.99).var * std::sqrt(h_t);
        }
        for (int m = 0; m < n_models; ++m) hits[static_cast<std::size_t>(m)].push_back(-r[t] > var[m] ? 1 : 0);
    }
    return hits;
}

struct Tests {
    std::int64_t x = 0;
    double uc = 0, p_uc = 0, ind = 0, cc = 0, p_cc = 0, green = 0, yellow = 0, red = 0;
};
Tests run_tests(const std::vector<int>& hits) {
    Tests t;
    for (int v : hits) t.x += v;
    t.uc = risk::kupiec_lr(static_cast<std::int64_t>(hits.size()), t.x, 0.01);
    t.p_uc = 1.0 - numerics::chi2_cdf(t.uc, 1.0);
    t.ind = risk::christoffersen_ind_lr(hits);
    t.cc = risk::christoffersen_cc_lr(hits, 0.01);
    t.p_cc = 1.0 - numerics::chi2_cdf(t.cc, 2.0);
    const std::size_t windows = hits.size() / 250;
    for (std::size_t w = 0; w < windows; ++w) {
        std::int64_t n = 0;
        for (std::size_t i = w * 250; i < (w + 1) * 250; ++i) n += hits[i];
        const auto zone = risk::basel_zone(n);
        (zone == risk::BaselZone::Green ? t.green : zone == risk::BaselZone::Yellow ? t.yellow : t.red) += 1.0 / static_cast<double>(windows);
    }
    return t;
}

void portfolio_part(const Ctx& c, core::StateHasher& h, bool& ok) {
    const int T = static_cast<int>(c.size(3000, 1000, 500)), p = 20;
    const auto X = factor_panel(T, p, 12);
    const auto lw = risk::ledoit_wolf(X);
    numerics::Vec mu(p, 0.0);
    for (int j = 0; j < p; ++j) {
        for (int t = 0; t < T; ++t) mu[static_cast<std::size_t>(j)] += X(t, j) / T;
    }
    portfolio::Constraints cons;
    cons.long_only = true;
    const auto mv = portfolio::min_variance(lw.cov, cons);
    const auto erc = portfolio::erc(lw.cov);
    const auto hrp = portfolio::hrp(lw.cov);
    const auto ms = portfolio::max_sharpe(mu, lw.cov, 0.0, cons);
    const numerics::Vec w_mkt(p, 1.0 / p);
    numerics::Mat P(1, p), Om(1, 1);
    P(0, p - 1) = 1.0, P(0, 0) = -1.0, Om(0, 0) = 1e-6;
    const auto bl = portfolio::black_litterman(lw.cov, w_mkt, 2.5, 0.05, P, {0.0005}, Om);
    const auto kelly = portfolio::kelly_multi(mu, lw.cov, 0.5, cons);
    std::printf("%d assets x %d days of GARCH-t4 factor returns; Ledoit-Wolf shrinkage delta %.4f\n", p, T, lw.delta);
    std::printf("  %-14s %-12s %-10s %-10s %-10s\n", "portfolio", "daily vol", "max w", "1d VaR99", "hist VaR99");
    auto show = [&](const char* name, const numerics::Vec& w) {
        if (w.size() != static_cast<std::size_t>(p)) {
            std::printf("  %-14s not solved\n", name);
            ok = false;
            return;
        }
        std::vector<double> pnl(static_cast<std::size_t>(T), 0.0);
        double v = 0.0, mx = -1e9, sum = 0.0;
        for (int i = 0; i < p; ++i) {
            mx = std::max(mx, w[static_cast<std::size_t>(i)]), sum += w[static_cast<std::size_t>(i)];
            for (int j = 0; j < p; ++j) v += w[static_cast<std::size_t>(i)] * lw.cov(i, j) * w[static_cast<std::size_t>(j)];
            for (int t = 0; t < T; ++t) pnl[static_cast<std::size_t>(t)] += w[static_cast<std::size_t>(i)] * X(t, i);
        }
        std::printf("  %-14s %-12.6f %-10.3f %-10.5f %-10.5f (sum w %.3f)\n", name, std::sqrt(v), mx,
                    risk::normal_param(0.0, std::sqrt(v), 0.99).var, risk::historical(pnl, 0.99).var, sum);
        for (double x : w) h.f64(x);
    };
    show("min-var", mv.w);
    show("ERC", erc);
    show("HRP", hrp);
    show("max-Sharpe", ms.w);
    show("Black-Litt.", bl.w);
    show("half-Kelly", kelly.w);
}
}  // namespace

ActResult act_risk(const Ctx& c) {
    banner("act 9: risk and portfolio");
    ActResult out;
    core::StateHasher h;
    portfolio_part(c, h, out.ok);
    const std::int64_t days = c.size(3000, 1000, 600);
    const auto r = garch_t4(days, 5, 0);
    const auto hits = var_hits(r, 5);
    const auto oos = hits[0].size();
    std::printf("\n99%% 1-day VaR backtest, GARCH(1,1)-t4 returns, seed 5, window 250, %zu out-of-sample days (expected %.1f "
                "exceptions):\n  %-13s %5s %8s %8s %8s %8s %8s  %s\n", oos, 0.01 * static_cast<double>(oos), "model", "x", "LR_uc",
                "p_uc", "LR_ind", "LR_cc", "p_cc", "Basel windows green/yellow/red");
    qc::CsvWriter csv(out_path(c, "h10_var_backtest.csv"),
                      {"model", "seed", "days_oos", "exceptions", "expected", "lr_uc", "p_uc", "lr_ind", "lr_cc", "p_cc",
                       "frac_green", "frac_yellow", "frac_red"});
    auto row = [&](const char* name, std::int64_t seed, std::size_t n, const Tests& t) {
        csv.row({std::string(name), seed, static_cast<std::int64_t>(n), t.x, 0.01 * static_cast<double>(n), t.uc, t.p_uc, t.ind, t.cc,
                 t.p_cc, t.green, t.yellow, t.red});
    };
    for (int m = 0; m < 5; ++m) {
        const Tests t = run_tests(hits[static_cast<std::size_t>(m)]);
        std::printf("  %-13s %5lld %8.3f %8.4f %8.3f %8.3f %8.4f  %.2f / %.2f / %.2f\n", kModels[m], static_cast<long long>(t.x), t.uc,
                    t.p_uc, t.ind, t.cc, t.p_cc, t.green, t.yellow, t.red);
        row(kModels[m], 5, oos, t);
        h.i64(t.x), h.f64(t.uc), h.f64(t.cc);
    }
    // One seed is one draw: the same three unfiltered models over 20 further seeds.
    const int extra = static_cast<int>(c.size(20, 4, 2));
    std::vector<std::vector<Tests>> multi(static_cast<std::size_t>(extra));
    qc::parallel_blocks(extra, c.threads, [&](std::int64_t i) {
        const auto hs = var_hits(garch_t4(days, 101 + static_cast<std::uint64_t>(i), 0), 3);
        for (const auto& v : hs) multi[static_cast<std::size_t>(i)].push_back(run_tests(v));
    });
    std::printf("same test over %d further seeds (101..): mean exceptions +- se, fraction of seeds Kupiec rejects at 5%%\n", extra);
    for (std::size_t m = 0; m < 3; ++m) {
        qc::RunningStats x, rej, green;
        for (int i = 0; i < extra; ++i) {
            const Tests& t = multi[static_cast<std::size_t>(i)][m];
            x.add(static_cast<double>(t.x)), rej.add(t.p_uc < 0.05 ? 1.0 : 0.0), green.add(t.green);
            row(kModels[m], 101 + i, oos, t);
            h.i64(t.x);
        }
        std::printf("  %-13s %6.1f +- %.1f   reject %.2f   green windows %.2f\n", kModels[m], x.mean(), x.se(), rej.mean(), green.mean());
    }
    out.digest = h.digest();
    return out;
}

}  // namespace meridian::demo
