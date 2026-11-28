# exec (WP-17): Almgren-Chriss, Bertsimas-Lo, Obizhaeva-Wang, propagator, schedules, shortfall, strategy, impact experiment.
meridian_add_library(exec
  SOURCES src/almgren_chriss.cpp src/bertsimas_lo.cpp src/obizhaeva_wang.cpp src/kernels.cpp src/propagator.cpp
          src/schedules.cpp src/shortfall.cpp src/exec_strategy.cpp src/impact_experiment.cpp
  DEPS core numerics exchange backtest flow)

meridian_add_test(exec almgren_chriss          tests/test_almgren_chriss.cpp          "unit;stat")
meridian_add_test(exec bertsimas_lo            tests/test_bertsimas_lo.cpp            "unit;stat;parallel")
meridian_add_test(exec ow                      tests/test_ow.cpp                      "unit")
meridian_add_test(exec kernels                 tests/test_kernels.cpp                 "unit")
meridian_add_test(exec propagator              tests/test_propagator.cpp              "unit")
meridian_add_test(exec schedules               tests/test_schedules.cpp               "unit;prop")
meridian_add_test(exec shortfall               tests/test_shortfall.cpp               "unit")
meridian_add_test(exec exec_strategy           tests/test_exec_strategy.cpp           "unit")
meridian_add_test(exec impact_experiment_slow  tests/test_impact_experiment_slow.cpp  "slow;parallel")

meridian_add_app(exec impact apps/mer_impact.cpp)
meridian_add_app(exec exec apps/mer_exec.cpp)

add_test(NAME mer.exec.cli_smoke_frontier COMMAND mer_exec --mode=frontier WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(mer.exec.cli_smoke_frontier PROPERTIES LABELS "unit" PASS_REGULAR_EXPRESSION "Almgren-Chriss frontier")
add_test(NAME mer.exec.cli_smoke_run COMMAND mer_exec --mode=run --algo=pov --qty=30 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(mer.exec.cli_smoke_run PROPERTIES LABELS "unit" PASS_REGULAR_EXPRESSION "filled 30 ")
add_test(NAME mer.exec.cli_smoke_impact COMMAND mer_impact --seeds=3 --burn=300 --duration=30 --slices=10 --boot=50 --threads=2 --out=mer_impact_smoke.csv
         WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(mer.exec.cli_smoke_impact PROPERTIES LABELS "unit" PASS_REGULAR_EXPRESSION "OUTCOME:")
