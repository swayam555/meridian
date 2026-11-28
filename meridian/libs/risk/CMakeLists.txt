# risk: VaR/ES (hist, parametric, Cornish-Fisher, parallel MC), GARCH(1,1), EWMA, Ledoit-Wolf, POT/GPD, Hill, VaR backtests, RMT.
meridian_add_library(risk
  SOURCES src/var_hist_param.cpp src/var_mc.cpp src/garch.cpp src/ewma.cpp src/shrinkage.cpp src/evt.cpp
          src/backtest_tests.cpp src/rmt.cpp
  DEPS numerics)

meridian_add_test(risk var tests/test_var.cpp "unit")
meridian_add_test(risk var_mc_parallel tests/test_var_mc_parallel.cpp "stat;parallel")
meridian_add_test(risk garch tests/test_garch.cpp "unit")
meridian_add_test(risk garch_slow tests/test_garch_slow.cpp "stat;slow")
meridian_add_test(risk ewma tests/test_ewma.cpp "unit")
meridian_add_test(risk ledoit_wolf tests/test_ledoit_wolf.cpp "unit")
meridian_add_test(risk evt tests/test_evt.cpp "stat")
meridian_add_test(risk evt_slow tests/test_evt_slow.cpp "stat;slow")
meridian_add_test(risk kupiec tests/test_kupiec.cpp "unit")
meridian_add_test(risk christoffersen tests/test_christoffersen.cpp "unit")
meridian_add_test(risk rmt tests/test_rmt.cpp "unit")
meridian_add_test(risk rmt_slow tests/test_rmt_slow.cpp "stat;slow")

meridian_add_app(risk risk apps/mer_risk.cpp)
meridian_add_bench(risk risk bench/bench_risk.cpp)

# CLI smoke: Kupiec LR(250, 5) through mer_risk.
add_test(NAME mer.risk.cli_smoke COMMAND mer_risk backtest --n=250 --x=5 --p=0.01 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(mer.risk.cli_smoke PROPERTIES LABELS "unit" PASS_REGULAR_EXPRESSION "LR=1\\.9568")
