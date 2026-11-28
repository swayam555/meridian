// In-repo blind mutational fuzzer with an "accepted" feedback bit (no libFuzzer, not coverage guided).
#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>

namespace meridian::core {

struct FuzzOptions {
    std::uint64_t seed = 1;
    std::int64_t iters = 100000;
    std::size_t max_len = 4096;
    std::string corpus_dir;  // all regular files, sorted by name; empty/missing => one empty input
    std::string crash_dir = "fuzz_crashes";
    bool trace = false;  // write crash_dir/last_input.bin before EVERY exec (default: every 1000th)
};

struct FuzzReport {
    std::int64_t execs = 0, rejected = 0, accepted = 0;
    std::uint64_t corpus_hash = 0;  // FNV-1a over the accepted inputs, in order (length-prefixed)
    friend bool operator==(const FuzzReport&, const FuzzReport&) = default;
};

// Called by a target (same thread) to say it accepted the current input as well-formed; the input then joins the
// in-memory corpus (cap 4096).
void fuzz_accept() noexcept;

FuzzReport fuzz_run(const FuzzOptions&, const std::function<void(std::span<const std::byte>)>& target);

// CLI: --iters N --seed S --corpus DIR --crash-dir DIR --max-len N --trace --replay FILE. Returns 0 on success.
// --replay runs the target once on the file's bytes. Bad arguments return 2.
int fuzz_main(int argc, char** argv, const std::function<void(std::span<const std::byte>)>& target);

}  // namespace meridian::core
