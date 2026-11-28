# gateway (WP-10): binary TCP protocol, frame parser, sessions, epoll server, client, sequencer (journal + engine).
meridian_add_library(gateway
  SOURCES src/frame.cpp src/messages.cpp src/session.cpp src/sequencer.cpp src/server_io.cpp src/server_engine.cpp
          src/client.cpp
  DEPS core journal exchange feed)

meridian_add_app(gateway gateway_server apps/mer_gateway_server.cpp)
meridian_add_app(gateway gateway_crowd apps/mer_gateway_crowd.cpp)
meridian_add_app(gateway replay apps/mer_replay.cpp)

meridian_add_test(gateway frame             tests/test_frame.cpp             "unit")
meridian_add_test(gateway parser_chunking   tests/test_parser_chunking.cpp   "unit;prop")
meridian_add_test(gateway messages          tests/test_messages.cpp          "unit")
meridian_add_test(gateway session           tests/test_session.cpp           "unit;prop")
meridian_add_test(gateway sequencer_replay  tests/test_sequencer_replay.cpp  "diff")
meridian_add_test(gateway server_loopback   tests/test_server_loopback.cpp   "unit;parallel")
meridian_add_test(gateway server_stress     tests/test_server_stress.cpp     "unit;parallel;slow")

meridian_add_test(gateway fuzz_parser_smoke tests/test_fuzz_parser_smoke.cpp "unit;fuzz")
target_compile_definitions(mer_gateway_fuzz_parser_smoke PRIVATE GATEWAY_CORPUS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fuzz/corpus")
meridian_add_fuzz(gateway parser  fuzz/fuzz_parser.cpp  ITERS 200000)
meridian_add_fuzz(gateway session fuzz/fuzz_session.cpp ITERS 50000)
target_compile_definitions(mer_fuzz_parser PRIVATE GATEWAY_CORPUS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fuzz/corpus")
target_compile_definitions(mer_fuzz_session PRIVATE GATEWAY_CORPUS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fuzz/corpus")

# CLI smoke: an in-process server and crowd, replay hash compared. Nothing is left running.
add_test(NAME mer.gateway.cli_smoke COMMAND mer_gateway_crowd --clients 4 --orders 500 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(mer.gateway.cli_smoke PROPERTIES LABELS "unit" PASS_REGULAR_EXPRESSION "result: OK")

meridian_add_bench(gateway gateway bench/bench_gateway.cpp)
