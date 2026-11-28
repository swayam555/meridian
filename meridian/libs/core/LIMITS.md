# core: known limits

## WP-01

core: SpscRing is single-producer/single-consumer only. It relies on acquire/release ordering and has been checked
with tsan and a stress test, not formally verified. Using it from more than one producer is undefined. CRC32C is
software slicing-by-8 (no SSE4.2 intrinsics, so the zig cross build stays portable), roughly 1-2 GB/s. FNV-1a is
for state fingerprints, not security. The fuzz harness is a blind mutational fuzzer with an "accepted" feedback
bit, not coverage guided. It finds shallow parser bugs, not deep ones. Bench numbers are batch-timed because the
clock_gettime pair costs about 1.4 µs on this machine. Per-op latencies below about 20 ns are amortised averages,
not true tail latency.

Discovered while implementing:

- Measured on this machine (release, one idle run): crc32c about 2.3 GB/s on 4 KiB; the SPSC "hop" row is 64 pushes
  plus one cross-core drain per batch, so 12.5 ns/op is an amortised throughput figure, not a one-way latency.
- Fuzz harness selection and corpus policy (deviations that make the harness useful, all deterministic): each
  iteration draws two corpus indices with `uniform_int` and mutates the shorter entry; accepted inputs are counted
  but an exact duplicate (FNV-1a 64 of the bytes) is not stored twice; when the 4096-entry corpus is full a random
  entry is replaced only if the newcomer is not longer. `FuzzOptions::trace` was added (defaulted field).
- A blind 4-byte needle ("MER!") is 24 bits after the first byte: with a feedback bit that only says "starts with
  M" the corpus floods with junk and the needle is not found in 2e5 execs (measured: 0 hits, 192k accepts). The
  acceptance test therefore uses a graded feedback bit (accept an 'M'-prefixed input only when it extends the
  longest matching prefix of "MER!" seen so far). With seed 1 the needle is first hit at exec 139967 of 200000.
  Targets that want real progress must report finer feedback than a single "valid" bit.
- `fuzz_run` cannot observe a target abort in-process; the harness test therefore counts needle hits instead of
  aborting. After a real crash `crash_dir/last_input.bin` holds the input from the last multiple of 1000 (or the
  exact input with `--trace`), as specified.
- StateHasher `str()`/`bytes()` hash raw bytes with no length prefix so that `str("a")` equals the FNV reference
  vector; callers needing framing hash a length with `u64()` first.
- DeterministicMerger requires keys strictly increasing in (ts, seq) within a source and throws
  `std::invalid_argument` otherwise (or on push after seal). `key.source_id` passed to `push` is overridden by the
  `source_id` argument.
- Arena never runs destructors (`make<T>` requires trivially destructible T). Pool slots are value-initialised once
  and not re-initialised by `acquire`; releasing an index twice is not detected.
- CRC32C RFC 3720 B.4 constants for 32x0x00, 32x0xFF and bytes 0..31 matched the in-test bitwise reference; the
  descending-bytes vector 0x113FDB5C was also checked.
