# alpha (WP-18): ADF / Engle-Granger / Johansen, OU fit and Bertram bands, Kalman hedge, pairs strategy, features, signal strategy.
meridian_add_library(alpha
  SOURCES src/ls.cpp src/adf.cpp src/adf_tables.cpp src/engle_granger.cpp src/johansen.cpp src/johansen_tables.cpp
          src/ou.cpp src/bertram.cpp src/kalman.cpp src/pairs.cpp src/pairs_sim.cpp src/features.cpp
          src/signal_strategy.cpp
  DEPS core numerics exchange backtest flow ml eval)

meridian_add_test(alpha adf            tests/test_adf.cpp            "unit")
meridian_add_test(alpha adf_size_slow  tests/test_adf_size_slow.cpp  "slow")
meridian_add_test(alpha eg             tests/test_eg.cpp             "stat")
meridian_add_test(alpha johansen       tests/test_johansen.cpp       "stat")
meridian_add_test(alpha ou             tests/test_ou.cpp             "stat")
meridian_add_test(alpha bertram        tests/test_bertram.cpp        "unit")
meridian_add_test(alpha kalman         tests/test_kalman.cpp         "unit")
meridian_add_test(alpha pairs          tests/test_pairs.cpp          "unit;parallel")
meridian_add_test(alpha features       tests/test_features.cpp       "unit")
meridian_add_test(alpha signal_strategy tests/test_signal_strategy.cpp "stat")
meridian_add_test(alpha signal_pipeline_slow tests/test_signal_pipeline_slow.cpp "slow;parallel")

meridian_add_app(alpha pairs apps/mer_pairs.cpp)
meridian_add_app(alpha signal apps/mer_signal.cpp)
meridian_add_bench(alpha alpha bench/bench_alpha.cpp)

# CLI smoke: a short pair run (screening plus strategy) and a short signal pipeline.
add_test(NAME mer.alpha.cli_smoke_pairs COMMAND mer_pairs --seconds=900 --out=mer_pairs_smoke.csv WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(mer.alpha.cli_smoke_pairs PROPERTIES LABELS "unit" PASS_REGULAR_EXPRESSION "hash: [0-9a-f]+")
add_test(NAME mer.alpha.cli_smoke_signal COMMAND mer_signal --train_seconds=900 --test_seconds=600 --out=mer_signal_smoke.csv WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(mer.alpha.cli_smoke_signal PROPERTIES LABELS "unit" PASS_REGULAR_EXPRESSION "hash: [0-9a-f]+")
