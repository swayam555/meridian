// publisher -> bytes -> file -> reader -> builder, compared with the engine after every command.
#pragma once
#include <cstdio>
#include <string>

#include "../apps/session.hpp"
#include "meridian/feed/itch_file.hpp"

namespace l3test {
using namespace meridian;
using namespace meridian::feed;

struct Stats {
    std::uint64_t commands = 0, messages = 0, trades = 0, max_live = 0, queue_checks = 0, nonzero_queue = 0;
    std::uint64_t auction_trades = 0;
    std::array<std::uint64_t, 11> kinds{};
};

// Depth is compared after every command, as are the orders named by the command's own session list near the end of
// `live` (the newest). All live orders are compared every `all_every` commands and a rotating window of 16 otherwise.
inline std::string run(std::uint64_t seed, int commands, int all_every, const std::string& path, Stats& st) {
    ItchFileWriter writer(path);
    session::Session s(seed, [&](std::span<const std::byte> m) { writer.write(m); });
    ItchFileReader reader(path);
    L3BookBuilder book;
    std::size_t cursor = 0;
    const std::uint64_t before = st.messages;
    const auto drain = [&]() -> std::string {
        writer.flush();
        std::span<const std::byte> m;
        while (reader.next(m)) {
            const DecodeResult r = decode_one(m, book);
            if (r.err != DecodeError::None || r.consumed != m.size()) return std::string("decode: ") + to_string(r.err);
            ++st.messages;
        }
        return reader.truncated() ? "truncated file" : "";
    };
    for (int i = 0; i < commands; ++i) {
        s.step();
        const std::string at = "seed " + std::to_string(seed) + " command " + std::to_string(i) + ": ";
        if (std::string w = drain(); !w.empty()) return at + w;
        if (std::string w = session::compare_depth(s.engine, book); !w.empty()) return at + w;
        const std::size_t n = s.live.size();
        st.max_live = std::max<std::uint64_t>(st.max_live, n);
        const bool all = i % all_every == 0;
        const std::size_t count = all ? n : std::min<std::size_t>(n, 16);
        for (std::size_t k = 0; k < count; ++k) {
            const std::size_t j = all ? k : (k < 4 ? n - 1 - k : cursor++ % n);
            if (j >= n) continue;
            if (std::string w = session::compare_order(s, book, s.live[j]); !w.empty()) return at + w;
            ++st.queue_checks;
            const std::uint64_t ref = s.pub.ref_of(s.live[j].id);
            st.nonzero_queue += ref != 0 && book.queue_ahead(ref) > 0;
        }
        for (const auto& sp : session::specs()) {  // continuous trading: never crossed
            const auto locate = static_cast<std::uint16_t>(sp.id + 1);
            if (s.engine.book(sp.id).phase() == exchange::Phase::Continuous && book.crossed(locate))
                return at + "crossed book";
        }
        if (all) {
            if (std::string w = book.check(); !w.empty()) return at + w;
        }
        ++st.commands;
    }
    s.finish();
    if (std::string w = drain(); !w.empty()) return "end: " + w;
    st.trades += s.trades;
    st.auction_trades += s.auction_trades;
    for (std::size_t k = 0; k < st.kinds.size(); ++k) st.kinds[k] += s.kinds[k];
    if (book.unknown_refs() != 0) return "unknown refs: " + std::to_string(book.unknown_refs());
    if (book.anomalies() != 0) return "anomalies: " + std::to_string(book.anomalies());
    if (st.messages - before != s.pub.messages()) return "message count differs";
    if (session::engine_visible_hash(s.engine) != session::rebuilt_visible_hash(book)) return "visible hash differs";
    std::remove(path.c_str());
    return {};
}

}  // namespace l3test
