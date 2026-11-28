// mer_rough: rough Heston smile by fractional Adams + COS.
//   mer_rough --alpha=0.62 --lambda=0.1 --theta=0.3156 --nu=0.331 --rho=-0.681 --v0=0.0392 --T=1 --steps=200
#include <cmath>
#include <cstdio>
#include <exception>
#include <vector>

#include <qc/cli.hpp>

#include "meridian/pricing/black_scholes.hpp"
#include "meridian/pricing/cos.hpp"
#include "meridian/pricing/rough_heston.hpp"

using namespace meridian::pricing;

int main(int argc, char** argv) {
    try {
        const qc::Args a(argc, argv, {"alpha", "lambda", "theta", "nu", "rho", "v0", "S", "T", "r", "q", "steps", "N", "L"});
        const RoughHestonParams p{a.get_double("alpha", 0.62), a.get_double("lambda", 0.1), a.get_double("theta", 0.3156),
                                  a.get_double("nu", 0.331),   a.get_double("rho", -0.681), a.get_double("v0", 0.0392)};
        const double S = a.get_double("S", 100), T = a.get_double("T", 1), r = a.get_double("r", 0), q = a.get_double("q", 0);
        const int steps = static_cast<int>(a.get_int("steps", 200));
        const CosConfig cos{static_cast<int>(a.get_int("N", 256)), a.get_double("L", 12.0), true};
        const auto cf = rough_heston_cf(r, q, p, T, steps);
        std::vector<double> K;
        const double F = S * std::exp((r - q) * T);
        for (int i = -4; i <= 4; ++i) K.push_back(F * std::exp(0.1 * i * std::sqrt(T)));
        const auto price = cos_strip(*cf, S, K, r, q, true, cos);
        std::printf("rough Heston alpha=%g (H=%g) T=%g, %d Adams steps, COS N=%d\n", p.alpha, p.alpha - 0.5, T, steps, cos.N);
        std::printf("c1=%.8f c2=%.8f c4=%.8f\n", cf->c1(), cf->c2(), cf->c4());
        std::printf("%-12s %-12s %-10s\n", "strike", "call", "iv");
        for (std::size_t i = 0; i < K.size(); ++i) {
            const auto iv = implied_vol(price[i], S, K[i], T, r, q, true);
            std::printf("%-12.4f %-12.6f %-10.6f\n", K[i], price[i], iv ? *iv : std::nan(""));
        }
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
}
