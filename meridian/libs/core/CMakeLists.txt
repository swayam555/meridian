# core: types, arena/pool, SPSC ring, merger, crc32c, FNV hash, clock, rng purposes, bytes, registry, config,
# bench + fuzz harnesses. Depends on qc only.
meridian_add_library(core
  SOURCES src/arena.cpp src/crc32c.cpp src/hash.cpp src/config.cpp src/bench.cpp src/fuzz.cpp src/rng_purpose.cpp
  DEPS)

meridian_add_test(core arena_pool        tests/test_arena_pool.cpp        "unit")
meridian_add_test(core spsc              tests/test_spsc.cpp              "unit")
meridian_add_test(core spsc_stress       tests/test_spsc_stress.cpp       "unit;parallel;slow")
meridian_add_test(core merge             tests/test_merge.cpp             "unit;prop")
meridian_add_test(core crc32c            tests/test_crc32c.cpp            "unit;diff")
meridian_add_test(core hash              tests/test_hash.cpp              "unit")
meridian_add_test(core bytes             tests/test_bytes.cpp             "unit")
meridian_add_test(core config_registry   tests/test_config_registry.cpp   "unit")
meridian_add_test(core fuzz_harness      tests/test_fuzz_harness.cpp      "unit")
meridian_add_test(core bench_harness     tests/test_bench_harness.cpp     "unit")

meridian_add_bench(core core bench/bench_core.cpp)
meridian_add_app(core benchcmp apps/mer_benchcmp.cpp)
