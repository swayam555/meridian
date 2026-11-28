#include "meridian/backtest/queue_model.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace meridian::backtest {
namespace {

class RiskAverse final : public QueueModel {
  public:
    void on_new(std::int64_t& front, std::int64_t level_qty) override { front = level_qty; }
    void on_level_decrease(std::int64_t&, std::int64_t, std::int64_t, qc::RngStream&) override {}
    void on_trade_at_level(std::int64_t& front, std::int64_t traded) override { front -= traded; }
};

class L3Fifo final : public QueueModel {
  public:
    void on_new(std::int64_t& front, std::int64_t level_qty) override { front = level_qty; }
    // Called only for orders that were ahead of ours: exact.
    void on_level_decrease(std::int64_t& front, std::int64_t, std::int64_t dec, qc::RngStream&) override { front -= dec; }
    void on_trade_at_level(std::int64_t& front, std::int64_t traded) override { front -= traded; }
    bool exact_l3() const override { return true; }
};

class Prob final : public QueueModel {
  public:
    Prob(bool log, double power) : log_(log), power_(power) {}
    void on_new(std::int64_t& front, std::int64_t level_qty) override { front = level_qty; }
    void on_trade_at_level(std::int64_t& front, std::int64_t traded) override { front -= traded; }
    double prob_behind(std::int64_t front, std::int64_t back) const override {
        const double ff = f(static_cast<double>(std::max<std::int64_t>(front, 0)));
        const double fb = f(static_cast<double>(std::max<std::int64_t>(back, 0)));
        const double den = ff + fb;
        return den > 0.0 ? fb / den : 1.0;
    }
    void on_level_decrease(std::int64_t& front, std::int64_t back, std::int64_t dec, qc::RngStream& rng) override {
        if (dec <= 0 || front <= 0) return;
        const double p = prob_behind(front, back);
        const double d = static_cast<double>(dec);
        const double fr = static_cast<double>(front);
        const double est = fr - (1.0 - p) * d + std::min(static_cast<double>(back) - p * d, 0.0);
        double reduction = fr - std::max(est, 0.0);  // >= 0
        const double nearest = std::round(reduction);
        if (std::fabs(reduction - nearest) < 1e-9) reduction = nearest;  // 0.9999999999999998 is 1 lot, not a coin flip
        auto whole = static_cast<std::int64_t>(std::floor(reduction));
        const double frac = reduction - static_cast<double>(whole);
        if (frac > 0.0 && rng.uniform() < frac) ++whole;  // unbiased stochastic rounding
        front -= std::min(whole, front);
    }

  private:
    double f(double x) const { return log_ ? std::log1p(x) : std::pow(x, power_); }
    bool log_;
    double power_;
};

}  // namespace

std::unique_ptr<QueueModel> make_queue_model(const QueueModelConfig& c) {
    switch (c.kind) {
        case QueueModelKind::RiskAverse: return std::make_unique<RiskAverse>();
        case QueueModelKind::L3Fifo: return std::make_unique<L3Fifo>();
        case QueueModelKind::ProbPower:
            if (!(c.power > 0.0)) throw std::invalid_argument("queue model: power must be positive");
            return std::make_unique<Prob>(false, c.power);
        case QueueModelKind::ProbLog: return std::make_unique<Prob>(true, 0.0);
    }
    throw std::invalid_argument("queue model: unknown kind");
}

}  // namespace meridian::backtest
