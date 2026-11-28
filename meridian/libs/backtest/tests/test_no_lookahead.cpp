// no lookahead (exact property over 10^4+ events): the strategy sees the engine's post-command book exactly md
// latency after the command, in order, and its orders reach the engine at or after send time + entry latency.
#include <qc/test.hpp>

#include <map>

#include "bt_util.hpp"

using namespace bttest;

namespace {
constexpr Ts kEntry = 120'000, kMd = 70'000, kAck = 40'000;

struct TapeEntry {
    Ts ts;
    Px bid, ask;
};

// The engine side: the book after every command that changed it, and the acceptance time of each client order.
struct Tape final : flow::CommandBoundarySink {
    const ex::Engine* eng = nullptr;
    std::vector<TapeEntry> tape;
    std::map<ClientOrderId, Ts> accepted;
    bool changed = false;
    void on_event(const ex::Event& e) override {
        if (e.kind != ex::Event::Kind::Rejected && e.kind != ex::Event::Kind::Imbalance) changed = true;
        if (e.kind == ex::Event::Kind::Accepted && e.owner == 9000) accepted[e.cl_id] = e.ts;
    }
    void on_command_end(Ts ts) override {
        if (!changed) return;
        changed = false;
        const ex::BookView b = eng->book(1);
        tape.push_back({ts, b.best_bid(), b.best_ask()});
    }
};

// Quotes like demo_mm_naive but records everything it is told, with its own clock.
struct Recorder final : bt::Strategy {
    struct Obs {
        Ts now;
        Px bid, ask;
    };
    std::vector<Obs> books;
    std::map<ClientOrderId, Ts> sent, acked;
    std::unique_ptr<bt::Strategy> inner = bt::make_demo_mm_naive({2, 1, 5, 1}, 1);
    Ts last_now = 0;
    bool monotone = true;
    std::string name() const override { return "recorder"; }
    void tick(bt::OrderSink& o) {
        monotone = monotone && o.now() >= last_now;
        last_now = o.now();
    }
    // Wraps the sink so that sends are timestamped.
    struct Spy final : bt::OrderSink {
        Recorder* r;
        bt::OrderSink* o;
        ClientOrderId send(const ex::NewOrder& n) override {
            const ClientOrderId c = o->send(n);
            r->sent[c] = o->now();
            return c;
        }
        void cancel(ClientOrderId c) override { o->cancel(c); }
        void modify(ClientOrderId c, Px p, Qty q) override { o->modify(c, p, q); }
        void set_timer(Ts a, std::uint64_t t) override { o->set_timer(a, t); }
        Ts now() const override { return o->now(); }
    };
    void on_start(bt::OrderSink& o) override { Spy s; s.r = this, s.o = &o; inner->on_start(s); }
    void on_book(const ex::BookView& b, bt::OrderSink& o) override {
        tick(o);
        books.push_back({o.now(), b.best_bid(), b.best_ask()});
        Spy s; s.r = this, s.o = &o;
        inner->on_book_for(1, b, s);
    }
    void on_ack(ClientOrderId c, OrderId id, bt::OrderSink& o) override {
        tick(o);
        acked[c] = o.now();
        Spy s; s.r = this, s.o = &o;
        inner->on_ack(c, id, s);
    }
    void on_cancel(ClientOrderId c, bt::OrderSink& o) override { tick(o); Spy s; s.r = this, s.o = &o; inner->on_cancel(c, s); }
    void on_fill(const bt::FillReport& f, bt::OrderSink& o) override { tick(o); Spy s; s.r = this, s.o = &o; inner->on_fill(f, s); }
    void on_reject(ClientOrderId c, ex::Reject r, bt::OrderSink& o) override { tick(o); Spy s; s.r = this, s.o = &o; inner->on_reject(c, r, s); }
};
}  // namespace

TEST_CASE("md ts + md latency <= now exactly, books arrive in order, orders arrive after entry latency") {
    Market m(17, 600 * kSec);
    Tape tape;
    tape.eng = &m.eng;
    m.sim.add_sink(&tape);
    Recorder rec;
    auto lat = bt::constant_latency(kEntry, kMd, kAck);
    bt::RunConfig cfg;
    cfg.seed = 17, cfg.start = 0, cfg.end = 600 * kSec;
    // start = 0 so the tape and the strategy see the same commands from the first one
    bt::run_sim(cfg, m.sim, m.eng, 1, rec, *lat);

    REQUIRE(rec.books.size() >= 10'000);
    REQUIRE(rec.books.size() == tape.tape.size());
    CHECK(rec.monotone);
    std::int64_t bad_time = 0, bad_state = 0, late = 0;
    for (std::size_t i = 0; i < rec.books.size(); ++i) {
        const auto& o = rec.books[i];
        const TapeEntry& t = tape.tape[i];
        bad_time += o.now < t.ts + kMd;  // never early
        late += o.now != t.ts + kMd;     // constant latency, in-order feed: exactly md after the command
        bad_state += (o.bid != t.bid || o.ask != t.ask);
    }
    CHECK(bad_time == 0);
    CHECK(bad_state == 0);
    CHECK(late == 0);
    std::int64_t entry_violations = 0, ack_violations = 0, checked = 0;
    for (const auto& [cl, t_send] : rec.sent) {
        const auto it = tape.accepted.find(cl);
        if (it == tape.accepted.end()) continue;
        ++checked;
        entry_violations += it->second < t_send + kEntry;
        const auto a = rec.acked.find(cl);
        if (a != rec.acked.end()) ack_violations += a->second < it->second + kAck;
    }
    std::printf("sent=%zu accepted=%zu acked=%zu\n", rec.sent.size(), tape.accepted.size(), rec.acked.size());
    CHECK(checked > 100);
    CHECK(entry_violations == 0);
    CHECK(ack_violations == 0);
}

TEST_CASE("with random latency nothing arrives early and nothing overtakes") {
    Market m(18, 200 * kSec);
    Tape tape;
    tape.eng = &m.eng;
    m.sim.add_sink(&tape);
    Recorder rec;
    auto lat = bt::lognormal_latency(100'000, 0.6, 60'000, 0.6, 30'000);
    bt::RunConfig cfg;
    cfg.seed = 18, cfg.start = 0, cfg.end = 200 * kSec;
    bt::run_sim(cfg, m.sim, m.eng, 1, rec, *lat);
    REQUIRE(rec.books.size() == tape.tape.size());
    CHECK(rec.monotone);
    std::int64_t early = 0, state = 0, order = 0;
    for (std::size_t i = 0; i < rec.books.size(); ++i) {
        early += rec.books[i].now < tape.tape[i].ts + 30'000;  // the floor of the model
        state += rec.books[i].bid != tape.tape[i].bid || rec.books[i].ask != tape.tape[i].ask;
        if (i) order += rec.books[i].now < rec.books[i - 1].now;
    }
    CHECK(early == 0);
    CHECK(state == 0);
    CHECK(order == 0);
}
