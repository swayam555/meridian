# numerics: dense linalg, symmetric eigen, QP (ADMM + Goldfarb-Idnani), LM, roots, quadrature, special functions.
meridian_add_library(numerics
  SOURCES src/linalg.cpp src/eigen.cpp src/qp_admm.cpp src/qp_active_set.cpp src/optim.cpp src/lm.cpp
          src/quadrature.cpp src/special.cpp src/mittag_leffler.cpp src/quantile.cpp
  DEPS)

meridian_add_test(numerics linalg tests/test_linalg.cpp "prop")
meridian_add_test(numerics eigen tests/test_eigen.cpp "prop")
meridian_add_test(numerics qp tests/test_qp.cpp "unit")
meridian_add_test(numerics qp_random tests/test_qp_random.cpp "diff")
meridian_add_test(numerics lm tests/test_lm.cpp "unit")
meridian_add_test(numerics roots tests/test_roots.cpp "unit")
meridian_add_test(numerics quadrature tests/test_quadrature.cpp "unit")
meridian_add_test(numerics special tests/test_special.cpp "unit")
meridian_add_test(numerics quantile tests/test_quantile.cpp "unit")

meridian_add_app(numerics numerics_demo apps/mer_numerics_demo.cpp)
meridian_add_bench(numerics numerics bench/bench_numerics.cpp)
