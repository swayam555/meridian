#include "meridian/risk/rmt.hpp"

#include <cmath>
#include <stdexcept>

#include "meridian/numerics/eigen.hpp"

namespace meridian::risk {

MpBounds marchenko_pastur(double q, double sigma2) {
    if (!(q > 0.0 && q <= 1.0) || !(sigma2 > 0.0)) throw std::invalid_argument("marchenko_pastur: need 0 < q <= 1, sigma2 > 0");
    const double s = std::sqrt(q);
    return {sigma2 * (1.0 - s) * (1.0 - s), sigma2 * (1.0 + s) * (1.0 + s)};
}

numerics::Mat clip_eigenvalues(const numerics::Mat& corr, double q) {
    const int p = corr.rows;
    if (corr.cols != p || p == 0) throw std::invalid_argument("clip_eigenvalues: square matrix required");
    const double hi = marchenko_pastur(q).hi;
    const numerics::SymEig e = numerics::sym_eigen(corr);
    numerics::Vec lam = e.values;
    double noise = 0.0;
    int cnt = 0;
    for (const double l : lam) {
        if (l <= hi) {
            noise += l;
            ++cnt;
        }
    }
    if (cnt > 0) {
        for (double& l : lam) {
            if (l <= hi) l = noise / cnt;
        }
    }
    numerics::Mat out(p, p);
    for (int i = 0; i < p; ++i) {
        for (int j = 0; j <= i; ++j) {
            double s = 0.0;
            for (int k = 0; k < p; ++k) s += e.vectors(i, k) * lam[static_cast<std::size_t>(k)] * e.vectors(j, k);
            out(i, j) = out(j, i) = s;
        }
    }
    numerics::Vec d(static_cast<std::size_t>(p));
    for (int i = 0; i < p; ++i) d[static_cast<std::size_t>(i)] = std::sqrt(out(i, i));
    for (int i = 0; i < p; ++i) {
        for (int j = 0; j < p; ++j) out(i, j) /= d[static_cast<std::size_t>(i)] * d[static_cast<std::size_t>(j)];
    }
    return out;
}

}  // namespace meridian::risk
