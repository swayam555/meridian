// SimVenue (single and multi symbol). See sim_venue.hpp for the timeline contract.
#include <algorithm>
#include <stdexcept>

#include "meridian/backtest/sim_venue.hpp"
#include "meridian/core/merge.hpp"
#include "venue_core.hpp"

namespace meridian::backtest {
namespace {
using namespace detail;
using exchange::Event;
namespace ex = meridian::exchange;

// What one engine command did, as far as the strategy side is concerned.
struct Record {
    Ts ts = 0;
    std::uint64_t seq = 0;
    bool book_changed = false;
    BookSnapshot snap;
    std::vector<Event> evs;  // Trade events and the strategy owner's own events, in engine order
};

class SimVenue final : public Core {
  public:
    SimVenue(const RunConfig& cfg, std::vector<flow::MarketSim*> sims, ex::Engine& eng, std::vector<SymbolId> syms,
             Strategy& s, LatencyModel& lat, Ts end)
        : Core(cfg, s, lat, end), sims_(std::move(sims)), eng_(eng), syms_(std::move(syms)), end_(end) {
        for (std::size_t i = 0; i < sims_.size(); ++i) {
            col_.push_back(std::make_unique<Collector>(*this, i));
            marks_.push_back(static_cast<double>(sims_[i]->config().sym.ref_px));
        }
    }

    BacktestResult run(Ts start) {
        for (flow::MarketSim* s : sims_) s->run_until(start);  // market only
        for (std::size_t i = 0; i < sims_.size(); ++i) sims_[i]->add_sink(col_[i].get());
        Ts S = std::max(start, sims_.front()->now());
        begin(S);
        for (;;) {
            const Ts tq = next_q_ts();
            const Ts W = std::min({tq, end_, S + sample_cap()});
            if (W > S) {
                for (flow::MarketSim* s : sims_) s->run_until(W);
                S = W;
            }
            drain();
            if (tq == W) {
                process_q(W, true);
                if (dirty_) {  // orders injected at W execute at W
                    for (flow::MarketSim* s : sims_) s->run_until(W);
                    drain();
                    dirty_ = false;
                }
            }
            if (W >= end_) break;
        }
        std::uint64_t mh = 0x9e3779b97f4a7c15ULL;
        for (flow::MarketSim* s : sims_) mh = mh * 1099511628211ULL ^ s->state_hash();
        return finish(mh);
    }

  private:
    class Collector final : public flow::CommandBoundarySink {
      public:
        Collector(SimVenue& v, std::size_t i) : v_(v), idx_(i) {}
        void on_event(const Event& e) override {
            using K = Event::Kind;
            if (e.kind == K::Trade || e.owner == v_.cfg().strategy_owner) evs_.push_back(e);
            if (e.kind != K::Rejected && e.kind != K::Imbalance) changed_ = true;
        }
        void on_command_end(Ts ts) override {
            if (!changed_ && evs_.empty()) return;
            Record r;
            r.ts = ts, r.seq = seq_++, r.book_changed = changed_;
            if (changed_) r.snap.capture(v_.eng_.book(v_.syms_[idx_]), v_.cfg().snapshot_levels);
            r.evs = std::move(evs_);
            evs_.clear();
            changed_ = false;
            recs.push_back(std::move(r));
        }
        std::vector<Record> recs;

      private:
        SimVenue& v_;
        std::size_t idx_;
        std::vector<Event> evs_;
        bool changed_ = false;
        std::uint64_t seq_ = 0;
    };

    // Processes the records of the last window in (ts, simulator index, seq) order.
    void drain() {
        int nonempty = 0;
        for (auto& c : col_) nonempty += !c->recs.empty();
        if (nonempty == 0) return;
        if (nonempty == 1 || col_.size() == 1) {
            for (std::size_t i = 0; i < col_.size(); ++i)
                for (const Record& r : col_[i]->recs) process(r, i);
        } else {
            core::DeterministicMerger<std::pair<std::uint32_t, std::uint32_t>> m(col_.size());
            for (std::size_t i = 0; i < col_.size(); ++i) {
                for (std::size_t k = 0; k < col_[i]->recs.size(); ++k) {
                    const Record& r = col_[i]->recs[k];
                    m.push(static_cast<std::uint32_t>(i), core::MergeKey{r.ts, 0, r.seq},
                           {static_cast<std::uint32_t>(i), static_cast<std::uint32_t>(k)});
                }
                m.seal(static_cast<std::uint32_t>(i));
            }
            std::pair<std::uint32_t, std::uint32_t> it;
            while (m.pop_ready(it)) process(col_[it.first]->recs[it.second], it.first);
        }
        for (auto& c : col_) c->recs.clear();
    }

