// Queue-position fill models (ARCHITECTURE 6.8), hftbacktest conventions (research/01 section 2.2, verified):
//   RiskAverse: front moves only on trades.
//   Prob(f):    a depth decrease `dec` that is NOT explained by a trade is split by p = f(back) / (f(back) + f(front)),
//               the probability that it happened BEHIND the order (research/01 corrects the draft, which had it
//               inverted). The front loses (1 - p) * dec, plus whatever of the behind part the back cannot absorb:
//               front' = front - (1-p)*dec + min(back - p*dec, 0), floored at 0.
//   L3Fifo:     exact; the venue only reports decreases of orders that were ahead of ours.
// `front` is in lots and may go negative in on_trade_at_level: a negative front is the quantity that reached us (the
// venue fills it). Probabilistic models round the fractional change stochastically (unbiased) from the venue's stream.
#pragma once
#include <cstdint>
#include <memory>

#include <qc/rng.hpp>

namespace meridian::backtest {

enum class QueueModelKind { RiskAverse, ProbPower, ProbLog, L3Fifo };
struct QueueModelConfig {
    QueueModelKind kind = QueueModelKind::RiskAverse;
    double power = 2.0;
};

class QueueModel {
  public:
    virtual ~QueueModel() = default;
    virtual void on_new(std::int64_t& front, std::int64_t level_qty) = 0;  // our order joins: front = level qty
    virtual void on_level_decrease(std::int64_t& front, std::int64_t back, std::int64_t dec, qc::RngStream&) = 0;
    virtual void on_trade_at_level(std::int64_t& front, std::int64_t traded) = 0;  // trades consume front first
    // True if the venue must tell the model about decreases of orders AHEAD of ours only (L3Fifo).
    [[nodiscard]] virtual bool exact_l3() const { return false; }
    // Probability that a decrease happened behind us (Prob models); 1.0 where meaningless.
    [[nodiscard]] virtual double prob_behind(std::int64_t /*front*/, std::int64_t /*back*/) const { return 1.0; }
};

std::unique_ptr<QueueModel> make_queue_model(const QueueModelConfig&);  // std::invalid_argument on power <= 0

}  // namespace meridian::backtest
