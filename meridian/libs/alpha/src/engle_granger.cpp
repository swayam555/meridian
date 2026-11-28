#include <cmath>
#include <stdexcept>

#include <qc/stats.hpp>

#include "meridian/alpha/cointegration.hpp"

namespace meridian::alpha {

EgResult engle_granger(std::span<const double> y, std::span<const double> x) {
    if (y.size() != x.size()) throw std::invalid_argument("engle_granger: size mismatch");
    if (y.size() < 30) throw std::invalid_argument("engle_granger: needs at least 30 observations");
    const auto ols = qc::ols(x, y);  // throws if x is constant
    EgResult out;
    out.alpha = ols.intercept, out.beta = ols.slope;
    out.resid.resize(y.size());
    for (std::size_t i = 0; i < y.size(); ++i) out.resid[i] = y[i] - out.alpha - out.beta * x[i];
    // The regression already absorbed the constant, so the ADF on the residuals has no deterministic terms; the
    // critical values are those of MacKinnon (2010) for N = 2 variables with a constant.
    out.resid_adf = adf(out.resid, Trend::None);
    const std::int64_t T = out.resid_adf.nobs;
    out.resid_adf.crit1 = adf_critical(Trend::Const, 0.01, T, 2);
    out.resid_adf.crit5 = adf_critical(Trend::Const, 0.05, T, 2);
    out.resid_adf.crit10 = adf_critical(Trend::Const, 0.10, T, 2);
    out.resid_adf.pvalue_approx = adf_pvalue(out.resid_adf.stat, Trend::Const, 2);
    out.crit5 = out.resid_adf.crit5;
    return out;
}

}  // namespace meridian::alpha
