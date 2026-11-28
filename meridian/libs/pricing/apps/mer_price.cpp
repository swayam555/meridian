// mer_price: price a European option with BS / Heston / VG / CGMY / Merton by COS, Lewis, CRR or closed form.
#include <cmath>
#include <cstdio>
#include <exception>
#include <memory>
#include <stdexcept>
#include <string>

#include <qc/cli.hpp>

#include "meridian/pricing/black_scholes.hpp"
#include "meridian/pricing/cos.hpp"
#include "meridian/pricing/lewis.hpp"
#include "meridian/pricing/merton.hpp"
#include "meridian/pricing/tree.hpp"

using namespace meridian::pricing;

namespace {
struct Inputs {
    std::string model, method;
    double S, K, T, r, q, sigma;
    bool call;
};

std::unique_ptr<LogCf> make_cf(const qc::Args& a, const Inputs& in) {
    if (in.model == "bs") return bs_cf(in.r, in.q, in.sigma, in.T);
    if (in.model == "heston") {
        const HestonParams p{a.get_double("kappa", 1.5768), a.get_double("theta", 0.0398), a.get_double("volvol", 0.5751),
                             a.get_double("rho", -0.5711), a.get_double("v0", 0.0175)};
        return heston_cf(in.r, in.q, p, in.T);
    }
    if (in.model == "vg") return vg_cf(in.r, in.q, in.sigma, a.get_double("vgtheta", -0.14), a.get_double("nu", 0.2), in.T);
    if (in.model == "cgmy") {
        return cgmy_cf(in.r, in.q, a.get_double("C", 1.0), a.get_double("G", 5.0), a.get_double("M", 5.0), a.get_double("Y", 0.5), in.T);
    }
    if (in.model == "merton") {
        return merton_cf(in.r, in.q, in.sigma, a.get_double("lambda", 0.5), a.get_double("muj", -0.1), a.get_double("sigj", 0.15), in.T);
    }
    throw std::invalid_argument("unknown --model " + in.model + " (bs|heston|vg|cgmy|merton)");
}

double price_with(const qc::Args& a, const Inputs& in, const LogCf* cf, const CosConfig& cfg, int steps) {
    if (in.method == "cos") return cos_price(*cf, in.S, in.K, in.r, in.q, in.call, cfg);
    if (in.method == "lewis") return lewis_price(*cf, in.S, in.K, in.r, in.q, in.call);
    if (in.method == "crr") {
        if (in.model != "bs") throw std::invalid_argument("--method crr needs --model bs");
        return crr_price(in.S, in.K, in.T, in.r, in.q, in.sigma, steps, in.call, a.get_int("american", 0) != 0);
    }
    if (in.method == "closed") {
        if (in.model == "bs") return bs_price(in.S, in.K, in.T, in.r, in.q, in.sigma, in.call);
        if (in.model == "merton") {
            return merton_series(in.S, in.K, in.T, in.r, in.q, in.sigma, a.get_double("lambda", 0.5), a.get_double("muj", -0.1),
                                 a.get_double("sigj", 0.15), in.call);
        }
        throw std::invalid_argument("--method closed exists for bs and merton only");
    }
    throw std::invalid_argument("unknown --method " + in.method + " (cos|lewis|crr|closed)");
}
}  // namespace

int main(int argc, char** argv) {
    try {
        const qc::Args a(argc, argv, {"model", "method", "S", "K", "T", "r", "q", "sigma", "call", "N", "L", "c4", "steps",
                                      "american", "convergence", "kappa", "theta", "volvol", "rho", "v0", "vgtheta", "nu",
                                      "C", "G", "M", "Y", "lambda", "muj", "sigj"});
        Inputs in{a.get_str("model", "bs"), a.get_str("method", "cos"), a.get_double("S", 100.0), a.get_double("K", 100.0),
                  a.get_double("T", 1.0), a.get_double("r", 0.05), a.get_double("q", 0.0), a.get_double("sigma", 0.2),
                  a.get_int("call", 1) != 0};
        const auto cf = make_cf(a, in);
        CosConfig cfg;
        cfg.N = static_cast<int>(a.get_int("N", 256));
        cfg.L = a.get_double("L", 12.0);
        cfg.use_c4 = a.get_int("c4", 1) != 0;
        const int steps = static_cast<int>(a.get_int("steps", 2000));
        std::printf("model=%s method=%s %s S=%g K=%g T=%g r=%g q=%g\n", in.model.c_str(), in.method.c_str(),
                    in.call ? "call" : "put", in.S, in.K, in.T, in.r, in.q);
        const double v = price_with(a, in, cf.get(), cfg, steps);
        std::printf("price = %.10f\n", v);
        if (in.method == "cos") std::printf("N=%d L=%g c4=%d interval = [%.6f, %.6f] (c1=%.6f c2=%.6f c4=%.3g)\n", cfg.N, cfg.L,
                                            cfg.use_c4, cf->c1() - cfg.L * std::sqrt(cf->c2()), cf->c1() + cfg.L * std::sqrt(cf->c2()),
                                            cf->c1(), cf->c2(), cf->c4());
        if (a.get_int("convergence", 0) != 0) {
            // reference: the same method at 8x the largest N (COS) or 4x the steps (CRR)
            std::printf("convergence (%s):\n  %-8s %-18s %-12s\n", in.method.c_str(), in.method == "crr" ? "steps" : "N", "price", "error");
            if (in.method == "cos") {
                CosConfig ref = cfg;
                ref.N = cfg.N * 8;
                ref.L = cfg.L * 1.5;
                const double rv = cos_price(*cf, in.S, in.K, in.r, in.q, in.call, ref);
                std::printf("  reference N=%d L=%g: %.12f\n", ref.N, ref.L, rv);
                for (int N = 8; N <= cfg.N * 2; N *= 2) {
                    CosConfig c = cfg;
                    c.N = N;
                    const double p = cos_price(*cf, in.S, in.K, in.r, in.q, in.call, c);
                    std::printf("  %-8d %-18.12f %-12.3e\n", N, p, p - rv);
                }
            } else if (in.method == "crr") {
                const double rv = price_with(a, in, cf.get(), cfg, steps * 4);
                for (int n = 50; n <= steps; n *= 2) {
                    const double p = price_with(a, in, cf.get(), cfg, n);
                    std::printf("  %-8d %-18.12f %-12.3e\n", n, p, p - rv);
                }
            } else {
                std::printf("  (no convergence parameter for this method)\n");
            }
        }
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
}
