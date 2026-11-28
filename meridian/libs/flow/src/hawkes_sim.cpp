// Hawkes parameters, state, exact simulation, likelihood and time-rescaling residuals.
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

#include "meridian/flow/hawkes.hpp"

namespace meridian::flow {

using numerics::Mat;

void HawkesParams::validate() const {
    const int d = dim();
    if (d < 1) throw std::invalid_argument("HawkesParams: mu is empty");
    if (alpha.rows != d || alpha.cols != d) throw std::invalid_argument("HawkesParams: alpha has wrong shape");
    if (beta.rows != d || beta.cols != d) throw std::invalid_argument("HawkesParams: beta has wrong shape");
    for (int i = 0; i < d; ++i) {
        if (!(mu[static_cast<std::size_t>(i)] > 0.0))
            throw std::invalid_argument("HawkesParams: mu[" + std::to_string(i) + "] must be > 0");
        for (int j = 0; j < d; ++j) {
            if (!(alpha(i, j) >= 0.0)) throw std::invalid_argument("HawkesParams: alpha must be >= 0");
            if (!(beta(i, j) > 0.0)) throw std::invalid_argument("HawkesParams: beta must be > 0");
        }
    }
    const double rho = qc::spectral_radius_nonneg(branching_matrix(*this));
    if (!(rho < 1.0))
        throw std::invalid_argument("HawkesParams: spectral radius of G = " + std::to_string(rho) + " must be < 1");
}

Mat branching_matrix(const HawkesParams& p) {
    Mat G(p.dim(), p.dim());
    for (int i = 0; i < p.dim(); ++i)
        for (int j = 0; j < p.dim(); ++j) G(i, j) = p.alpha(i, j) / p.beta(i, j);
    return G;
}

numerics::Vec hawkes_stationary_mean(const HawkesParams& p) {
    p.validate();  // includes the spectral radius check
    const Mat G = branching_matrix(p);
    Mat A = Mat::identity(p.dim());
    for (int i = 0; i < p.dim(); ++i)
        for (int j = 0; j < p.dim(); ++j) A(i, j) -= G(i, j);
    return qc::solve_lu(A, p.mu);
}

HawkesParams params_from_rates(const Mat& G, const Mat& beta, std::span<const double> lambda_bar) {
    const int d = G.rows;
    if (G.cols != d || beta.rows != d || beta.cols != d || static_cast<int>(lambda_bar.size()) != d)
        throw std::invalid_argument("params_from_rates: inconsistent dimensions");
    const double rho = qc::spectral_radius_nonneg(G);
    if (!(rho < 1.0))
        throw std::invalid_argument("params_from_rates: spectral radius " + std::to_string(rho) + " must be < 1");
    HawkesParams p;
    p.mu.assign(static_cast<std::size_t>(d), 0.0);
    p.alpha = Mat(d, d);
    p.beta = beta;
    for (int i = 0; i < d; ++i) {
        double m = lambda_bar[static_cast<std::size_t>(i)];
        for (int j = 0; j < d; ++j) {
            m -= G(i, j) * lambda_bar[static_cast<std::size_t>(j)];
            p.alpha(i, j) = G(i, j) * beta(i, j);
        }
        if (!(m > 0.0)) throw std::invalid_argument("params_from_rates: mu[" + std::to_string(i) + "] must be > 0");
        p.mu[static_cast<std::size_t>(i)] = m;
    }
    return p;
}

HawkesParams with_branching_ratio(const Mat& G_shape, const Mat& beta, std::span<const double> lambda_bar,
                                  double target) {
    if (!(target >= 0.0 && target < 1.0)) throw std::invalid_argument("with_branching_ratio: target must be in [0,1)");
    const double rho = qc::spectral_radius_nonneg(G_shape);
    Mat G = G_shape;
    if (rho > 0.0)
        for (double& g : G.a) g *= target / rho;
    return params_from_rates(G, beta, lambda_bar);
}

HawkesState::HawkesState(const HawkesParams& p)
    : p_(p), S_(static_cast<std::size_t>(p.dim()) * static_cast<std::size_t>(p.dim()), 0.0) {}

void HawkesState::decay_to(double t) noexcept {
    const double dt = t - t_;
    if (dt > 0.0) {
        const int d = p_.dim();
        for (int i = 0; i < d; ++i)
            for (int j = 0; j < d; ++j) S_[static_cast<std::size_t>(i * d + j)] *= std::exp(-p_.beta(i, j) * dt);
    }
    t_ = t;
}

void HawkesState::add_event(int j) noexcept {
    const int d = p_.dim();
    for (int i = 0; i < d; ++i) S_[static_cast<std::size_t>(i * d + j)] += p_.alpha(i, j);
}

double HawkesState::intensity(int i) const noexcept {
    double s = p_.mu[static_cast<std::size_t>(i)];
    for (int j = 0; j < p_.dim(); ++j) s += S_[static_cast<std::size_t>(i * p_.dim() + j)];
    return s;
}

double HawkesState::total_intensity() const noexcept {
    double s = 0.0;
    for (int i = 0; i < p_.dim(); ++i) s += intensity(i);
    return s;
}

double HawkesState::compensator(int i, double dt) const noexcept {
    double s = p_.mu[static_cast<std::size_t>(i)] * dt;
    for (int j = 0; j < p_.dim(); ++j)
        s += S_[static_cast<std::size_t>(i * p_.dim() + j)] * (-std::expm1(-p_.beta(i, j) * dt)) / p_.beta(i, j);
    return s;
}

std::vector<HawkesEvent> simulate_hawkes(const HawkesParams& p, double T, qc::RngStream& rng) {
    p.validate();
    HawkesState st(p);
    std::vector<HawkesEvent> ev;
    while (true) {
        const double lbar = st.total_intensity();  // intensities only decay until the next event
        const double t_new = st.time() + rng.exponential() / lbar;
        if (t_new > T) break;
        st.decay_to(t_new);
        const double lam = st.total_intensity();
        if (rng.uniform() * lbar <= lam) {
            const double u = rng.uniform() * lam;
            double c = 0.0;
            int idx = p.dim() - 1;
            for (int i = 0; i < p.dim(); ++i) {
                c += st.intensity(i);
                if (c >= u) {
                    idx = i;
                    break;
                }
            }
            ev.push_back({t_new, idx});
            st.add_event(idx);
        }
    }
    return ev;
}

std::vector<std::vector<double>> hawkes_simulate(const HawkesParams& p, double T, qc::RngStream& rng) {
    const std::vector<HawkesEvent> ev = simulate_hawkes(p, T, rng);
    std::vector<std::vector<double>> out(static_cast<std::size_t>(p.dim()));
    for (const HawkesEvent& e : ev) out[static_cast<std::size_t>(e.type)].push_back(e.t);
    return out;
}

std::vector<HawkesEvent> merge_events(const std::vector<std::vector<double>>& times) {
    std::vector<HawkesEvent> ev;
    for (std::size_t i = 0; i < times.size(); ++i)
        for (double t : times[i]) ev.push_back({t, static_cast<int>(i)});
    std::stable_sort(ev.begin(), ev.end(), [](const HawkesEvent& a, const HawkesEvent& b) { return a.t < b.t; });
    return ev;
}

double hawkes_loglik(const HawkesParams& p, std::span<const HawkesEvent> events, double T) {
    HawkesState st(p);
    double ll = 0.0;
    for (const HawkesEvent& e : events) {
        const double dt = e.t - st.time();
        for (int i = 0; i < p.dim(); ++i) ll -= st.compensator(i, dt);
        st.decay_to(e.t);
        ll += std::log(st.intensity(e.type));
        st.add_event(e.type);
    }
    const double dt = T - st.time();
    for (int i = 0; i < p.dim(); ++i) ll -= st.compensator(i, dt);
    return ll;
}

std::vector<std::vector<double>> rescaled_interarrivals(const HawkesParams& p, std::span<const HawkesEvent> events,
                                                        double /*T*/) {
    HawkesState st(p);
    const auto d = static_cast<std::size_t>(p.dim());
    std::vector<double> acc(d, 0.0);
    std::vector<std::vector<double>> out(d);
    for (const HawkesEvent& e : events) {
        const double dt = e.t - st.time();
        for (int i = 0; i < p.dim(); ++i) acc[static_cast<std::size_t>(i)] += st.compensator(i, dt);
        st.decay_to(e.t);
        out[static_cast<std::size_t>(e.type)].push_back(acc[static_cast<std::size_t>(e.type)]);
        acc[static_cast<std::size_t>(e.type)] = 0.0;
        st.add_event(e.type);
    }
    return out;
}

std::vector<double> hawkes_residuals(const HawkesParams& p, const std::vector<std::vector<double>>& times, int dim) {
    if (static_cast<int>(times.size()) != p.dim() || dim < 0 || dim >= p.dim())
        throw std::invalid_argument("hawkes_residuals: dimension mismatch");
    const std::vector<HawkesEvent> ev = merge_events(times);
    const double T = ev.empty() ? 0.0 : ev.back().t;
    return rescaled_interarrivals(p, ev, T)[static_cast<std::size_t>(dim)];
}

}  // namespace meridian::flow
