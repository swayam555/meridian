# eval: Sharpe statistics, PSR/DSR/MinTRL, PBO (CSCV), purged K-fold, CPCV, metrics, stationary bootstrap.
meridian_add_library(eval
  SOURCES src/sharpe.cpp src/pbo.cpp src/cv.cpp src/metrics.cpp src/bootstrap.cpp
  DEPS numerics)

meridian_add_test(eval sharpe             tests/test_sharpe.cpp             "unit")
meridian_add_test(eval dsr                tests/test_dsr.cpp                "unit")
meridian_add_test(eval pbo                tests/test_pbo.cpp                "unit;diff")
meridian_add_test(eval pbo_slow           tests/test_pbo_slow.cpp           "slow")
meridian_add_test(eval purged_cv          tests/test_purged_cv.cpp          "prop")
meridian_add_test(eval cpcv               tests/test_cpcv.cpp               "unit")
meridian_add_test(eval metrics            tests/test_metrics.cpp            "unit")
meridian_add_test(eval bootstrap_parallel tests/test_bootstrap_parallel.cpp "stat;parallel")

meridian_add_app(eval eval apps/mer_eval.cpp)
meridian_add_bench(eval eval bench/bench_eval.cpp)
