// The Longstaff-Schwartz engine and the 2-asset Bermudan max-call.
#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "lsm_detail.hpp"

namespace meridian::pricing {
namespace detail {
namespace {

// Number of paths in block b.
int block_size(int paths, std::int64_t b) {
    return static_cast<int>(std::min<std::int64_t>(kLsmBlock, paths - b * kLsmBlock));
}

// Simulates the paths of block b: out[(date * assets + a) * stride + path]. Antithetic paths are adjacent (2k, 2k+1).
void simulate_block(const LsmProblem& pb, const LsmConfig& cfg, std::uint16_t purpose, std::int64_t b, double* out,
                    std::size_t stride) {
    qc::RngStream rng(cfg.seed, static_cast<std::uint64_t>(b), purpose);
    const int n = block_size(cfg.paths, b), width = cfg.antithetic ? 2 : 1;
    const double c2 = std::sqrt(std::max(0.0, 1.0 - pb.corr * pb.corr));
    for (int first = 0; first < n; first += width) {
        std::array<std::array<double, 2>, 2> X{};  // [antithetic leg][asset] = ln(S / S0)
        for (int d = 0; d < pb.dates; ++d) {
            const double z0 = rng.normal();
            const double z1 = pb.assets == 2 ? pb.corr * z0 + c2 * rng.normal() : 0.0;
            for (int leg = 0; leg < width && first + leg < n; ++leg) {
                const double sign = leg == 0 ? 1.0 : -1.0;
                for (int a = 0; a < pb.assets; ++a) {
                    X[leg][a] += pb.drift + sign * pb.vol * (a == 0 ? z0 : z1);
                    out[static_cast<std::size_t>(d * pb.assets + a) * stride + static_cast<std::size_t>(first + leg)] =
                        pb.S0[a] * std::exp(X[leg][a]);
                }
            }
        }
    }
}

struct Policy {
    std::vector<std::array<double, kLsmMaxBasis>> beta;  // per date; the last date exercises whenever ITM
    std::vector<char> usable;                            // 0: too few ITM paths, never exercise there
};

double continuation(const LsmProblem& pb, const std::array<double, kLsmMaxBasis>& beta, const double* s) {
    std::array<double, kLsmMaxBasis> x{};
    pb.basis(s, pb.K, pb.p, x);
    double v = 0.0;
    for (int i = 0; i < pb.p; ++i) v += beta[i] * x[i];
    return v;
}

// Mean and standard error over independent samples (antithetic pairs are one sample). v is in path order.
McPrice mean_se(const std::vector<double>& v, bool antithetic) {
    const std::size_t width = antithetic ? 2 : 1;
    double sum = 0.0, sq = 0.0, total = 0.0;
    std::size_t m = 0;
    for (std::size_t i = 0; i < v.size(); i += width) {
        double s = v[i];
        double c = 1.0;
        if (width == 2 && i + 1 < v.size()) {
            s += v[i + 1];
            c = 2.0;
        }
        total += s;
        s /= c;
        sum += s;
        sq += s * s;
        ++m;
    }
    const double M = static_cast<double>(m), mean = sum / M;
    const double var = m > 1 ? std::max(0.0, (sq - M * mean * mean) / (M - 1.0)) : 0.0;
    return {total / static_cast<double>(v.size()), std::sqrt(var / M)};
}

// Backward induction on the regression paths. Fills `pol` and returns the per-path values discounted to t = 0.
std::vector<double> fit(const LsmProblem& pb, const LsmConfig& cfg, Policy& pol) {
    const auto paths = static_cast<std::size_t>(cfg.paths);
    const std::int64_t blocks = (cfg.paths + kLsmBlock - 1) / kLsmBlock;
    const auto na = static_cast<std::size_t>(pb.assets);
    std::vector<double> S(static_cast<std::size_t>(pb.dates) * na * paths);
    const unsigned threads = std::max(1u, cfg.threads);
    qc::parallel_blocks(blocks, threads, [&](std::int64_t b) {
        simulate_block(pb, cfg, kPurposeLsmFit, b, S.data() + b * kLsmBlock, paths);
    });
    const auto state = [&](int d, std::size_t path, double* s) {
        for (std::size_t a = 0; a < na; ++a) s[a] = S[(static_cast<std::size_t>(d) * na + a) * paths + path];
    };
    std::vector<double> V(paths);  // cash flow of each path, discounted to the current date
    for (std::size_t i = 0; i < paths; ++i) {
        double s[2] = {0.0, 0.0};
        state(pb.dates - 1, i, s);
        V[i] = pb.payoff(s, pb.K);
    }
    pol.beta.assign(static_cast<std::size_t>(pb.dates), {});
    pol.usable.assign(static_cast<std::size_t>(pb.dates), 0);
    std::vector<GivensLs> ls(static_cast<std::size_t>(blocks));
    for (int d = pb.dates - 2; d >= 0; --d) {
        qc::parallel_blocks(blocks, threads, [&](std::int64_t b) {
            GivensLs acc;
            const auto first = static_cast<std::size_t>(b) * kLsmBlock;
            for (std::size_t i = first; i < first + static_cast<std::size_t>(block_size(cfg.paths, b)); ++i) {
                V[i] *= pb.disc;
                double s[2] = {0.0, 0.0};
                state(d, i, s);
                if (!(pb.payoff(s, pb.K) > 0.0)) continue;
                std::array<double, kLsmMaxBasis> x{};
                pb.basis(s, pb.K, pb.p, x);
                acc.add(x, V[i], pb.p);
            }
            ls[static_cast<std::size_t>(b)] = acc;
        });
        GivensLs all;
        for (const auto& a : ls) all.merge(a, pb.p);  // block order
        const auto di = static_cast<std::size_t>(d);
        if (all.rows < pb.p) continue;
        pol.beta[di] = all.solve(pb.p);
        pol.usable[di] = 1;
        qc::parallel_blocks(blocks, threads, [&](std::int64_t b) {
            const auto first = static_cast<std::size_t>(b) * kLsmBlock;
            for (std::size_t i = first; i < first + static_cast<std::size_t>(block_size(cfg.paths, b)); ++i) {
                double s[2] = {0.0, 0.0};
                state(d, i, s);
                const double ex = pb.payoff(s, pb.K);
                if (ex > 0.0 && ex > continuation(pb, pol.beta[di], s)) V[i] = ex;
            }
        });
    }
    for (double& v : V) v *= pb.disc;
    return V;
}

// Applies the stored policy to fresh paths; memory is one block per thread.
std::vector<double> apply(const LsmProblem& pb, const LsmConfig& cfg, const Policy& pol) {
    std::vector<double> V(static_cast<std::size_t>(cfg.paths), 0.0);
    const std::int64_t blocks = (cfg.paths + kLsmBlock - 1) / kLsmBlock;
    const auto na = static_cast<std::size_t>(pb.assets);
    qc::parallel_blocks(blocks, std::max(1u, cfg.threads), [&](std::int64_t b) {
        std::vector<double> S(static_cast<std::size_t>(pb.dates) * na * kLsmBlock);
        simulate_block(pb, cfg, kPurposeLsmPrice, b, S.data(), kLsmBlock);
        for (int i = 0; i < block_size(cfg.paths, b); ++i) {
            double df = 1.0;
            for (int d = 0; d < pb.dates; ++d) {
                df *= pb.disc;
                const auto di = static_cast<std::size_t>(d);
                const bool last = d == pb.dates - 1;
                if (!last && !pol.usable[di]) continue;
                double s[2] = {0.0, 0.0};
                for (std::size_t a = 0; a < na; ++a) s[a] = S[(di * na + a) * kLsmBlock + static_cast<std::size_t>(i)];
                const double ex = pb.payoff(s, pb.K);
                if (ex > 0.0 && (last || ex > continuation(pb, pol.beta[di], s))) {
                    V[static_cast<std::size_t>(b * kLsmBlock + i)] = df * ex;
                    break;
                }
            }
        }
    });
    return V;
}

double max_call_payoff(const double* s, double K) { return std::max(std::max(s[0], s[1]) - K, 0.0); }

void max_call_basis(const double* s, double K, int /*p*/, std::array<double, kLsmMaxBasis>& x) {
    const double a = s[0] / K, b = s[1] / K, m = std::max(a, b);
    x = {1.0, a, b, a * a, b * b, a * b, m, m * m};
}

}  // namespace

void lsm_check(const LsmConfig& cfg) {
    if (cfg.paths < 2 || (cfg.antithetic && cfg.paths % 2 != 0)) {
        throw std::invalid_argument("lsm: need paths >= 2 (even when antithetic)");
    }
}

McPrice lsm_run(const LsmProblem& pb, const LsmConfig& cfg) {
    Policy pol;
    std::vector<double> V = fit(pb, cfg, pol);
    if (cfg.independent_pricing_paths) V = apply(pb, cfg, pol);
    return mean_se(V, cfg.antithetic);
}

}  // namespace detail

McPrice lsm_bermudan_max_call(std::span<const double> S0, double K, double T, double r, double q, double sigma,
                              double corr, int exercise_dates, const LsmConfig& cfg) {
    detail::lsm_check(cfg);
    if (S0.size() != 2 || !(S0[0] > 0.0) || !(S0[1] > 0.0) || !(K > 0.0) || !(T > 0.0) || !(sigma > 0.0) ||
        !(std::fabs(corr) <= 1.0) || exercise_dates < 1) {
        throw std::invalid_argument("lsm_bermudan_max_call: need 2 spots, K, T, sigma > 0, |corr| <= 1, dates >= 1");
    }
    const double dt = T / exercise_dates;
    detail::LsmProblem pb;
    pb.assets = 2;
    pb.S0 = {S0[0], S0[1]};
    pb.K = K;
    pb.drift = (r - q - 0.5 * sigma * sigma) * dt;
    pb.vol = sigma * std::sqrt(dt);
    pb.corr = corr;
    pb.disc = std::exp(-r * dt);
    pb.dates = exercise_dates;
    pb.p = 8;
    pb.payoff = detail::max_call_payoff;
    pb.basis = detail::max_call_basis;
    return detail::lsm_run(pb, cfg);
}

}  // namespace meridian::pricing
