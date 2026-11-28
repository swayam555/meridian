#include "meridian/backtest/latency.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace meridian::backtest {
namespace {

class Constant final : public LatencyModel {
  public:
    Constant(Ts e, Ts m, Ts a) : e_(e), m_(m), a_(a) {}
    Ts order_entry(qc::RngStream&) override { return e_; }
    Ts market_data(qc::RngStream&) override { return m_; }
    Ts ack(qc::RngStream&) override { return a_; }
    Ts min_market_data() const override { return m_; }
    Ts min_ack() const override { return a_; }

  private:
    Ts e_, m_, a_;
};

class Lognormal final : public LatencyModel {
  public:
    Lognormal(Ts me, double se, Ts mm, double sm, Ts floor) : me_(me), se_(se), mm_(mm), sm_(sm), floor_(floor) {}
    Ts order_entry(qc::RngStream& r) override { return draw(me_, se_, r); }
    Ts market_data(qc::RngStream& r) override { return draw(mm_, sm_, r); }
    Ts ack(qc::RngStream& r) override { return draw(me_, se_, r); }
    Ts min_market_data() const override { return floor_; }
    Ts min_ack() const override { return floor_; }

  private:
    Ts draw(Ts median, double sigma, qc::RngStream& r) const {
        const double v = static_cast<double>(median) * std::exp(sigma * r.normal());
        return std::max(floor_, static_cast<Ts>(std::llround(std::min(v, 1e15))));
    }
    Ts me_;
    double se_;
    Ts mm_;
    double sm_;
    Ts floor_;
};

}  // namespace

std::unique_ptr<LatencyModel> constant_latency(Ts entry, Ts md, Ts ack) {
    if (entry < 0 || md < 0 || ack < 0) throw std::invalid_argument("constant_latency: negative delay");
    return std::make_unique<Constant>(entry, md, ack);
}

std::unique_ptr<LatencyModel> lognormal_latency(Ts median_entry, double sigma, Ts median_md, double sigma_md,
                                                Ts floor) {
    if (median_entry < 1 || median_md < 1 || floor < 0 || !(sigma >= 0.0) || !(sigma_md >= 0.0))
        throw std::invalid_argument("lognormal_latency: bad parameters");
    return std::make_unique<Lognormal>(median_entry, sigma, median_md, sigma_md, floor);
}

}  // namespace meridian::backtest
