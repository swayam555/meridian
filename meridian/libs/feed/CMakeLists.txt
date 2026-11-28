# feed (WP-08): ITCH 5.0-style codec, MoldUDP64 framing, file framing, engine -> ITCH publisher, L3 book builder.
meridian_add_library(feed
  SOURCES src/itch_codec_system.cpp src/itch_codec_orders.cpp src/itch_decode.cpp src/mold.cpp src/itch_file.cpp
          src/publisher.cpp src/l3_book.cpp
  DEPS core exchange)

meridian_add_test(feed publisher           tests/test_publisher.cpp           "unit")
meridian_add_test(feed l3_consistency      tests/test_l3_consistency.cpp      "diff")
meridian_add_test(feed l3_consistency_slow tests/test_l3_consistency_slow.cpp "diff;slow")
meridian_add_test(feed itch_lengths        tests/test_itch_lengths.cpp        "unit")
meridian_add_test(feed itch_roundtrip      tests/test_itch_roundtrip.cpp      "unit;prop")
meridian_add_test(feed itch_golden         tests/test_itch_golden.cpp         "unit")
meridian_add_test(feed mold                tests/test_mold.cpp                "unit")
meridian_add_test(feed gap_tracker         tests/test_gap_tracker.cpp         "unit")
meridian_add_test(feed fuzz_itch_smoke     tests/test_fuzz_itch_smoke.cpp     "unit;fuzz")
target_compile_definitions(mer_feed_fuzz_itch_smoke PRIVATE FEED_CORPUS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fuzz/corpus")

meridian_add_fuzz(feed itch fuzz/fuzz_itch.cpp ITERS 100000)
meridian_add_fuzz(feed mold fuzz/fuzz_mold.cpp ITERS 50000)
target_compile_definitions(mer_fuzz_itch PRIVATE FEED_CORPUS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fuzz/corpus")
target_compile_definitions(mer_fuzz_mold PRIVATE FEED_CORPUS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fuzz/corpus")

meridian_add_app(feed itch_tool apps/mer_itch_tool.cpp)
meridian_add_bench(feed feed bench/bench_feed.cpp)

# CLI smoke: gen -> decode -> book must reproduce the engine's visible book.
add_test(NAME mer.feed.cli_smoke COMMAND mer_itch_tool demo mer_itch_cli_smoke.itch --seed=3 --n=5000
         WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(mer.feed.cli_smoke PROPERTIES LABELS "unit"
                     PASS_REGULAR_EXPRESSION "hash\\(engine\\) == hash\\(rebuilt\\): yes")
