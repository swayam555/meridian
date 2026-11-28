#include "meridian/exec/exec_strategy.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "meridian/exec/almgren_chriss.hpp"
#include "meridian/exec/obizhaeva_wang.hpp"

namespace meridian::exec {
namespace {
std::vector<Qty> make_slices(const ExecConfig& c) {
    const auto S = static_cast<std::size_t>(c.slices);
    const double T = static_cast<double>(c.end - c.start) * 1e-9;
    switch (c.algo) {
        case ExecConfig::Algo::Twap:
        case ExecConfig::Algo::Pov:
            return twap_slices(c.qty, c.slices);  // POV: only the pacing grid; sizes come from observed volume
        case ExecConfig::Algo::Vwap: {
            if (c.volume_profile.empty()) return twap_slices(c.qty, c.slices);
            if (c.volume_profile.size() != S) throw std::invalid_argument("ExecConfig: volume_profile needs one weight per slice");
            return vwap_slices(c.qty, c.volume_profile);
        }
        case ExecConfig::Algo::Ac: {
            const AcParams p{static_cast<double>(c.qty), T, c.slices, c.ac_sigma, c.ac_eta, c.ac_gamma, c.ac_lambda};
            const Schedule s = ac_discrete(p);
            std::vector<double> w(s.trades);
            for (double& v : w) v = std::max(v, 0.0);
            return round_largest_remainder(w, c.qty);
        }
        case ExecConfig::Algo::Ow: {
            const double rho = c.ow_rho > 0.0 ? c.ow_rho : 1.0 / T;
            const OwSolution o = ow_optimal(static_cast<double>(c.qty), T, rho);
            std::vector<double> w(S, 0.0);
            if (S == 1) {
                w[0] = 1.0;
            } else {
                w[0] = o.x0, w[S - 1] = o.xT;
                for (std::size_t i = 1; i + 1 < S; ++i) w[i] = o.rate * T / static_cast<double>(S - 2);
            }
            return round_largest_remainder(w, c.qty);
        }
    }
    throw std::invalid_argument("ExecConfig: unknown algo");
}
}  // namespace

ExecStrategy::ExecStrategy(const ExecConfig& c, SymbolId sym) : c_(c), sym_(sym) {
    if (c.qty < 1 || c.slices < 1 || c.end <= c.start || c.limit_offset_ticks < 0)
        throw std::invalid_argument("ExecStrategy: need qty >= 1, slices >= 1, end > start, offset >= 0");
    slice_ = make_slices(c_);
    Qty run = 0;
    for (Qty q : slice_) cum_.push_back(run += q);
    if (c.algo == ExecConfig::Algo::Pov && (c.pov.rate <= 0.0 || c.pov.rate >= 1.0))
        throw std::invalid_argument("ExecStrategy: POV rate must be in (0, 1)");
}

std::string ExecStrategy::name() const {
    static const char* n[] = {"exec_twap", "exec_vwap", "exec_pov", "exec_ac", "exec_ow"};
    return n[static_cast<int>(c_.algo)];
}

void ExecStrategy::on_start(backtest::OrderSink& out) {
    const Ts dur = c_.end - c_.start;
    for (int k = 0; k < c_.slices; ++k) out.set_timer(c_.start + dur * k / c_.slices, static_cast<std::uint64_t>(k));
    out.set_timer(c_.end, static_cast<std::uint64_t>(c_.slices));
}

void ExecStrategy::on_book_for(SymbolId sym, const exchange::BookView& b, backtest::OrderSink&) {
    if (sym != sym_) return;
    bid_ = b.best_bid(), ask_ = b.best_ask();
    if (bid_ != kNoPx && ask_ != kNoPx) {
        last_mid_ = (bid_ + ask_) / 2;
        if (decision_ == kNoPx) decision_ = last_mid_;
    }
}

void ExecStrategy::on_trade(const exchange::Trade& t, backtest::OrderSink&) {
    if (t.sym == sym_ && t.taker_owner != c_.own_owner && t.maker_owner != c_.own_owner) observed_ += t.qty;
}

Qty ExecStrategy::outstanding(bool live_only) const {
    Qty q = 0;
    for (const auto& [id, k] : kids_)
        if (!live_only || !k.cancelling) q += k.remaining;
    return q;
}

void ExecStrategy::send_child(Qty q, backtest::OrderSink& out) {
    if (q <= 0) return;
    exchange::NewOrder n;
    n.sym = sym_, n.side = c_.side, n.qty = q;
    Child kid{q, false, false};
    if (c_.limit_offset_ticks > 0 && !ending_ && bid_ != kNoPx && ask_ != kNoPx) {
        n.type = exchange::OrdType::Limit, n.tif = exchange::Tif::Day;
        n.px = c_.side == Side::Buy ? bid_ - (c_.limit_offset_ticks - 1) : ask_ + (c_.limit_offset_ticks - 1);
        kid.passive = true;
    } else {
        n.type = exchange::OrdType::Market, n.tif = exchange::Tif::Ioc;
    }
    const ClientOrderId id = out.send(n);
    kids_[id] = kid;
}

void ExecStrategy::on_timer(std::uint64_t tag, backtest::OrderSink& out) {
    if (static_cast<int>(tag) == c_.slices) {
        ending_ = true;
        settle(out);
        return;
    }
    if (ending_) return;
    if (arrival_ == kNoPx) arrival_ = last_mid_;
    for (auto& [id, k] : kids_)
        if (k.passive && !k.cancelling) out.cancel(id), k.cancelling = true;
    const Qty room = c_.qty - filled_ - outstanding(false);  // never exceed the parent
    Qty want;
    if (c_.algo == ExecConfig::Algo::Pov) {
        want = pov_child(c_.pov, observed_, c_.qty - filled_ - outstanding(true));
        if (want > 0) observed_ = 0;
    } else {
        want = cum_[static_cast<std::size_t>(tag)] - filled_ - outstanding(true);
    }
    send_child(std::min(want, room), out);
}

void ExecStrategy::settle(backtest::OrderSink& out) {
    if (!ending_) return;
    for (auto& [id, k] : kids_)
        if (k.passive && !k.cancelling) out.cancel(id), k.cancelling = true;
    if (!kids_.empty() || !c_.cross_at_end || cross_tries_ >= 3) return;
    if (const Qty rest = c_.qty - filled_; rest > 0) ++cross_tries_, send_child(rest, out);
}

void ExecStrategy::on_fill(const backtest::FillReport& f, backtest::OrderSink& out) {
    fills_.push_back(f);
    filled_ += f.qty;
    if (const auto it = kids_.find(f.cl_id); it != kids_.end()) {
        it->second.remaining -= f.qty;
        if (f.order_done || it->second.remaining <= 0) kids_.erase(it);
    }
    settle(out);
}

void ExecStrategy::on_reject(ClientOrderId id, exchange::Reject, backtest::OrderSink& out) {
    kids_.erase(id);
    settle(out);
}

void ExecStrategy::on_cancel(ClientOrderId id, backtest::OrderSink& out) {
    kids_.erase(id);
    settle(out);
}

void ExecStrategy::on_end(backtest::OrderSink&) {}

IsBreakdown ExecStrategy::shortfall() const {
    return implementation_shortfall(c_.side, decision_, arrival_ == kNoPx ? decision_ : arrival_, last_mid_, c_.qty, fills_);
}

std::unique_ptr<backtest::Strategy> make_exec_strategy(const ExecConfig& c, SymbolId sym) {
    return std::make_unique<ExecStrategy>(c, sym);
}

}  // namespace meridian::exec
