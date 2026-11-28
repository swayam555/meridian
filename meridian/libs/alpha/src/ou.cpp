#include "meridian/alpha/ou.hpp"

#include <cmath>
#include <limits>
#include <stdexcept>

namespace meridian::alpha {

OuFit ou_fit(std::span<const double> x, double dt) {
    const std::size_t n = x.size();
    if (!(dt > 0.0)) throw std::invalid_argument("ou_fit: dt must be positive");
    if (n < 10) throw std::invalid_argument("ou_fit: needs at least 10 observations");
    const double N = static_cast<double>(n - 1);
    // Sums of the pairs (x_{t-1}, x_t); centred first for accuracy.
    const double c0 = x[0];
    double sx = 0, sy = 0;
    for (std::size_t t = 1; t < n; ++t) sx += x[t - 1] - c0, sy += x[t] - c0;
    const double mx = sx / N, my = sy / N;
    double sxx = 0, sxy = 0, syy = 0;
    for (std::size_t t = 1; t < n; ++t) {
        const double a = x[t - 1] - c0 - mx, b = x[t] - c0 - my;
        sxx += a * a, sxy += a * b, syy += b * b;
    }
    if (!(sxx > 0.0)) throw std::invalid_argument("ou_fit: constant series");
    OuFit f;
    const double b = sxy / sxx;
    const double a = (my - b * mx) + c0 * (1.0 - b);  // intercept on the original scale
    const double rss = std::max(0.0, syy - b * sxy);
    if (!(b > 0.0 && b < 1.0)) {
        f.theta = std::numeric_limits<double>::quiet_NaN();
        f.mu = f.sigma = f.half_life = f.se_theta = f.theta;
        return f;
    }
    f.ok = true;
    f.theta = -std::log(b) / dt;
    f.mu = a / (1.0 - b);
    const double var_e = rss / N;
    f.sigma = std::sqrt(var_e * 2.0 * f.theta / (1.0 - b * b));
    f.half_life = std::log(2.0) / f.theta;
    const double se_b = std::sqrt(rss / (N - 2.0) / sxx);
    f.se_theta = se_b / (b * dt);
    return f;
}

std::vector<double> ou_simulate(double theta, double mu, double sigma, double dt, std::int64_t n, qc::RngStream& rng) {
    if (!(theta > 0.0) || !(sigma > 0.0) || !(dt > 0.0) || n < 1) throw std::invalid_argument("ou_simulate: bad arguments");
    const double b = std::exp(-theta * dt);
    const double sd_step = sigma * std::sqrt((1.0 - b * b) / (2.0 * theta));
    const double sd_stat = sigma / std::sqrt(2.0 * theta);
    std::vector<double> x(static_cast<std::size_t>(n));
    x[0] = mu + sd_stat * rng.normal();
    for (std::size_t i = 1; i < x.size(); ++i) x[i] = mu + (x[i - 1] - mu) * b + sd_step * rng.normal();
    return x;
}

}  // namespace meridian::alpha
