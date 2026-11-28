# flow: Hawkes processes, agents, latent liquidity, market simulator, OFI, microprice.
meridian_add_library(flow
  SOURCES src/hawkes_sim.cpp src/hawkes_em.cpp src/agents_zi.cpp src/agents_takers.cpp src/latent.cpp
          src/market_sim.cpp src/ofi.cpp src/microprice.cpp
  DEPS core numerics exchange)

meridian_add_test(flow hawkes_sim             tests/test_hawkes_sim.cpp             "unit;stat")
meridian_add_test(flow hawkes_em              tests/test_hawkes_em.cpp              "unit;stat")
meridian_add_test(flow hawkes_em_slow         tests/test_hawkes_em_slow.cpp         "slow")
meridian_add_test(flow agents                 tests/test_agents.cpp                 "unit;stat")
meridian_add_test(flow latent                 tests/test_latent.cpp                 "unit;stat;parallel")
meridian_add_test(flow market_sim             tests/test_market_sim.cpp             "unit")
meridian_add_test(flow market_sim_determinism tests/test_market_sim_determinism.cpp "unit;parallel")
meridian_add_test(flow ofi                    tests/test_ofi.cpp                    "unit;stat")
meridian_add_test(flow microprice             tests/test_microprice.cpp             "unit;stat")

meridian_add_app(flow flow_sim apps/mer_flow_sim.cpp)
meridian_add_bench(flow flow bench/bench_flow.cpp)
