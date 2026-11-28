// EM calibration of exponential-kernel Hawkes processes.
#include <cmath>
#include <stdexcept>
#include <string>
#include <utility>

#include "meridian/flow/hawkes.hpp"

namespace meridian::flow {

using numerics::Mat;

EmStep em_step(std::span<const HawkesEvent> events, double T, const HawkesParams& p) {
    const int d = p.dim();
    const auto ud = static_cast<std::size_t>(d);
    bool uniform_beta = true;
    for (int i = 0; i < d; ++i)
        for (int j = 0; j < d; ++j)
            if (p.beta(i, j) != p.beta(0, 0)) uniform_beta = false;
    // A_ij = sum over past type-j events of exp(-beta_ij (t - t_k)); C_ij = integrated kernel mass seen before T.
    std::vector<double> A(ud * ud, 0.0), num_mu(ud, 0.0), num_a(ud * ud, 0.0), C(ud * ud, 0.0);
    double ll = 0.0, t_prev = 0.0;
    for (const HawkesEvent& e : events) {
        const double dt = e.t - t_prev;
        if (uniform_beta) {
            const double f = std::exp(-p.beta(0, 0) * dt);
            for (double& a : A) a *= f;
        } else {
            for (int i = 0; i < d; ++i)
                for (int j = 0; j < d; ++j) A[static_cast<std::size_t>(i * d + j)] *= std::exp(-p.beta(i, j) * dt);
        }
        t_prev = e.t;
        const auto i = static_cast<std::size_t>(e.type);
        double lam = p.mu[i];
        for (std::size_t j = 0; j < ud; ++j) lam += p.alpha(e.type, static_cast<int>(j)) * A[i * ud + j];
        ll += std::log(lam);
        num_mu[i] += p.mu[i] / lam;
        for (std::size_t j = 0; j < ud; ++j)
            num_a[i * ud + j] += p.alpha(e.type, static_cast<int>(j)) * A[i * ud + j] / lam;
        for (std::size_t r = 0; r < ud; ++r) A[r * ud + i] += 1.0;
        for (int r = 0; r < d; ++r)
            C[static_cast<std::size_t>(r) * ud + i] += -std::expm1(-p.beta(r, e.type) * (T - e.t)) / p.beta(r, e.type);
    }
    EmStep out;
    out.params = p;
    double comp = 0.0;
    for (std::size_t i = 0; i < ud; ++i) {
        comp += p.mu[i] * T;
        for (std::size_t j = 0; j < ud; ++j) comp += p.alpha(static_cast<int>(i), static_cast<int>(j)) * C[i * ud + j];
    }
    out.loglik = ll - comp;
    for (std::size_t i = 0; i < ud; ++i) {
        out.params.mu[i] = num_mu[i] / T;
        for (std::size_t j = 0; j < ud; ++j)
            out.params.alpha(static_cast<int>(i), static_cast<int>(j)) =
                C[i * ud + j] > 0.0 ? num_a[i * ud + j] / C[i * ud + j] : 0.0;
    }
    return out;
}

HawkesParams default_em_init(std::span<const HawkesEvent> events, double T, const Mat& beta) {
    HawkesParams p;
    const int d = beta.rows;
    p.beta = beta;
    p.alpha = Mat(d, d);
    std::vector<double> n(static_cast<std::size_t>(d), 0.0);
    for (const HawkesEvent& e : events) n[static_cast<std::size_t>(e.type)] += 1.0;
    p.mu.resize(n.size());
    for (int i = 0; i < d; ++i) {
        p.mu[static_cast<std::size_t>(i)] = 0.5 * n[static_cast<std::size_t>(i)] / T;
        for (int j = 0; j < d; ++j) p.alpha(i, j) = 0.1 * beta(i, j);
    }
    return p;
}

EmResult fit_em(std::span<const HawkesEvent> events, double T, const Mat& beta, const HawkesParams& init,
                const EmOptions& opt) {
    const int d = beta.rows;
    if (init.dim() != d) throw std::invalid_argument("fit_em: init dimension != beta dimension");
    if (!(T > 0.0)) throw std::invalid_argument("fit_em: T must be > 0");
    std::vector<int> cnt(static_cast<std::size_t>(d), 0);
    double prev = 0.0;
    for (const HawkesEvent& e : events) {
        if (e.type < 0 || e.type >= d) throw std::invalid_argument("fit_em: event type out of range");
        if (!(e.t > 0.0 && e.t <= T)) throw std::invalid_argument("fit_em: event time outside (0,T]");
        if (e.t < prev) throw std::invalid_argument("fit_em: events not sorted by time");
        prev = e.t;
        ++cnt[static_cast<std::size_t>(e.type)];
    }
    for (int i = 0; i < d; ++i)
        if (cnt[static_cast<std::size_t>(i)] < 10)
            throw std::invalid_argument("fit_em: dimension " + std::to_string(i) + " has fewer than 10 events");
    EmResult res;
    HawkesParams cur = init;
    cur.beta = beta;
    for (int it = 0; it < opt.max_iter; ++it) {
        EmStep s = em_step(events, T, cur);
        res.loglik_trace.push_back(s.loglik);
        res.iterations = it + 1;
        if (it > 0) {
            const double prevl = res.loglik_trace[res.loglik_trace.size() - 2];
            if (std::fabs(s.loglik - prevl) <= opt.rel_tol * std::fabs(s.loglik)) {
                res.converged = true;
                break;
            }
        }
        cur = std::move(s.params);
    }
    res.params = std::move(cur);
    return res;
}

HawkesFit hawkes_fit_em(const std::vector<std::vector<double>>& times, double T, int dims, int max_iter) {
    if (dims < 1 || static_cast<int>(times.size()) != dims)
        throw std::invalid_argument("hawkes_fit_em: times.size() must equal dims >= 1");
    if (max_iter < 1) throw std::invalid_argument("hawkes_fit_em: max_iter must be >= 1");
    if (!(T > 0.0)) throw std::invalid_argument("hawkes_fit_em: T must be > 0");
    const std::vector<HawkesEvent> ev = merge_events(times);
    if (ev.empty()) throw std::invalid_argument("hawkes_fit_em: no events");
    const double rate = static_cast<double>(ev.size()) / (T * dims);

    // Warm start across beta values keeps the branching matrix G = alpha/beta.
    HawkesParams warm;
    auto fit_at = [&](double log_beta, int iters, double tol) {
        const double b = std::exp(log_beta);
        Mat beta(dims, dims);
        for (double& x : beta.a) x = b;
        HawkesParams init = default_em_init(ev, T, beta);
        if (warm.dim() == dims) {
            init.mu = warm.mu;
            for (int i = 0; i < dims; ++i)
                for (int j = 0; j < dims; ++j) init.alpha(i, j) = warm.alpha(i, j) / warm.beta(i, j) * b;
        }
        return fit_em(ev, T, beta, init, {iters, tol});
    };
    auto score = [&](double log_beta) {
        const EmResult r = fit_at(log_beta, std::min(max_iter, 60), 1e-9);
        warm = r.params;
        return hawkes_loglik(r.params, ev, T);
    };
    // Coarse grid over beta / mean rate in [1e-2, 1e3], then golden section around the best point.
    const double lo0 = std::log(rate * 1e-2), step = std::log(10.0) / 2.0;
    double best_x = lo0, best_v = -1e300;
    for (int k = 0; k <= 10; ++k) {
        const double x = lo0 + k * step;
        const double v = score(x);
        if (v > best_v) best_v = v, best_x = x;
    }
    double a = best_x - step, b = best_x + step;
    const double g = 0.5 * (std::sqrt(5.0) - 1.0);
    double c = b - g * (b - a), d = a + g * (b - a);
    double fc = score(c), fd = score(d);
    for (int it = 0; it < 16 && b - a > 5e-3; ++it) {
        if (fc > fd) {
            b = d, d = c, fd = fc;
            c = b - g * (b - a), fc = score(c);
        } else {
            a = c, c = d, fc = fd;
            d = a + g * (b - a), fd = score(d);
        }
    }
    const EmResult r = fit_at(fc > fd ? c : d, max_iter, 1e-10);
    return {r.params, hawkes_loglik(r.params, ev, T), r.iterations, r.converged};
}

}  // namespace meridian::flow
