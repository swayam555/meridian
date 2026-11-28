// Internal: generated critical-value tables (adf_tables.cpp, johansen_tables.cpp).
#pragma once

namespace meridian::alpha::detail {
inline constexpr int kTauMaxN = 6;  // variables N = 1..6 (N = 1 is the plain ADF test)
inline constexpr int kJohRows = 12; // n - r = 1..12

// [trend 0 none / 1 const / 2 const+trend][N - 1][level 1% / 5% / 10%][b_inf, b1, b2, b3]
extern const double kTauCrit[3][kTauMaxN][3][4];
// p-value surface (MacKinnon 1994): cut points and polynomial coefficients, [trend][N - 1]
extern const double kTauStar[3][kTauMaxN], kTauMin[3][kTauMaxN], kTauMax[3][kTauMaxN];
extern const double kTauSmallP[3][kTauMaxN][3], kTauLargeP[3][kTauMaxN][4];
// Johansen critical values [case 0 none / 1 const / 2 const+trend][n - r - 1][90% / 95% / 99%]
extern const double kJohTrace[3][kJohRows][3], kJohMaxEig[3][kJohRows][3];
}  // namespace meridian::alpha::detail
