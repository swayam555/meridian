// Act 1 (DEMO H1): COS convergence, COS against Lewis, implied-vol smile, SVI/SSVI fit, arbitrage, Dupire, LV-MC.
#include <cmath>
#include <cstdio>
#include <vector>

#include <qc/csv.hpp>
#include <qc/timer.hpp>

#include "demo_acts.hpp"
#include "meridian/pricing/arbitrage.hpp"
#include "meridian/pricing/black_scholes.hpp"
#include "meridian/pricing/cos.hpp"
#include "meridian/pricing/lewis.hpp"
#include "meridian/pricing/local_vol.hpp"
#include "meridian/pricing/ssvi.hpp"

namespace meridian::demo {
using namespace meridian::pricing;

namespace {
const HestonParams kFo2008{1.5768, 0.0398, 0.5751, -0.5711, 0.0175};

double us_per_price(const LogCf& cf, const CosConfig& cfg, int reps) {
    double sink = 0.0;
    const std::uint64_t t0 = qc::now_ns();
    for (int i = 0; i < reps; ++i) sink += cos_price(cf, 100.0, 100.0 + 1e-9 * i, 0.0, 0.0, true, cfg);
    const double us = static_cast<double>(qc::now_ns() - t0) * 1e-3 / reps;
    return std::isfinite(sink) ? us : -1.0;
}

void convergence(const Ctx& c, core::StateHasher& h, bool& ok) {
    const auto cf = heston_cf(0.0, 0.0, kFo2008, 1.0);
    const double ref = cos_price(*cf, 100, 100, 0, 0, true, {4096, 12.0, true});
    qc::CsvWriter csv(out_path(c, "h1_cos_convergence.csv"), {"N", "price", "abs_diff_vs_N4096", "us_per_price_ns", "machine"});
    std::printf("Heston FO2008 call S=K=100 T=1, L=12 with c4. Reference N=4096: %.12f\n", ref);
    std::printf("  %-6s %-18s %-12s %s\n", "N", "price", "|diff|", "us/price");
    const std::string tag = machine_tag();
    for (int N : {32, 64, 96, 128, 160, 192, 256, 384, 500, 4096}) {
        const CosConfig cfg{N, 12.0, true};
        const double p = cos_price(*cf, 100, 100, 0, 0, true, cfg);
        const double us = us_per_price(*cf, cfg, static_cast<int>(c.size(2000, 200, 20)));
        std::printf("  %-6d %-18.12f %-12.3e %.1f\n", N, p, std::fabs(p - ref), us);
        csv.row({static_cast<std::int64_t>(N), p, std::fabs(p - ref), us, tag});
        h.f64(p);
        if (N == 500) {
            ok &= std::fabs(p - 5.785155434) <= 1e-8;
            std::printf("  N=500 against the oracle 5.785155434: |error| = %.2e\n", std::fabs(p - 5.785155434));
        }
    }
}

void other_models(core::StateHasher& h) {
    struct Case {
        const char* name;
        std::unique_ptr<LogCf> cf;
        double S, K, r, q;
    };
    std::vector<Case> cases;
    cases.push_back({"BS     sigma=0.2 T=1", bs_cf(0.05, 0.0, 0.2, 1.0), 100, 100, 0.05, 0.0});
    cases.push_back({"VG     T=1", vg_cf(0.1, 0.0, 0.12, -0.14, 0.2, 1.0), 100, 90, 0.1, 0.0});
    cases.push_back({"CGMY   Y=0.5 T=1", cgmy_cf(0.1, 0.0, 1.0, 5.0, 5.0, 0.5, 1.0), 100, 100, 0.1, 0.0});
    std::printf("\nCOS convergence of other models (price at N, error against N=8192, L=12, c4):\n");
    for (const auto& m : cases) {
        const double ref = cos_price(*m.cf, m.S, m.K, m.r, m.q, true, {8192, 12.0, true});
        std::printf("  %-22s ref %.9f  err:", m.name, ref);
        for (int N : {64, 128, 256, 512}) {
            const double p = cos_price(*m.cf, m.S, m.K, m.r, m.q, true, {N, 12.0, true});
            std::printf("  N=%d %.1e", N, std::fabs(p - ref));
            h.f64(p);
        }
        std::printf("\n");
        h.f64(ref);
    }
    const auto cf = heston_cf(0.0, 0.0, kFo2008, 1.0);
    double worst = 0.0;
    for (double K = 70; K <= 130; K += 10) {
        const double a = cos_price(*cf, 100, K, 0, 0, true, {1024, 12.0, true});
        const double b = lewis_price(*cf, 100, K, 0, 0, true);
        worst = std::fmax(worst, std::fabs(a - b));
        h.f64(b);
    }
    std::printf("COS vs Lewis (two independent integrals), Heston, 7 strikes: worst |difference| %.2e\n", worst);
}

void surface(const Ctx& c, core::StateHasher& h, bool& ok) {
    const double S = 100.0;
    const int nmat = 5, nk = 15;
    std::vector<double> Ts_, thetas;
    std::vector<SviRaw> slices;
    std::vector<SsviQuote> quotes;
    std::vector<std::vector<double>> strikes, prices;
    for (int j = 0; j < nmat; ++j) {
        const double T = 0.25 * (j + 1);
        const auto cf = heston_cf(0.0, 0.0, kFo2008, T);
        std::vector<double> k(nk), w(nk), K(nk);
        const double kk = 0.4 * std::sqrt(T);
        for (int i = 0; i < nk; ++i) k[i] = -kk + 2.0 * kk * i / (nk - 1), K[i] = S * std::exp(k[i]);
        const auto pc = cos_strip(*cf, S, K, 0.0, 0.0, true, CosConfig{512, 12.0, true});
        for (int i = 0; i < nk; ++i) {
            const auto iv = implied_vol(pc[i], S, K[i], T, 0.0, 0.0, true);
            if (!iv) throw std::runtime_error("act 1: implied vol failed");
            w[i] = *iv * *iv * T;
        }
        const SviFit fit = svi_fit(k, w, 1 + static_cast<std::uint64_t>(j));
        const double theta = svi_w(fit.params, 0.0);
        std::printf("  T=%.2f smile iv(k=-%.2f, 0, +%.2f) = %.4f %.4f %.4f   SVI rmse(w) %.1e\n", T, kk, kk, std::sqrt(w[0] / T),
                    std::sqrt(w[nk / 2] / T), std::sqrt(w[nk - 1] / T), fit.rmse);
        Ts_.push_back(T), slices.push_back(fit.params), thetas.push_back(theta), strikes.push_back(K), prices.push_back(pc);
        for (int i = 0; i < nk; ++i) quotes.push_back({theta, k[i], w[i]});
        h.f64(fit.rmse), h.f64(theta);
    }
    const auto rep = check_surface(Ts_, slices, -1.5, 1.5, 601);
    const SsviFit sf = ssvi_calibrate(quotes);
    const auto srep = check_ssvi(sf.params, thetas, -1.5, 1.5, 601);
    std::printf("SSVI fit rho=%.4f eta=%.4f gamma=%.4f rmse(w)=%.2e; sufficient no-arbitrage condition: %s\n", sf.params.rho,
                sf.params.eta, sf.params.gamma, sf.rmse, ssvi_sufficient_no_arb(sf.params) ? "holds" : "does not hold");
    std::printf("arbitrage report: SVI butterfly_ok=%d calendar_ok=%d min_g=%.4f; SSVI butterfly_ok=%d calendar_ok=%d\n",
                rep.butterfly_ok, rep.calendar_ok, rep.min_g, srep.butterfly_ok, srep.calendar_ok);
    h.f64(sf.params.rho), h.f64(sf.params.eta), h.f64(sf.params.gamma), h.f64(rep.min_g);
    const TotalVarianceSurface surf(Ts_, slices);
    std::printf("Dupire local vol at (k, T) = (-0.2, 0.5) %.4f, (0, 0.5) %.4f, (0.2, 0.5) %.4f\n",
                std::sqrt(dupire_local_var(surf, -0.2, 0.5)), std::sqrt(dupire_local_var(surf, 0.0, 0.5)),
                std::sqrt(dupire_local_var(surf, 0.2, 0.5)));
    const int paths = static_cast<int>(c.size(200'000, 20'000, 4096)), steps = static_cast<int>(c.size(200, 50, 20));
    for (int j : {1, 3}) {
        const std::vector<double> K{strikes[j][3], strikes[j][7], strikes[j][11]};
        const auto mc = local_vol_mc_strip(surf, S, K, Ts_[j], 0.0, 0.0, true, paths, steps, 17, c.threads);
        for (std::size_t i = 0; i < K.size(); ++i) {
            const double want = prices[j][3 + 4 * i];
            std::printf("  LV-MC T=%.2f K=%.2f: %.4f +- %.4f  (input %.4f, diff %+.4f)\n", Ts_[j], K[i], mc[i].price, mc[i].se, want,
                        mc[i].price - want);
            if (!c.mini) ok &= std::fabs(mc[i].price - want) <= 4.0 * mc[i].se + 2e-3 * S;
            h.f64(mc[i].price);
        }
    }
}
}  // namespace

ActResult act_price(const Ctx& c) {
    banner("act 1: price");
    core::StateHasher h;
    ActResult out;
    convergence(c, h, out.ok);
    other_models(h);
    std::printf("\nSurface from Heston prices (5 maturities x 15 strikes):\n");
    surface(c, h, out.ok);
    out.digest = h.digest();
    return out;
}

}  // namespace meridian::demo
