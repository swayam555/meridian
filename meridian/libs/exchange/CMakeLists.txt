# exchange: types, multi-symbol matching engine, reference engine, codec, invariants, save/load (WP-05); stops,
# icebergs, pegs, phases and auctions (WP-07).
meridian_add_library(exchange
  SOURCES src/engine.cpp src/engine_match.cpp src/engine_modify.cpp src/price_ladder.cpp src/order_map.cpp
          src/reference_engine.cpp src/invariants.cpp src/codec.cpp src/book_view.cpp
          src/engine_stops.cpp src/engine_iceberg.cpp src/engine_peg.cpp src/engine_auction.cpp src/engine_persist.cpp
          src/reference_engine_ext.cpp
  DEPS core)
target_include_directories(meridian_exchange PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)

# Shared test helpers: tests/scenario_util.hpp, apps/random_flow.hpp, fuzz/fuzz_target.hpp (relative includes).
meridian_add_test(exchange limit_basic       tests/test_limit_basic.cpp       "unit")
meridian_add_test(exchange market_ioc_fok    tests/test_market_ioc_fok.cpp    "unit")
meridian_add_test(exchange post_only         tests/test_post_only.cpp         "unit")
meridian_add_test(exchange modify            tests/test_modify.cpp            "unit")
meridian_add_test(exchange stp               tests/test_stp.cpp               "unit")
meridian_add_test(exchange multi_symbol      tests/test_multi_symbol.cpp      "unit")
meridian_add_test(exchange unsupported       tests/test_unsupported.cpp       "unit")
meridian_add_test(exchange save_load         tests/test_save_load.cpp         "unit;diff")
meridian_add_test(exchange hash              tests/test_hash.cpp              "unit")
meridian_add_test(exchange codec             tests/test_codec.cpp             "unit;prop")
meridian_add_test(exchange ladder            tests/test_ladder.cpp            "unit;prop")
meridian_add_test(exchange diff_random       tests/test_diff_random.cpp       "diff")
meridian_add_test(exchange diff_random_slow  tests/test_diff_random_slow.cpp  "diff;slow;parallel")
meridian_add_test(exchange stops             tests/test_stops.cpp             "unit")
meridian_add_test(exchange iceberg           tests/test_iceberg.cpp           "unit")
meridian_add_test(exchange peg               tests/test_peg.cpp               "unit")
meridian_add_test(exchange phases            tests/test_phases.cpp            "unit")
meridian_add_test(exchange auction           tests/test_auction.cpp           "unit;diff")
meridian_add_test(exchange uncross_price     tests/test_uncross_price.cpp     "unit")
meridian_add_test(exchange diff_full         tests/test_diff_full.cpp         "diff")
meridian_add_test(exchange diff_full_slow    tests/test_diff_full_slow.cpp    "diff;slow;parallel")
meridian_add_test(exchange fuzz_codec_corpus        tests/test_fuzz_codec.cpp        "unit;fuzz")

meridian_add_fuzz(exchange codec fuzz/fuzz_codec.cpp ITERS 50000)
target_compile_definitions(mer_fuzz_codec PRIVATE EXCHANGE_CORPUS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fuzz/corpus/codec")

meridian_add_app(exchange book apps/mer_book.cpp)
meridian_add_bench(exchange engine bench/bench_engine.cpp)
target_compile_definitions(mer_exchange_fuzz_codec_corpus PRIVATE EXCHANGE_CORPUS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fuzz/corpus/codec")

# CLI smoke: a seeded stream with the differential check against the reference engine.
add_test(NAME mer.exchange.cli_smoke COMMAND mer_book --seed=7 --n=5000 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(mer.exchange.cli_smoke PROPERTIES LABELS "unit"
                     PASS_REGULAR_EXPRESSION "differential check vs ReferenceEngine: identical")
foreach(sc auction stops iceberg)
  add_test(NAME mer.exchange.cli_scenario_${sc} COMMAND mer_book --scenario ${sc} WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
endforeach()
set_tests_properties(mer.exchange.cli_scenario_auction PROPERTIES LABELS "unit" PASS_REGULAR_EXPRESSION "UNCROSS +price")
set_tests_properties(mer.exchange.cli_scenario_stops PROPERTIES LABELS "unit" PASS_REGULAR_EXPRESSION "STOP FIRED")
set_tests_properties(mer.exchange.cli_scenario_iceberg PROPERTIES LABELS "unit" PASS_REGULAR_EXPRESSION "refill")
add_test(NAME mer.exchange.cli_smoke_full COMMAND mer_book --seed=7 --n=5000 --flow=full WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(mer.exchange.cli_smoke_full PROPERTIES LABELS "unit"
                     PASS_REGULAR_EXPRESSION "differential check vs ReferenceEngine: identical")