    void process(const Record& r, std::size_t si) {
        const SymbolId sym = syms_[si];
        const std::uint32_t me = cfg().strategy_owner;
        std::vector<ex::Trade> trades;
        for (const Event& e : r.evs) {
            switch (e.kind) {
                case Event::Kind::Accepted:
                    bind_order(e.cl_id, e.id);
                    respond_ack(r.ts, sym, e.cl_id, e.id);
                    break;
                case Event::Kind::Replaced: respond_ack(r.ts, sym, cl_or(e), e.id); break;
                case Event::Kind::Rejected:
                    if (const ClientOrderId cl = cl_or(e)) respond_reject(r.ts, sym, cl, e.reject);
                    break;
                case Event::Kind::Cancelled:
                    if (const ClientOrderId cl = cl_or(e)) respond_cancel(r.ts, sym, cl, e.id);
                    break;
                case Event::Kind::Trade: {
                    const ex::Trade& t = e.trade;
                    trades.push_back(t);
                    if (t.taker_owner == me)
                        fill(r.ts, sym, cl_of(t.taker), t.taker, t.auction ? Side::Buy : t.taker_side, t.px, t.qty,
                             t.auction, t.taker_done);
                    if (t.maker_owner == me)
                        fill(r.ts, sym, cl_of(t.maker), t.maker, t.auction ? Side::Sell : opposite(t.taker_side), t.px,
                             t.qty, true, t.maker_done);
                    break;
                }
                default: break;
            }
        }
        if (r.book_changed || !trades.empty()) md_publish(r.ts, sym, r.book_changed ? &r.snap : nullptr, std::move(trades));
    }
    ClientOrderId cl_or(const Event& e) const { return e.cl_id != 0 ? e.cl_id : cl_of(e.id); }

    std::size_t sim_index(SymbolId s) const {
        for (std::size_t i = 0; i < syms_.size(); ++i)
            if (syms_[i] == s) return i;
        return syms_.size();
    }

    void on_arrival(const Outbound& o) override {
        const std::size_t si = sim_index(o.sym);
        if (si == syms_.size()) return respond_reject(now_, o.sym, o.cl, ex::Reject::UnknownSymbol);
        ex::Command c;
        c.ts = now_;
        switch (o.kind) {
            case Outbound::Kind::New:
                c.kind = ex::Command::Kind::New;
                c.n = o.n;
                break;
            case Outbound::Kind::Cancel:
            case Outbound::Kind::Modify: {
                const OrderId id = id_of(o.cl);
                // The order has not been accepted (a later message overtook it, or it was rejected): unknown order.
                if (id == 0) return respond_reject(now_, o.sym, o.cl, ex::Reject::UnknownOrder);
                if (o.kind == Outbound::Kind::Cancel) {
                    c.kind = ex::Command::Kind::Cancel;
                    c.c = {o.sym, cfg().strategy_owner, id};
                } else {
                    c.kind = ex::Command::Kind::Modify;
                    c.m = {o.sym, cfg().strategy_owner, id, o.px, o.qty};
                }
                break;
            }
        }
        sims_[si]->inject(c);
        dirty_ = true;
    }

    double mark(SymbolId s) override {
        const std::size_t i = sim_index(s);
        if (i == syms_.size()) return 0.0;
        const ex::BookView b = eng_.book(s);
        const Px bid = b.best_bid(), ask = b.best_ask();
        if (bid != kNoPx && ask != kNoPx) marks_[i] = 0.5 * (static_cast<double>(bid) + static_cast<double>(ask));
        else if (bid != kNoPx) marks_[i] = static_cast<double>(bid);
        else if (ask != kNoPx) marks_[i] = static_cast<double>(ask);
        return marks_[i];
    }

    std::vector<flow::MarketSim*> sims_;
    ex::Engine& eng_;
    std::vector<SymbolId> syms_;
    Ts end_;
    std::vector<std::unique_ptr<Collector>> col_;
    std::vector<double> marks_;
    bool dirty_ = false;
};

}  // namespace

BacktestResult run_sim_multi(const RunConfig& cfg, std::vector<flow::MarketSim*> sims, exchange::Engine& eng,
                             std::vector<SymbolId> syms, Strategy& s, LatencyModel& lat) {
    if (sims.empty() || sims.size() != syms.size()) throw std::invalid_argument("run_sim_multi: sims and syms differ");
    Ts horizon = INT64_MAX, floor_now = 0;
    for (flow::MarketSim* m : sims) {
        if (!m) throw std::invalid_argument("run_sim_multi: null simulator");
        horizon = std::min(horizon, m->config().horizon);
        floor_now = std::max(floor_now, m->now());
    }
    const Ts end = std::min(cfg.end, horizon);
    const Ts start = std::max(cfg.start, floor_now);
    if (end < start) throw std::invalid_argument("run_sim_multi: end before start");
    SimVenue v(cfg, std::move(sims), eng, std::move(syms), s, lat, end);
    return v.run(start);
}

}  // namespace meridian::backtest
