// mer_eval dsr [--t=1000] [--trials=1000] [--var=1/t] [--sr=ANNUAL] [--skew=0] [--kurt=3] [--ppy=252]
//          pbo [--t=1000] [--n=50] [--s=16] [--edge=0.2] [--seed=1]
//          cv  [--t=1000] [--k=5] [--horizon=20] [--embargo=0.01] [--groups=6] [--ktest=2]
// `dsr` prints the DSR table (research worked example by default) followed by the PBO table; `pbo` prints only the
// latter; `cv` shows what purging and embargo remove.
#include <qc/cli.hpp>
#include <qc/rng.hpp>

#include <cmath>
#include <cstdio>
#include <exception>
#include <string>
#include <vector>

#include "meridian/eval/cv.hpp"
#include "meridian/eval/metrics.hpp"
#include "meridian/eval/pbo.hpp"
#include "meridian/eval/sharpe.hpp"

using namespace meridian::eval;

namespace {

void pbo_table(int T, int N, int S, double edge, std::uint64_t seed) {
    std::printf("\nPBO by CSCV: T = %d, N = %d strategies, S = %d (synthetic N(0,1) returns, seed %llu)\n", T, N, S,
                static_cast<unsigned long long>(seed));
    std::printf("%-26s %8s %10s %10s %8s\n", "case", "PBO", "P(loss)", "IS-OOS", "splits");
    for (const double drift : {0.0, edge}) {
        meridian::numerics::Mat m(T, N);
        for (int j = 0; j < N; ++j) {
            qc::RngStream rng(seed, static_cast<std::uint64_t>(j), 10);
            for (int t = 0; t < T; ++t) m(t, j) = rng.normal() + (j == 0 ? drift : 0.0);
        }
        const PboResult r = pbo_cscv(m, S);
        char name[64];
        std::snprintf(name, sizeof name, drift == 0.0 ? "pure noise" : "one edge of %.3g sd", drift);
        std::printf("%-26s %8.3f %10.3f %10.3f %8zu\n", name, r.pbo, r.prob_loss, r.perf_degradation_slope,
                    r.logits.size());
    }
}

void dsr_table(const qc::Args& a) {
    const std::int64_t T = a.get_int("t", 1000), N = a.get_int("trials", 1000);
    const double var = a.get_double("var", 1.0 / static_cast<double>(T)), ppy = a.get_double("ppy", 252.0);
    const double skew = a.get_double("skew", 0.0), kurt = a.get_double("kurt", 3.0);
    const double sr0 = expected_max_sr(N, var);
    std::printf("Deflated Sharpe: T = %lld, trials = %lld, var(SR) = %.6g per period, skew %.3g, kurt %.3g\n",
                static_cast<long long>(T), static_cast<long long>(N), var, skew, kurt);
    std::printf("expected max SR under the null: %.5f per period = %.3f annualised\n\n", sr0, annualise_sr(sr0, ppy));
    std::printf("%8s %12s %10s %10s %14s\n", "SR(ann)", "SR(period)", "PSR(0)", "DSR", "MinTRL(0,95%)");
    const std::vector<double> grid = a.has("sr") ? std::vector<double>{a.get_double("sr", 0.0)}
                                                 : std::vector<double>{0.5, 1.0, 1.6, 2.0, 2.5, 3.0};
    for (const double ann : grid) {
        const double sr = ann / std::sqrt(ppy);
        std::printf("%8.2f %12.5f %10.3f %10.3f %14.0f\n", ann, sr, psr(sr, 0.0, T, skew, kurt),
                    dsr(sr, T, skew, kurt, N, var), std::ceil(min_trl(sr, 0.0, skew, kurt)));
    }
}

void cv_demo(const qc::Args& a) {
    const std::int64_t T = a.get_int("t", 1000), horizon = a.get_int("horizon", 20);
    const int k = static_cast<int>(a.get_int("k", 5));
    const double embargo = a.get_double("embargo", 0.01);
    if (T < 1 || T > 10000000 || horizon < 0) throw std::invalid_argument("cv: need 1 <= t <= 1e7, horizon >= 0");
    std::vector<Interval> labels;
    for (std::int64_t i = 0; i < T; ++i) labels.push_back({i, i + horizon});
    std::printf("Purged %d-fold: T = %lld, label horizon %lld, embargo %.3g\n", k, static_cast<long long>(T),
                static_cast<long long>(horizon), embargo);
    std::printf("%5s %8s %8s %8s\n", "fold", "test", "train", "removed");
    int f = 0;
    for (const Split& s : purged_kfold(labels, k, embargo)) {
        std::printf("%5d %8zu %8zu %8zu\n", f++, s.test.size(), s.train.size(),
                    labels.size() - s.test.size() - s.train.size());
    }
    const Cpcv c = cpcv(labels, static_cast<int>(a.get_int("groups", 6)), static_cast<int>(a.get_int("ktest", 2)),
                        embargo);
    std::printf("\nCPCV N = %d, k = %d: %zu splits, %zu paths (split used for each group)\n", c.n_groups, c.k_test,
                c.splits.size(), c.paths.size());
    for (std::size_t p = 0; p < c.paths.size() && p < 10; ++p) {
        std::printf("  path %zu:", p);
        for (const int s : c.paths[p]) std::printf(" %3d", s);
        std::printf("\n");
    }
}

}  // namespace

int main(int argc, char** argv) {
    const char* usage = "usage: mer_eval dsr|pbo|cv [--key=value ...]\n";
    if (argc < 2) {
        std::fputs(usage, stderr);
        return 2;
    }
    const std::string cmd = argv[1];
    try {
        const qc::Args a(argc - 1, argv + 1,
                         {"t", "trials", "var", "sr", "skew", "kurt", "ppy", "n", "s", "edge", "seed", "k", "horizon",
                          "embargo", "groups", "ktest"});
        if (cmd == "dsr" || cmd == "pbo") {
            const std::int64_t T = a.get_int("t", 1000), N = a.get_int("n", 50);
            if (T < 2 || N < 2 || T > 10000000 || N > 10000000 / T) {
                throw std::invalid_argument("need t >= 2, n >= 2 and t * n <= 1e7");
            }
            if (cmd == "dsr") dsr_table(a);
            pbo_table(static_cast<int>(T), static_cast<int>(N), static_cast<int>(a.get_int("s", 16)),
                      a.get_double("edge", 0.2), a.get_u64("seed", 1));
        } else if (cmd == "cv") {
            cv_demo(a);
        } else {
            std::fputs(usage, stderr);
            return 2;
        }
    } catch (const std::exception& e) {
        std::fprintf(stderr, "mer_eval: %s\n", e.what());
        return 2;
    }
    return 0;
}
