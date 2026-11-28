// The two feed fuzz targets and their seed corpora, shared by the fuzz executables and the smoke test.
#pragma once
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include "../apps/samples.hpp"
#include "../apps/session.hpp"
#include "meridian/core/bytes.hpp"
#include "meridian/core/fuzz.hpp"
#include "meridian/feed/mold.hpp"

#define FEED_FUZZ_ASSERT(c)                                                                      \
    do {                                                                                         \
        if (!(c)) {                                                                              \
            std::fprintf(stderr, "fuzz assertion failed: %s (%s:%d)\n", #c, __FILE__, __LINE__); \
            std::abort();                                                                        \
        }                                                                                        \
    } while (0)

namespace feedfuzz {
using namespace meridian;
using namespace meridian::feed;

// Re-encodes every decoded message (must give back the input bytes) and forwards it to the book.
class Checker final : public Handler {
  public:
    L3BookBuilder book;
    std::span<const std::byte> current;
    int hashed_unknowns = 0;
#define MERIDIAN_X(Name, Type, Method)                                                      \
    void Method(const Name& m) override {                                                   \
        std::array<std::byte, kMaxMessageBytes> back{};                                     \
        const std::size_t n = encode(m, back);                                              \
        FEED_FUZZ_ASSERT(n == message_length(Type) && current.size() >= n);                  \
        FEED_FUZZ_ASSERT(std::memcmp(back.data(), current.data(), n) == 0);                 \
        const std::uint64_t unknown = book.unknown_refs();                                  \
        const std::size_t count = book.order_count();                                       \
        const bool hash = hashed_unknowns < 4;                                              \
        const std::uint64_t before = hash ? book.state_hash() : 0;                          \
        static_cast<Handler&>(book).Method(m);                                              \
        if (book.unknown_refs() != unknown) { /* counted, not applied */                    \
            FEED_FUZZ_ASSERT(book.order_count() == count);                                  \
            FEED_FUZZ_ASSERT(!hash || book.state_hash() == before);                          \
            hashed_unknowns += hash;                                                        \
        }                                                                                   \
    }
    MERIDIAN_ITCH_MESSAGES(MERIDIAN_X)
#undef MERIDIAN_X
};

inline void itch_target(std::span<const std::byte> in) {
    Checker c;
    std::size_t off = 0, good = 0;
    while (off < in.size()) {
        c.current = in.subspan(off);
        const DecodeResult r = decode_one(c.current, c);
        FEED_FUZZ_ASSERT(r.consumed <= c.current.size());
        if (r.err == DecodeError::Truncated) break;
        if (r.err == DecodeError::UnknownType) {
            ++off;  // resynchronise byte by byte
            continue;
        }
        FEED_FUZZ_ASSERT(r.consumed == message_length(static_cast<char>(in[off])) && r.consumed > 0);
        good += r.err == DecodeError::None;
        off += r.consumed;
        if (good % 32 == 0) FEED_FUZZ_ASSERT(c.book.check().empty());
    }
    // Structure only: a mutated stream may legitimately cross a book (the input says so).
    FEED_FUZZ_ASSERT(c.book.check().empty());
    if (good > 0) core::fuzz_accept();
}

inline void mold_target(std::span<const std::byte> in) {
    MoldHeader h;
    std::vector<std::span<const std::byte>> msgs;
    const DecodeResult r = mold_decode(in, h, [&](std::span<const std::byte> m) {
        FEED_FUZZ_ASSERT(m.data() >= in.data() && m.data() + m.size() <= in.data() + in.size());
        msgs.push_back(m);
    });
    if (r.err == DecodeError::None) {
        FEED_FUZZ_ASSERT(r.consumed == in.size());
        FEED_FUZZ_ASSERT(msgs.size() == (h.count == kMoldEndOfSession ? 0u : h.count));
        std::size_t total = kMoldHeaderBytes;
        for (const auto& m : msgs) total += 2 + m.size();
        FEED_FUZZ_ASSERT(total == in.size());
        std::vector<std::byte> back(in.size());
        FEED_FUZZ_ASSERT(mold_encode(h, msgs, back) == in.size());
        FEED_FUZZ_ASSERT(std::equal(back.begin(), back.end(), in.begin()));
        Handler ignore;
        for (const auto& m : msgs) FEED_FUZZ_ASSERT(decode_one(m, ignore).consumed <= m.size());
        core::fuzz_accept();
    } else {
        FEED_FUZZ_ASSERT(msgs.empty() && r.consumed == 0);
    }
    // Gap tracker over every 20-byte slice read as a header: gaps are never negative, expected never goes back.
    MoldGapTracker t;
    for (std::size_t off = 0; off + kMoldHeaderBytes <= in.size(); off += kMoldHeaderBytes) {
        MoldHeader x;
        x.seq = core::load_be64(in.data() + off + 10);
        x.count = core::load_be16(in.data() + off + 18);
        const std::uint64_t before = t.expected();
        const auto gap = t.on_packet(x);
        FEED_FUZZ_ASSERT(t.expected() >= before);
        if (gap) FEED_FUZZ_ASSERT(gap->from <= gap->to && gap->from == before);
    }
}

using Corpus = std::vector<std::pair<std::string, std::vector<std::byte>>>;

// One message of each type, then a 200-message engine-generated stream split in two so each file is under 4 KiB.
inline Corpus itch_corpus() {
    Corpus out;
    const auto each = samples::one_of_each(7);
    for (const auto& m : each) {
        const char type = static_cast<char>(m[0]);
        // 'h' (operational halt) and 'H' differ only in case: spell the case out for case-insensitive file systems.
        out.emplace_back(std::string("msg_") + (type >= 'a' && type <= 'z' ? "lower_" : "") + type, m);
    }
    std::vector<std::vector<std::byte>> stream;
    session::Session s(5, [&](std::span<const std::byte> m) { stream.emplace_back(m.begin(), m.end()); });
    while (stream.size() < 200) s.step();
    for (int part = 0; part < 2; ++part) {
        std::vector<std::byte> bytes;
        for (int i = part * 100; i < (part + 1) * 100; ++i)
            bytes.insert(bytes.end(), stream[static_cast<std::size_t>(i)].begin(), stream[static_cast<std::size_t>(i)].end());
        out.emplace_back("stream_" + std::to_string(part), std::move(bytes));
    }
    return out;
}

inline Corpus mold_corpus() {
    const auto each = samples::one_of_each(11);
    const auto packet = [&](std::uint64_t seq, std::uint16_t count, std::size_t n) {
        MoldHeader h;
        std::memcpy(h.session, "MERIDIAN01", 10);
        h.seq = seq, h.count = count;
        std::vector<std::span<const std::byte>> msgs;
        for (std::size_t i = 0; i < n; ++i) msgs.emplace_back(each[(i * 3) % each.size()]);
        std::vector<std::byte> out(4096);
        out.resize(mold_encode(h, msgs, out));
        return out;
    };
    return {{"empty", packet(0, 0, 0)},
            {"one", packet(1, 1, 1)},
            {"fifty", packet(2, 50, 50)},
            {"heartbeat", packet(52, kMoldHeartbeat, 0)},
            {"end_of_session", packet(52, kMoldEndOfSession, 0)}};
}

// main() of a fuzz executable: without --corpus / --replay the checked-in seed corpus is used.
inline int run_main(int argc, char** argv, std::string dir, void (*target)(std::span<const std::byte>)) {
    std::vector<char*> args(argv, argv + argc);
    bool has_corpus = false;
    for (int i = 1; i < argc; ++i)
        has_corpus |= std::strcmp(argv[i], "--corpus") == 0 || std::strcmp(argv[i], "--replay") == 0;
    std::string flag = "--corpus";
    if (!has_corpus) {
        args.push_back(flag.data());
        args.push_back(dir.data());
    }
    return core::fuzz_main(static_cast<int>(args.size()), args.data(), target);
}

}  // namespace feedfuzz
