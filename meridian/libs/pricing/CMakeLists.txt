# pricing-I: moved rv (Dual, Black-Scholes, rBergomi) + Fourier pricing (COS, Lewis), Merton series, CRR tree.
# DEPS numerics: Lewis uses numerics::gauss_legendre.
meridian_add_library(pricing
  SOURCES src/black_scholes.cpp src/cf_bs_heston.cpp src/cf_levy.cpp src/cos.cpp src/lewis.cpp src/merton.cpp
          src/tree.cpp src/rough/rbergomi.cpp src/rough/rbergomi_pricer.cpp src/rough/skew.cpp
          src/sabr.cpp src/svi.cpp src/svi_calibrate.cpp src/ssvi.cpp src/arbitrage.cpp src/local_vol.cpp src/local_vol_mc.cpp
          src/heston_calibrate.cpp src/rough/rbergomi_calibration.cpp
  DEPS numerics)

meridian_add_test(pricing dual tests/test_dual.cpp "unit")
meridian_add_test(pricing bs_iv tests/test_bs_iv.cpp "unit")
meridian_add_test(pricing greeks tests/test_greeks.cpp "stat")
meridian_add_test(pricing rbergomi_port tests/test_rbergomi_port.cpp "stat")
meridian_add_test(pricing rbergomi_slow tests/test_rbergomi_slow.cpp "slow")
meridian_add_test(pricing determinism tests/test_determinism.cpp "unit;parallel")
meridian_add_test(pricing cf tests/test_cf.cpp "unit")
meridian_add_test(pricing cos tests/test_cos.cpp "diff")
meridian_add_test(pricing cos_heston tests/test_cos_heston.cpp "unit")
meridian_add_test(pricing lewis tests/test_lewis.cpp "diff")
meridian_add_test(pricing merton tests/test_merton.cpp "diff")
meridian_add_test(pricing tree tests/test_tree.cpp "unit")
meridian_add_test(pricing sabr tests/test_sabr.cpp "stat")
meridian_add_test(pricing svi tests/test_svi.cpp "unit")
meridian_add_test(pricing ssvi tests/test_ssvi.cpp "unit")
meridian_add_test(pricing arbitrage tests/test_arbitrage.cpp "unit")
meridian_add_test(pricing dupire tests/test_dupire.cpp "unit;parallel")
meridian_add_test(pricing local_vol_mc_slow tests/test_local_vol_mc_slow.cpp "slow")
meridian_add_test(pricing heston_calibrate tests/test_heston_calibrate.cpp "unit")
meridian_add_test(pricing rbergomi_calibration tests/test_rbergomi_calibration.cpp "stat")
meridian_add_test(pricing rbergomi_calibration_slow tests/test_rbergomi_calibration_slow.cpp "slow")

meridian_add_app(pricing price apps/mer_price.cpp)
meridian_add_app(pricing surface apps/mer_surface.cpp)
meridian_add_bench(pricing pricing bench/bench_pricing.cpp)

# CLI smoke: Heston FO oracle through mer_price (COS with c4 in the interval).
add_test(NAME mer.pricing.cli_smoke COMMAND mer_price --model=heston --method=cos --N=500 --L=12 --r=0 --q=0
         --convergence=1 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(mer.pricing.cli_smoke PROPERTIES LABELS "unit" PASS_REGULAR_EXPRESSION "price = 5\\.78515543")
add_test(NAME mer.pricing.surface_smoke COMMAND mer_surface --nmat=4 --nstrikes=11 --out=mer_surface_smoke.csv
         WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(mer.pricing.surface_smoke PROPERTIES LABELS "unit"
                     PASS_REGULAR_EXPRESSION "butterfly_ok=1 calendar_ok=1")
