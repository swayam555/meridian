// Kernels (exp, power, sum-exp) and the positive NNLS sum-exp fit (Lawson-Hanson 1974).
#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "meridian/exec/propagator.hpp"

namespace meridian::exec {
namespace {
using numerics::Mat;
using numerics::Vec;

class PowerKernel final : public Kernel {
  public:
    PowerKernel(double gamma, double t0) : g_(gamma), t0_(t0) {
        if (!(gamma > 0.0) || !(t0 > 0.0)) throw std::invalid_argument("power_kernel: gamma and t0 must be > 0");
    }
    double G(double t) const override { return std::pow(1.0 + t / t0_, -g_); }

  private:
    double g_, t0_;
};

// min ||A x - b|| subject to x >= 0. A is m x n with unit-norm columns. Returns x.
Vec nnls(const Mat& A, const Vec& b) {
    const int m = A.rows, n = A.cols;
    Vec x(static_cast<std::size_t>(n), 0.0);
    std::vector<bool> in_p(static_cast<std::size_t>(n), false);
    auto gradient = [&] {
        Vec w(static_cast<std::size_t>(n), 0.0);
        Vec r(static_cast<std::size_t>(m));
        for (int i = 0; i < m; ++i) {
            double ax = 0.0;
            for (int j = 0; j < n; ++j) ax += A(i, j) * x[static_cast<std::size_t>(j)];
            r[static_cast<std::size_t>(i)] = b[static_cast<std::size_t>(i)] - ax;
        }
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < m; ++i) w[static_cast<std::size_t>(j)] += A(i, j) * r[static_cast<std::size_t>(i)];
        return w;
    };
    auto solve_passive = [&](const std::vector<int>& idx) {
        Mat Ap(m, static_cast<int>(idx.size()));
        for (int i = 0; i < m; ++i)
            for (std::size_t k = 0; k < idx.size(); ++k) Ap(i, static_cast<int>(k)) = A(i, idx[k]);
        return numerics::lstsq(Ap, b);
    };
    for (int outer = 0; outer < 3 * n + 10; ++outer) {
        const Vec w = gradient();
        int t = -1;
        double best = 1e-12;
        for (int j = 0; j < n; ++j)
            if (!in_p[static_cast<std::size_t>(j)] && w[static_cast<std::size_t>(j)] > best) best = w[static_cast<std::size_t>(j)], t = j;
        if (t < 0) break;
        in_p[static_cast<std::size_t>(t)] = true;
        for (int inner = 0; inner < 3 * n + 10; ++inner) {
            std::vector<int> idx;
            for (int j = 0; j < n; ++j)
                if (in_p[static_cast<std::size_t>(j)]) idx.push_back(j);
            Vec s;
            try {
                s = solve_passive(idx);
            } catch (const std::invalid_argument&) {  // numerically dependent column: stop adding it
                in_p[static_cast<std::size_t>(t)] = false;
                return x;
            }
            bool all_pos = true;
            for (double v : s) all_pos = all_pos && v > 0.0;
            if (all_pos) {
                std::fill(x.begin(), x.end(), 0.0);
                for (std::size_t k = 0; k < idx.size(); ++k) x[static_cast<std::size_t>(idx[k])] = s[k];
                break;
            }
            double alpha = 1.0;
            for (std::size_t k = 0; k < idx.size(); ++k)
                if (s[k] <= 0.0) {
                    const double xi = x[static_cast<std::size_t>(idx[k])];
                    alpha = std::min(alpha, xi / (xi - s[k]));
                }
            for (std::size_t k = 0; k < idx.size(); ++k) {
                double& xi = x[static_cast<std::size_t>(idx[k])];
                xi += alpha * (s[k] - xi);
                if (xi <= 1e-14) xi = 0.0, in_p[static_cast<std::size_t>(idx[k])] = false;
            }
        }
    }
    return x;
}
}  // namespace

SumExpKernel::SumExpKernel(std::vector<double> weights, std::vector<double> rates)
    : w_(std::move(weights)), r_(std::move(rates)) {
    if (w_.empty() || w_.size() != r_.size()) throw std::invalid_argument("sum_exp_kernel: need equal non-empty sizes");
    for (std::size_t i = 0; i < w_.size(); ++i)
        if (!(w_[i] > 0.0) || !(r_[i] > 0.0)) throw std::invalid_argument("sum_exp_kernel: weights and rates must be > 0");
}

