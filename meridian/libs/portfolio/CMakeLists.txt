# portfolio: constraint builder, Markowitz, Black-Litterman, ERC, HRP, Kelly on top of the numerics QP.
meridian_add_library(portfolio
  SOURCES src/constraints.cpp src/markowitz.cpp src/max_sharpe.cpp src/black_litterman.cpp src/erc.cpp src/hrp.cpp
          src/kelly.cpp
  DEPS numerics risk)

meridian_add_test(portfolio min_var tests/test_min_var.cpp "unit")
meridian_add_test(portfolio mean_var tests/test_mean_var.cpp "unit")
meridian_add_test(portfolio max_sharpe tests/test_max_sharpe.cpp "unit")
meridian_add_test(portfolio bl tests/test_bl.cpp "unit")
meridian_add_test(portfolio erc tests/test_erc.cpp "prop")
meridian_add_test(portfolio hrp tests/test_hrp.cpp "unit")
meridian_add_test(portfolio kelly tests/test_kelly.cpp "unit")
meridian_add_test(portfolio turnover tests/test_turnover.cpp "prop")

meridian_add_app(portfolio portfolio apps/mer_portfolio.cpp)
meridian_add_bench(portfolio portfolio bench/bench_portfolio.cpp)
