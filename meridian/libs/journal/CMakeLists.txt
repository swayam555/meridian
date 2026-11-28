# journal: mmap segmented write-ahead journal, recovery, sparse index, replay/snapshot protocol, KV state machine.
# Depends on core (crc32c, hash, types).
meridian_add_library(journal
  SOURCES src/format.cpp src/writer.cpp src/reader.cpp src/recovery.cpp src/replay.cpp src/kv_state_machine.cpp
  DEPS core)

meridian_add_test(journal format       tests/test_format.cpp       "unit")
meridian_add_test(journal write_read   tests/test_write_read.cpp   "unit")
meridian_add_test(journal recovery     tests/test_recovery.cpp     "unit")
meridian_add_test(journal roll         tests/test_roll.cpp         "unit;parallel")
meridian_add_test(journal index        tests/test_index.cpp        "unit")
meridian_add_test(journal replay       tests/test_replay.cpp       "diff")
meridian_add_test(journal crash_sim    tests/test_crash_sim.cpp    "unit")
meridian_add_test(journal fuzz_segment_sweep tests/test_fuzz_segment.cpp "fuzz")


meridian_add_app(journal journal_tool apps/mer_journal_tool.cpp)
meridian_add_bench(journal journal bench/bench_journal.cpp)
meridian_add_fuzz(journal segment fuzz/fuzz_segment.cpp ITERS 20000)
