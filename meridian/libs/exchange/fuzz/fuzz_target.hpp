// The codec fuzz target, shared by the fuzz executable and the corpus test, plus the seed corpus definition.
#pragma once
#include <algorithm>
#include <array>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "meridian/core/fuzz.hpp"
#include "meridian/exchange/codec.hpp"
#include "meridian/exchange/engine.hpp"
#include "meridian/exchange/invariants.hpp"
#include "meridian/exchange/reference_engine.hpp"

#define EXCHANGE_FUZZ_ASSERT(c)                                                                  \
    do {                                                                                         \
        if (!(c)) {                                                                              \
            std::fprintf(stderr, "fuzz assertion failed: %s (%s:%d)\n", #c, __FILE__, __LINE__); \
            std::abort();                                                                        \
        }                                                                                        \
    } while (0)

namespace exfuzz {
using namespace meridian;
using namespace meridian::exchange;

inline SymbolSpec symbol(SymbolId id) {
    SymbolSpec s;
    s.id = id, s.name = "Z", s.tick_px4 = 100, s.min_px = 1, s.max_px = 200, s.ref_px = 100;
    s.max_sweep_levels = 3, s.max_stop_cascade = 3;
    s.max_order_qty = 2000;  // bounds the number of iceberg refills one command can cause
    return s;
}

inline Command limit(Side side, Qty q, Px px, OwnerId owner, std::uint32_t group = 0) {
    Command c;
    c.n.sym = 1, c.n.owner = owner, c.n.side = side, c.n.qty = q, c.n.px = px, c.n.stp_group = group;
    c.n.stp = StpMode::CancelOldest;
    return c;
}

template <class E>
void preload(E& e) {
    e.add_symbol(symbol(1));
    e.add_symbol(symbol(2));
    VectorSink s;
    for (const Command& c : {limit(Side::Buy, 5, 99, 1, 1), limit(Side::Buy, 7, 98, 2), limit(Side::Sell, 4, 101, 3, 2),
                             limit(Side::Sell, 6, 102, 4)})
        e.submit(c, s);
}

// Input = a sequence of encoded commands, also tried as one encoded event and as an engine snapshot.
inline void target(std::span<const std::byte> in) {
    if (const auto ev = decode_event(in)) {
        std::array<std::byte, kEventBytes> back{};
        encode_event(*ev, back);
        EXCHANGE_FUZZ_ASSERT(std::equal(back.begin(), back.end(), in.begin()));
    }
    Engine e({64});
    ReferenceEngine ref({64});
    preload(e);
    preload(ref);
    bool progressed = false;
    for (std::size_t off = 0; off + kCommandBytes <= in.size(); off += kCommandBytes) {
        const auto chunk = in.subspan(off, kCommandBytes);
        const auto cmd = decode_command(chunk);
        if (!cmd) continue;
        std::array<std::byte, kCommandBytes> back{};
        encode_command(*cmd, back);
        EXCHANGE_FUZZ_ASSERT(std::equal(back.begin(), back.end(), chunk.begin()));
        VectorSink a, b;
        EXCHANGE_FUZZ_ASSERT(e.submit(*cmd, a) == ref.submit(*cmd, b));
        EXCHANGE_FUZZ_ASSERT(a.events == b.events);
        EXCHANGE_FUZZ_ASSERT(e.state_hash() == ref.state_hash());
        EXCHANGE_FUZZ_ASSERT(check_invariants(e, 1).ok && check_invariants(e, 2).ok);
        progressed |= !a.events.empty() && a.events.front().kind != Event::Kind::Rejected;
    }
    // Snapshot parser: must throw invalid_argument or produce a consistent engine. Size capped so that a hostile
    // input cannot declare many 2^20-tick ladders.
    if (in.size() >= 4 && in.size() <= 600 && static_cast<char>(in[0]) == 'E') {
        Engine l({64});
        try {
            l.load(in);
            std::vector<std::byte> out;
            l.save(out);
            progressed = true;
        } catch (const std::invalid_argument&) {
        }
    }
    if (progressed) core::fuzz_accept();
}

// Seed corpus: one command of each kind (and of the main order styles), one event, one snapshot.
inline std::vector<std::pair<std::string, std::vector<std::byte>>> corpus() {
    std::vector<std::pair<std::string, std::vector<std::byte>>> out;
    auto add = [&](const char* name, const Command& c) {
        std::vector<std::byte> v(kCommandBytes);
        encode_command(c, v);
        out.emplace_back(name, std::move(v));
    };
    add("cmd_new_limit", limit(Side::Buy, 12, 102, 5, 2));
    Command m = limit(Side::Sell, 20, 0, 5, 1);
    m.n.type = OrdType::Market, m.n.px = kNoPx;
    add("cmd_new_market", m);
    Command fok = limit(Side::Buy, 8, 102, 5, 2);
    fok.n.tif = Tif::Fok;
    add("cmd_new_fok", fok);
    Command ioc = limit(Side::Sell, 30, 90, 5);
    ioc.n.tif = Tif::Ioc;
    add("cmd_new_ioc", ioc);
    Command post = limit(Side::Buy, 3, 100, 5);
    post.n.flags = kPostOnly;
    add("cmd_new_post", post);
    Command x;
    x.kind = Command::Kind::Cancel;
    x.c = {1, 1, 1};
    add("cmd_cancel", x);
    Command md;
    md.kind = Command::Kind::Modify;
    md.m = {1, 2, 2, 101, 9};
    add("cmd_modify", md);
    Command ph;
    ph.kind = Command::Kind::Phase;
    ph.p = {1, Phase::Continuous};
    add("cmd_phase", ph);
    Command st = limit(Side::Sell, 3, 98, 5);
    st.n.type = OrdType::StopLimit, st.n.stop_px = 99, st.n.display_qty = 1;
    add("cmd_new_stop", st);
    Command pg = limit(Side::Buy, 4, 0, 5);
    pg.n.type = OrdType::Peg, pg.n.px = kNoPx, pg.n.peg = PegRef::Mid, pg.n.peg_offset = 1;
    add("cmd_new_peg", pg);
    Command ice = limit(Side::Sell, 9, 101, 5);
    ice.n.display_qty = 2;
    add("cmd_new_iceberg", ice);
    Command call = ph;
    call.p.phase = Phase::OpeningAuction;
    add("cmd_phase_auction", call);
    std::vector<std::byte> ev(kEventBytes);
    encode_event(Event{}, ev);
    out.emplace_back("event_default", std::move(ev));
    Engine e({64});
    preload(e);
    std::vector<std::byte> snap;
    e.save(snap);
    out.emplace_back("snapshot_two_symbols", std::move(snap));
    return out;
}

}  // namespace exfuzz
