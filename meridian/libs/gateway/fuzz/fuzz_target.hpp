// The two gateway fuzz targets and their seed corpora, shared by the fuzz executables and the smoke test.
// Most mutations would only produce BadCrc, so (decided by a stream seeded from the input) the target usually
// recomputes the CRCs along the length chain before parsing, which lets mutated types, seqs and payloads through.
#pragma once
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "../tests/gw_gen.hpp"
#include "meridian/core/bytes.hpp"
#include "meridian/core/crc32c.hpp"
#include "meridian/core/fuzz.hpp"
#include "meridian/core/hash.hpp"
#include "meridian/exchange/invariants.hpp"
#include "meridian/gateway/sequencer.hpp"
#include "meridian/gateway/session.hpp"

#define GW_FUZZ_ASSERT(c)                                                                        \
    do {                                                                                         \
        if (!(c)) {                                                                              \
            std::fprintf(stderr, "fuzz assertion failed: %s (%s:%d)\n", #c, __FILE__, __LINE__); \
            std::abort();                                                                        \
        }                                                                                        \
    } while (0)

namespace gwfuzz {
using namespace gwtest;

inline void repair_crcs(Bytes& d) {
    std::size_t off = 0;
    while (d.size() - off >= kMinFrame) {
        const std::uint32_t len = core::load_le32(d.data() + off);
        if (len < kMinFrame || len > d.size() - off) return;
        core::store_le32(d.data() + off + len - 4, core::crc32c({d.data() + off + 4, len - 8}));
        off += len;
    }
}

struct Rec {
    ParseError err;
    FrameHeader h;
    Bytes payload;
    friend bool operator==(const Rec&, const Rec&) = default;
};

// Parses `data`, in chunks of 1..max_chunk bytes. Returns the frames; `fatal` gets the terminal error.
inline std::vector<Rec> parse_chunked(const Bytes& data, qc::RngStream& r, std::int64_t max_chunk, ParseError& fatal) {
    FrameParser p;
    std::vector<Rec> out;
    fatal = ParseError::None;
    std::size_t off = 0;
    while (off < data.size()) {
        const std::size_t n = std::min(static_cast<std::size_t>(r.uniform_int(1, max_chunk)), data.size() - off);
        GW_FUZZ_ASSERT(p.feed({data.data() + off, n}) == n);
        off += n;
        GW_FUZZ_ASSERT(p.buffered() <= FrameParser::kMaxBuffer && p.capacity() <= FrameParser::kMaxBuffer);
        for (;;) {
            Rec rec{};
            std::span<const std::byte> pl;
            rec.err = p.next(rec.h, pl);
            if (rec.err == ParseError::NeedMore) break;
            if (is_fatal(rec.err)) {
                // Documented state after a fatal error: empty, sticky, input discarded.
                fatal = rec.err;
                GW_FUZZ_ASSERT(p.failed() && p.buffered() == 0);
                GW_FUZZ_ASSERT(p.feed(data) == data.size() && p.buffered() == 0);
                GW_FUZZ_ASSERT(p.next(rec.h, pl) == fatal && pl.empty());
                return out;
            }
            GW_FUZZ_ASSERT(rec.h.length <= kMaxFrame && rec.h.length == kMinFrame + pl.size());
            rec.payload.assign(pl.begin(), pl.end());
            out.push_back(std::move(rec));
        }
    }
    return out;
}

inline std::uint64_t hash_of(std::span<const std::byte> in) {
    core::StateHasher h;
    h.bytes(in);
    return h.digest();
}

inline void parser_target(std::span<const std::byte> in) {
    auto r = core::make_stream(hash_of(in), 0, core::RngPurpose::Fuzz);
    Bytes data(in.begin(), in.end());
    if (r.uniform_int(0, 3) != 0) repair_crcs(data);
    ParseError fatal_a, fatal_b;
    const std::int64_t hi = r.uniform_int(0, 1) ? 7 : 4096;
    const std::vector<Rec> chunked = parse_chunked(data, r, hi, fatal_a);
    const std::vector<Rec> whole = parse_chunked(data, r, static_cast<std::int64_t>(data.size()) + 1, fatal_b);
    // With random chunk sizes the "whole" pass is another chunking; both must agree.
    GW_FUZZ_ASSERT(chunked == whole && fatal_a == fatal_b);
    std::size_t off = 0;
    for (const Rec& x : chunked) {  // a returned frame is exactly the input bytes, CRC included
        const Bytes again = frame(x.h.type, x.h.seq, x.payload, x.h.version);
        GW_FUZZ_ASSERT(again.size() == x.h.length && off + again.size() <= data.size());
        GW_FUZZ_ASSERT(std::equal(again.begin(), again.end(), data.begin() + static_cast<std::ptrdiff_t>(off)));
        off += again.size();
    }
    if (!chunked.empty()) core::fuzz_accept();
}

inline exchange::SymbolSpec symbol(SymbolId id) {
    exchange::SymbolSpec s;
    s.id = id, s.name = "Z", s.tick_px4 = 100, s.min_px = 1, s.max_px = 200, s.ref_px = 100;
    s.max_order_qty = 2000, s.max_sweep_levels = 3, s.max_stop_cascade = 3;
    return s;
}

// A server session plus sequencer, checked after every step.
struct SessionRun {
    core::ManualClock clock;
    Session s;
    exchange::Engine engine{{64}};
    Sequencer seq;
    bool logged = false;
    std::set<ClientOrderId> delivered_ids;
    std::map<Seq, Bytes> sent;
    Seq high = 0;
    std::vector<std::pair<MsgType, Payload>> replies;
    std::uint64_t commands = 0;

    static SessionConfig config() {
        SessionConfig c;
        c.resend_buffer = 64, c.gap_buffer = 16, c.max_out_bytes = 1 << 16;
        return c;
    }
    SessionRun() : s(0, config(), clock), seq(engine, nullptr, [this](const exchange::Event& e) { on_event(e); }) {
        seq.add_symbol(symbol(1));
        seq.add_symbol(symbol(2));
    }
    void on_event(const exchange::Event& e) {
        if (e.kind == exchange::Event::Kind::Accepted)
            replies.emplace_back(MsgType::Ack, encode(AckMsg{e.cl_id, e.id, e.sym, e.side, e.px, e.qty, e.leaves}));
        if (e.kind == exchange::Event::Kind::Rejected)
            replies.emplace_back(MsgType::Reject, encode(RejectMsg{e.cl_id, e.id, MsgType::NewOrder, 1}));
    }
    void handle(Session::Action a, MsgType type, std::span<const std::byte> payload) {
        if (a != Session::Action::Deliver) return;
        if (type == MsgType::Logon) {
            GW_FUZZ_ASSERT(!logged);
            logged = true;
            s.accept_logon();
            return;
        }
        if (type == MsgType::Logout) return;
        GW_FUZZ_ASSERT(logged);  // nothing is delivered before logon
        exchange::Command c;
        c.ts = static_cast<Ts>(++commands);
        if (type == MsgType::NewOrder) {
            NewOrderMsg m;
            GW_FUZZ_ASSERT(decode(payload, m));
            GW_FUZZ_ASSERT(delivered_ids.insert(m.cl_id).second);  // a duplicate cl_id never gets through
            c.n = to_new_order(m, s.owner());
        } else if (type == MsgType::Cancel) {
            CancelMsg m;
            GW_FUZZ_ASSERT(decode(payload, m));
            c.kind = exchange::Command::Kind::Cancel;
            c.c = {m.sym, s.owner(), m.order_id};
        } else {
            GW_FUZZ_ASSERT(type == MsgType::Modify);
            ModifyMsg m;
            GW_FUZZ_ASSERT(decode(payload, m));
            c.kind = exchange::Command::Kind::Modify;
            c.m = {m.sym, s.owner(), m.order_id, m.px, m.qty};
        }
        replies.clear();
        seq.submit(c);
        for (SymbolId sym = 1; sym <= 2; ++sym) GW_FUZZ_ASSERT(exchange::check_invariants(engine, sym).ok);
        for (const auto& [t, p] : replies) s.queue_outbound(t, p.view());
    }
    // New frames carry consecutive seqs; anything else is a byte-identical retransmission.
    void check_out() {
        Bytes& out = s.out_bytes();
        GW_FUZZ_ASSERT(out.size() <= config().max_out_bytes + kMinFrame + kMaxPayload);
        FrameParser p;
        std::size_t off = 0;
        while (off < out.size()) {
            off += p.feed({out.data() + off, std::min(kReadChunk, out.size() - off)});
            FrameHeader h;
            std::span<const std::byte> pl;
            for (ParseError e = p.next(h, pl); e != ParseError::NeedMore; e = p.next(h, pl)) {
                GW_FUZZ_ASSERT(e == ParseError::None);
                const Bytes bytes = frame(h.type, h.seq, Bytes(pl.begin(), pl.end()));
                if (h.seq == high + 1) {
                    ++high;
                    sent[h.seq] = bytes;
                } else {
                    GW_FUZZ_ASSERT(h.seq <= high && sent[h.seq] == bytes);
                }
            }
        }
        GW_FUZZ_ASSERT(p.buffered() == 0);
        GW_FUZZ_ASSERT(high == s.next_out_seq() - 1);
        out.clear();
    }
};

inline void session_target(std::span<const std::byte> in) {
    auto r = core::make_stream(hash_of(in), 1, core::RngPurpose::Fuzz);
    Bytes data(in.begin(), in.end());
    if (r.uniform_int(0, 7) != 0) repair_crcs(data);
    SessionRun run;
    FrameParser parser;
    parser.feed(data);  // corpus inputs are far below the buffer bound
    FrameHeader h;
    std::span<const std::byte> pl;
    Bytes held;
    while (!run.s.dead()) {
        const ParseError err = parser.next(h, pl);
        if (err == ParseError::NeedMore || is_fatal(err)) break;
        run.handle(run.s.on_inbound(h, pl), h.type, pl);
        Session::Action a{};
        while (run.s.next_buffered(h, held, a)) run.handle(a, h.type, held);
        run.check_out();
        const std::int64_t k = r.uniform_int(0, 199);
        run.clock.advance(k == 0 ? 4'000'000'000 : k < 20 ? 1'000'000'000 : 1'000'000);
        run.s.poll_timers();
        run.check_out();
    }
    run.check_out();
    if (run.commands > 0) core::fuzz_accept();
}

using Corpus = std::vector<std::pair<std::string, Bytes>>;

template <class M>
Bytes bytes_of(const M& m) {
    const Payload p = encode(m);
    return Bytes(p.view().begin(), p.view().end());
}

// Hello, Logon, then client messages with consecutive seqs, Logout.
struct Script {
    Bytes out;
    Seq seq = 1;
    Script() { add(MsgType::Hello), add(MsgType::Logon); }
    void add(MsgType t, const Bytes& pl) { append(out, frame(t, seq++, pl)); }
    void add(MsgType t) { add(t, sample_payload(t)); }
    void add(const NewOrderMsg& m) { add(MsgType::NewOrder, bytes_of(m)); }
};

inline Corpus session_corpus() {
    Corpus out;
    {  // 50 frames: logon, orders, logout
        Script s;
        for (int i = 1; i <= 47; ++i)
            s.add(order(static_cast<ClientOrderId>(i), i % 2 ? Side::Buy : Side::Sell, 100 + (i * 7) % 5 - 2, 1 + i % 6,
                        static_cast<SymbolId>(1 + i % 2)));
        s.add(MsgType::Logout);
        out.emplace_back("session_orders", s.out);
    }
    {  // a gap, a duplicate, the missing frame, a resend request and a sequence reset
        Script s;
        s.add(order(1));
        append(s.out, frame(MsgType::NewOrder, 5, bytes_of(order(3, Side::Sell))));
        append(s.out, frame(MsgType::NewOrder, 3, bytes_of(order(1))));
        append(s.out, frame(MsgType::NewOrder, 4, bytes_of(order(2, Side::Sell, 99))));
        append(s.out, frame(MsgType::ResendRequest, 6, bytes_of(ResendRequestMsg{1, 0})));
        append(s.out, frame(MsgType::SequenceReset, 7, bytes_of(SequenceResetMsg{20})));
        append(s.out, frame(MsgType::NewOrder, 20, bytes_of(order(4))));
        append(s.out, frame(MsgType::Heartbeat, 21));
        out.emplace_back("session_gap", s.out);
    }
    {  // every order style, cancel, modify, unknown type, duplicate cl_id
        Script s;
        s.add(order(1, Side::Sell, 101, 8));
        NewOrderMsg ice = order(2, Side::Sell, 102, 20);
        ice.display_qty = 3;
        s.add(ice);
        NewOrderMsg stop = order(3, Side::Buy, 103, 4);
        stop.type = exchange::OrdType::StopLimit, stop.stop_px = 101;
        s.add(stop);
        NewOrderMsg peg = order(4, Side::Buy, kNoPx, 4);
        peg.type = exchange::OrdType::Peg, peg.peg = exchange::PegRef::Market, peg.peg_offset = 1;
        s.add(peg);
        s.add(order(5, Side::Buy, 102, 12));
        NewOrderMsg mkt = order(6, Side::Buy, kNoPx, 2);
        mkt.type = exchange::OrdType::Market, mkt.tif = exchange::Tif::Ioc;
        s.add(mkt);
        NewOrderMsg fok = order(7, Side::Sell, 100, 3);
        fok.tif = exchange::Tif::Fok, fok.stp = exchange::StpMode::Decrement, fok.stp_group = 1;
        s.add(fok);
        s.add(MsgType::Modify, bytes_of(ModifyMsg{8, 2, 103, 6, 1}));
        s.add(MsgType::Cancel, bytes_of(CancelMsg{9, 2, 1}));
        s.add(static_cast<MsgType>(99), Bytes(4));
        s.add(order(1));
        s.add(MsgType::Heartbeat);
        s.add(MsgType::Logout);
        out.emplace_back("session_styles", s.out);
    }
    return out;
}

inline Corpus parser_corpus() {
    Corpus out;
    for (const MsgType t : kAllTypes) out.emplace_back("frame_" + std::to_string(static_cast<int>(t)), frame(t, 1));
    out.emplace_back("session_50", session_corpus()[0].second);
    return out;
}

// main() body of a fuzz executable: the checked-in corpus is the default.
inline int run_main(int argc, char** argv, const char* default_corpus, void (*target)(std::span<const std::byte>)) {
    std::vector<char*> args(argv, argv + argc);
    bool has_corpus = false;
    for (int i = 1; i < argc; ++i) has_corpus |= !std::strcmp(argv[i], "--corpus") || !std::strcmp(argv[i], "--replay");
    std::string flag = "--corpus", dir = default_corpus;
    if (!has_corpus) {
        args.push_back(flag.data());
        args.push_back(dir.data());
    }
    return core::fuzz_main(static_cast<int>(args.size()), args.data(), target);
}

}  // namespace gwfuzz
