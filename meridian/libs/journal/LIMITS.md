# journal: known limits

## WP-04

journal: writes go to MAP_SHARED pages, and flush() is msync(MS_ASYNC). The process can be killed at any point
without losing committed records (tested with SIGKILL), but there is **no power-loss durability claim**: no fsync
per record and no O_DIRECT. One writer per directory (flock). Readers in other processes see records only after
the release store of len. Recovery truncates at the first bad record and quarantines later segments as .orphan:
it does not try to salvage past corruption. Segment size is fixed at open time. Records larger than a segment are
rejected. Little-endian hosts only.

Deviations from ARCHITECTURE 6.2:

- The u32 at record offset 0 stores payload_len + 1, not payload_len, so that a zero-length payload still has a
  non-zero commit marker. 0 means uncommitted.
- The 64-byte segment header also holds index_every (offset 32) and a crc32c of bytes [8, 36) (offset 36). Without
  it a damaged capacity field could resize a segment during recovery. The magic word is stored last.
- RecoveryReport has an extra `orphaned` count, and there is an extra read-only `verify()`. `recover()` throws if a
  Writer holds the directory lock.
- Writer::append returns 0 (and writes nothing) for a record that cannot fit in an empty segment, and throws
  std::invalid_argument for ver == 0.
- The ctest `mer.journal.fuzz_segment` is the `mer_fuzz_segment` binary (2e4 iterations); the extra exhaustive
  single-byte and tear sweep is `mer.journal.fuzz_segment_sweep`.

Discovered while implementing:

- The CRC covers bytes [8, 32+len), not the length field. A corrupted length is caught because the CRC range then
  changes (probabilistically, as any CRC), by the fit check, or by the sequence check of the following record.
- A corrupted length that becomes 0 is indistinguishable from the end of the data if everything after it is also
  zero. If later bytes are non-zero it is reported as a torn tail and truncated.
- had_torn_tail / had_crc_error are classifications of what was found, not proof of the cause: a tear that leaves a
  non-zero length with missing payload bytes is reported as a CRC error. A sequence gap is reported under
  had_crc_error.
- Segments are sparse files (ftruncate). A full disk is therefore not reported by append(): the first store to an
  unbacked page raises SIGBUS.
- Directory entries are never fsynced, so a power loss could lose a newly created segment or snapshot file.
  write_snapshot is atomic against process death (tmp + rename), not against power loss.
- The Reader validates the CRC of every record it returns and stops at the first bad one. last_seq() does not check
  CRCs, so on a damaged, unrecovered journal it can exceed what next() delivers.
- A Reader that is live while another process runs recovery, or while a Writer replaces an empty undersized tail
  segment (re-opened with a larger segment_bytes), must be rewound or re-opened.
- The in-repo fuzzer is blind and mutates a patch list over one 3-record segment (no seed corpus on disk). Each
  exec does real file I/O (about 2e3 exec/s), so the 1e7-iteration hand-off runs of TESTPLAN 6.4 were not done:
  see the figures below.
- Long fuzz runs (release, mer_fuzz_segment --iters 200000, no crash): seed 1 accepted 73934, seed 2 accepted
  73091, seed 3 accepted 74202 (about 90 s per seed).
- Thread sanitizer sees the Writer and Reader through two separate mappings of the same file, so the passing tsan
  run of the live-reader test is not evidence that the acquire/release protocol is race free.
- Bench (bench/baseline.csv, one release run, page cache only, no fsync): append p50 about 103 ns (64 B), 241 ns
  (256 B), 866 ns (1 KiB), including segment rolls; append with one msync(MS_ASYNC) per 1000 records about 101 ns;
  replay into KvStateMachine about 96 ns per record.
