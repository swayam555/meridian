# mm (WP-16): Avellaneda-Stoikov, GLFT (closed form and exact), estimators, market-making strategy, mer_mm.
meridian_add_library(mm
  SOURCES src/avellaneda_stoikov.cpp src/glft_closed.cpp src/glft_exact.cpp src/estimators.cpp src/mm_strategy.cpp
          src/grid_stats.cpp src/mm_experiment.cpp
  DEPS core numerics exchange backtest flow)

meridian_add_test(mm as_model tests/test_as_model.cpp "unit;parallel")
meridian_add_test(mm glft     tests/test_glft.cpp     "unit")
meridian_add_test(mm estimators tests/test_estimators.cpp "unit;stat")
meridian_add_test(mm grid_stats tests/test_grid_stats.cpp "unit")
meridian_add_test(mm mm_strategy tests/test_mm_strategy.cpp "unit;parallel")

meridian_add_app(mm mm apps/mer_mm.cpp)
meridian_add_test(mm mm_experiment_slow tests/test_mm_experiment_slow.cpp "slow;parallel")

add_test(NAME mer.mm.cli_smoke COMMAND mer_mm --model=glft --seeds=2 --seconds=60 --burn=20 --A=0.18 --k=0.6
         WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(mer.mm.cli_smoke PROPERTIES LABELS "unit" PASS_REGULAR_EXPRESSION "glft +0\\.1 ")
