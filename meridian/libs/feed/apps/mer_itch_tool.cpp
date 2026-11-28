// mer_itch_tool gen <file> [--seed=1] [--n=20000]   random engine session -> ITCH file, prints the engine book hash
//               decode <file> [--head=10]           per-message dump of the first messages and a summary
//               book <file> [--seed=S --n=N]        rebuild the L3 book; with seed/n re-run the engine and compare
//               validate <file>                     per-type counts and the first decode error; never aborts
//               demo [--seed=1] [--n=20000]         gen -> decode -> book in one run
// Exit status: 0 ok, 1 decode error or hash mismatch, 2 bad usage or unreadable file.
#include <array>
#include <cstdio>
#include <exception>
#include <map>
#include <string>

#include <qc/cli.hpp>

#include "meridian/core/bytes.hpp"
#include "meridian/feed/itch_file.hpp"
#include "session.hpp"

using namespace meridian;
using namespace meridian::feed;

namespace {
struct Scan {
    std::map<char, std::uint64_t> counts;
    std::uint64_t frames = 0, errors = 0, first_frame = 0, first_offset = 0;
    DecodeError first = DecodeError::None;
    char first_type = 0;
};

// Reads every frame, feeding good messages to `h`. Bad frames are counted and skipped.
Scan scan(const std::string& path, Handler& h, std::uint64_t head) {
    Scan s;
    ItchFileReader reader(path);
    std::span<const std::byte> m;
    std::uint64_t offset = 0;
    const auto fail = [&](DecodeError e, char type) {
        if (s.errors++ == 0) s.first = e, s.first_type = type, s.first_frame = s.frames, s.first_offset = offset;
    };
    while (reader.next(m)) {
        const char type = m.empty() ? '?' : static_cast<char>(m[0]);
        const std::size_t len = m.empty() ? 0 : message_length(type);
        DecodeError e = len == 0 ? DecodeError::UnknownType : m.size() != len ? DecodeError::BadLength : DecodeError::None;
        if (e == DecodeError::None) e = decode_one(m, h).err;
        if (e == DecodeError::None) ++s.counts[type];
        else fail(e, type);
        if (s.frames < head) {
            const std::uint16_t locate = m.size() >= 3 ? core::load_be16(m.data() + 1) : 0;
            const std::uint64_t ts = m.size() >= 11 ? core::load_be48(m.data() + 5) : 0;
            std::printf("%6llu  %c  len=%-3zu locate=%-3u ts=%llu %s\n", (unsigned long long)s.frames, type, m.size(),
                        locate, (unsigned long long)ts, e == DecodeError::None ? "" : to_string(e));
        }
        offset += 2 + m.size();
        ++s.frames;
    }
    if (reader.truncated()) fail(DecodeError::Truncated, '?');
    return s;
}

void report(const Scan& s) {
    std::printf("frames %llu, errors %llu\n", (unsigned long long)s.frames, (unsigned long long)s.errors);
    for (const auto& [type, n] : s.counts) std::printf("  %c %llu\n", type, (unsigned long long)n);
    if (s.errors != 0)
        std::printf("first error: %s (type '%c') at frame %llu, byte offset %llu\n", to_string(s.first), s.first_type,
                    (unsigned long long)s.first_frame, (unsigned long long)s.first_offset);
}

std::uint64_t generate(const std::string& path, std::uint64_t seed, std::int64_t n) {
    ItchFileWriter w(path);
    session::Session s(seed, [&](std::span<const std::byte> m) { w.write(m); });
    for (std::int64_t i = 0; i < n; ++i) s.step();
    s.finish();
    w.flush();
    if (!w.ok()) throw std::runtime_error("write failed: " + path);
    std::printf("wrote %s: %llu messages from %lld commands (%llu trades)\n", path.c_str(),
                (unsigned long long)s.pub.messages(), (long long)n, (unsigned long long)s.trades);
    return session::engine_visible_hash(s.engine);
}

int rebuild(const std::string& path, const std::uint64_t* engine_hash) {
    L3BookBuilder book;
    const Scan s = scan(path, book, 0);
    const std::uint64_t h = session::rebuilt_visible_hash(book);
    std::printf("rebuilt from %llu messages: %zu live orders, unknown refs %llu, anomalies %llu\n",
                (unsigned long long)s.frames, book.order_count(), (unsigned long long)book.unknown_refs(),
                (unsigned long long)book.anomalies());
    for (const auto& sp : session::specs()) {
        const auto locate = static_cast<std::uint16_t>(sp.id + 1);
        const Px b = book.best_bid(locate), a = book.best_ask(locate);
        std::printf("  %-8s bid %lld  ask %lld (px4, -1 = empty)\n", sp.name.c_str(),
                    b == kNoPx ? -1LL : (long long)b, a == kNoPx ? -1LL : (long long)a);
    }
    std::printf("hash(rebuilt) = %016llx\n", (unsigned long long)h);
    if (s.errors != 0) report(s);
    if (!engine_hash) return s.errors == 0 ? 0 : 1;
    std::printf("hash(engine)  = %016llx\nhash(engine) == hash(rebuilt): %s\n", (unsigned long long)*engine_hash,
                *engine_hash == h ? "yes" : "NO");
    return s.errors == 0 && *engine_hash == h ? 0 : 1;
}

int run(int argc, char** argv) {
    const std::string cmd = argc > 1 ? argv[1] : "";
    std::string file;
    int skip = 1;
    if (argc > 2 && std::string(argv[2]).rfind("--", 0) != 0) file = argv[2], skip = 2;
    if (cmd != "gen" && cmd != "decode" && cmd != "book" && cmd != "validate" && cmd != "demo")
        throw std::invalid_argument("usage: mer_itch_tool gen|decode|book|validate <file> | demo  [--seed= --n= --head=]");
    if (file.empty() && cmd != "demo") throw std::invalid_argument("missing <file>");
    const qc::Args args(argc - skip, argv + skip, {"seed", "n", "head"});
    const std::uint64_t seed = args.get_u64("seed", 1);
    const std::int64_t n = args.get_int("n", 20000);
    if (cmd == "gen") {
        const std::uint64_t h = generate(file, seed, n);
        std::printf("hash(engine)  = %016llx\n", (unsigned long long)h);
        return 0;
    }
    if (cmd == "demo") {
        if (file.empty()) file = "mer_itch_demo.itch";
        const std::uint64_t h = generate(file, seed, n);
        Handler ignore;
        report(scan(file, ignore, 0));
        return rebuild(file, &h);
    }
    if (cmd == "book") {
        if (!args.has("seed") && !args.has("n")) return rebuild(file, nullptr);
        std::uint64_t h = 0;
        {
            session::Session s(seed, [](std::span<const std::byte>) {});
            for (std::int64_t i = 0; i < n; ++i) s.step();
            h = session::engine_visible_hash(s.engine);
        }
        return rebuild(file, &h);
    }
    Handler ignore;
    const Scan s = scan(file, ignore, cmd == "decode" ? args.get_u64("head", 10) : 0);
    report(s);
    return s.errors == 0 ? 0 : 1;
}
}  // namespace

int main(int argc, char** argv) {
    try {
        return run(argc, argv);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "mer_itch_tool: %s\n", e.what());
        return 2;
    }
}