double SumExpKernel::G(double t) const {
    double g = 0.0;
    for (std::size_t m = 0; m < w_.size(); ++m) g += w_[m] * std::exp(-r_[m] * t);
    return g;
}

std::unique_ptr<Kernel> exp_kernel(double rho, double g0) { return std::make_unique<SumExpKernel>(std::vector<double>{g0}, std::vector<double>{rho}); }
std::unique_ptr<Kernel> power_kernel(double gamma, double t0) { return std::make_unique<PowerKernel>(gamma, t0); }
std::unique_ptr<Kernel> sum_exp_kernel(std::vector<double> weights, std::vector<double> rates) {
    return std::make_unique<SumExpKernel>(std::move(weights), std::move(rates));
}

std::unique_ptr<Kernel> fit_sum_exp(const Kernel& target, double t_min, double t_max, int M, const SumExpFitOptions& opt) {
    if (!(t_min > 0.0) || !(t_max > t_min) || M < 1) throw std::invalid_argument("fit_sum_exp: need 0 < t_min < t_max, M >= 1");
    const int K = std::max(200, 20 * M);
    if (!(opt.rate_lo > 0.0) || !(opt.rate_hi > 0.0)) throw std::invalid_argument("fit_sum_exp: rate multipliers must be > 0");
    const double lo = std::log(t_min), hi = std::log(t_max);
    const double r_lo = std::log(opt.rate_lo) - hi, r_hi = std::log(opt.rate_hi) - lo;
    Vec rates(static_cast<std::size_t>(M));
    for (int m = 0; m < M; ++m)  // log-spaced from rate_lo / t_max to rate_hi / t_min
        rates[static_cast<std::size_t>(m)] = std::exp(r_lo + (M == 1 ? 0.5 : static_cast<double>(m) / (M - 1)) * (r_hi - r_lo));
    Mat A(K, M);
    Vec b(static_cast<std::size_t>(K)), col(static_cast<std::size_t>(M), 0.0);
    for (int k = 0; k < K; ++k) {
        const double t = std::exp(lo + (hi - lo) * k / (K - 1));
        const double g = target.G(t);
        if (!(g > 0.0)) throw std::invalid_argument("fit_sum_exp: target must be positive on [t_min, t_max]");
        b[static_cast<std::size_t>(k)] = 1.0;  // relative error: divide each row by target(t)
        for (int m = 0; m < M; ++m) {
            A(k, m) = std::exp(-rates[static_cast<std::size_t>(m)] * t) / g;
            col[static_cast<std::size_t>(m)] += A(k, m) * A(k, m);
        }
    }
    for (int m = 0; m < M; ++m) {
        col[static_cast<std::size_t>(m)] = std::sqrt(col[static_cast<std::size_t>(m)]);
        for (int k = 0; k < K; ++k) A(k, m) /= col[static_cast<std::size_t>(m)];
    }
    const Vec x = nnls(A, b);
    std::vector<double> w, r;
    for (int m = 0; m < M; ++m) {
        const double wm = x[static_cast<std::size_t>(m)] / col[static_cast<std::size_t>(m)];
        if (wm > 0.0) w.push_back(wm), r.push_back(rates[static_cast<std::size_t>(m)]);
    }
    if (w.empty()) throw std::runtime_error("fit_sum_exp: NNLS returned no positive term");
    return std::make_unique<SumExpKernel>(std::move(w), std::move(r));
}

double kernel_max_rel_error(const Kernel& a, const Kernel& b, double t_min, double t_max, int n) {
    double worst = 0.0;
    for (int i = 0; i < n; ++i) {
        const double t = std::exp(std::log(t_min) + (std::log(t_max) - std::log(t_min)) * i / (n - 1));
        worst = std::max(worst, std::fabs(a.G(t) - b.G(t)) / std::fabs(b.G(t)));
    }
    return worst;
}

}  // namespace meridian::exec
