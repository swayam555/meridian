# backtest (WP-13): strategy API, latency / queue / fee models, ledger, SimVenue, ReplayVenue, sweep.
meridian_add_library(backtest
  SOURCES src/fees.cpp src/ledger.cpp src/latency.cpp src/queue_model.cpp src/venue_core.cpp src/sim_venue.cpp
          src/sim_venue_multi.cpp src/replay_venue.cpp src/sweep.cpp src/demo_strategies.cpp
  DEPS core numerics exchange feed flow)

meridian_add_test(backtest fees                 tests/test_fees.cpp                 "unit")
meridian_add_test(backtest ledger               tests/test_ledger.cpp               "unit")
meridian_add_test(backtest latency              tests/test_latency.cpp              "unit")
meridian_add_test(backtest queue_models         tests/test_queue_models.cpp         "unit")
meridian_add_test(backtest sim_venue            tests/test_sim_venue.cpp            "unit")
meridian_add_test(backtest replay_venue         tests/test_replay_venue.cpp         "unit")
meridian_add_test(backtest sim_vs_replay        tests/test_sim_vs_replay.cpp        "diff")
meridian_add_test(backtest determinism_parallel tests/test_determinism_parallel.cpp "unit;parallel")
meridian_add_test(backtest no_lookahead         tests/test_no_lookahead.cpp         "unit")

meridian_add_app(backtest backtest apps/mer_backtest.cpp)
meridian_add_bench(backtest backtest bench/bench_backtest.cpp)

# CLI smoke: a short sim run and the same strategy replayed from a freshly recorded ITCH file.
add_test(NAME mer.backtest.cli_smoke_sim COMMAND mer_backtest --venue=sim --seconds=60 --burn=20 --out=mer_backtest_smoke_sim.csv
         WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(mer.backtest.cli_smoke_sim PROPERTIES LABELS "unit" PASS_REGULAR_EXPRESSION "hash: [0-9a-f]+")
add_test(NAME mer.backtest.cli_smoke_replay COMMAND mer_backtest --venue=replay --queue=prob2 --seconds=60 --burn=20 --out=mer_backtest_smoke_replay.csv
         WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(mer.backtest.cli_smoke_replay PROPERTIES LABELS "unit" PASS_REGULAR_EXPRESSION "hash: [0-9a-f]+")
