// Merton (1976) jump-diffusion closed-form series (oracle for Fourier engines).
#pragma once

namespace meridian::pricing {

// sum_{n < terms} Poisson(lambda (1 + kbar) T; n) * BS(S, K, T, r_n, q, sigma_n), kbar = e^{mu_j + sigma_j^2/2} - 1,
// sigma_n^2 = sigma^2 + n sigma_j^2 / T, r_n = r - lambda kbar + n ln(1 + kbar) / T. Must agree with merton_cf.
[[nodiscard]] double merton_series(double S, double K, double T, double r, double q, double sigma, double lambda,
                                   double mu_j, double sigma_j, bool call, int terms = 200);

}  // namespace meridian::pricing
