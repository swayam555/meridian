// Order-flow features on fixed time buckets (ARCHITECTURE 6.13). One FeatureBuilder serves both the offline training
// path (best quotes rebuilt from an exchange event stream) and the live strategy (best quotes from BookView), so the two
// cannot drift apart. A row describes the state at the END of its bucket and uses only observations with ts <= that end.
#pragma once
#include <cstdint>
#include <vector>

#include "meridian/exchange/types.hpp"

namespace meridian::alpha {

inline constexpr int kNumFeatures = 7;

// Every field is in ticks or lots; imb is dimensionless.
struct FeatureRow {
    double ofi = 0.0;            // sum over the bucket of the Cont-Kukanov-Stoikov best-quote order flow imbalance e_n, lots
    double imb = 0.0;            // (Qb - Qa) / (Qb + Qa) of the last quotes in the bucket
    double spread = 0.0;         // ask - bid, ticks
    double microprice_dev = 0.0; // (Qb Pa + Qa Pb)/(Qb + Qa) - mid, ticks (= imb * spread / 2)
    double ret_1 = 0.0;          // mid(end) - mid(previous bucket end), ticks (0 for the first row)
    double ret_10 = 0.0;         // mid(end) - mid(end of 10 rows earlier, or the first row), ticks
    double vol_10 = 0.0;         // sqrt(mean of ret_1^2 over the last up to 10 rows including this one), ticks
    [[nodiscard]] std::vector<double> as_vector() const { return {ofi, imb, spread, microprice_dev, ret_1, ret_10, vol_10}; }
};

// An observation of the best quotes. Observations with an empty side are ignored.
struct Quote {
    Ts ts = 0;
    Px bid = kNoPx, ask = kNoPx;
    Qty bid_qty = 0, ask_qty = 0;
};

class FeatureBuilder {
  public:
    explicit FeatureBuilder(Ts bucket);  // throws std::invalid_argument if bucket < 1
    // ts must be non-decreasing. Completes every bucket strictly before the one containing q.ts (empty buckets repeat the
    // last state with ofi = 0). Returns the number of rows completed by this call.
    int observe(const Quote& q);
    // Completes the open bucket (end of data). Returns 1 if a row was added.
    int finish();

    [[nodiscard]] const std::vector<FeatureRow>& rows() const { return rows_; }
    [[nodiscard]] const std::vector<Ts>& end_ts() const { return end_ts_; }     // exclusive end of row i's bucket
    [[nodiscard]] const std::vector<double>& mid_end() const { return mid_; }   // mid at the end of row i's bucket, ticks
    [[nodiscard]] Ts bucket() const { return bucket_; }

  private:
    void emit(std::int64_t k);
    Ts bucket_;
    std::vector<FeatureRow> rows_;
    std::vector<Ts> end_ts_;
    std::vector<double> mid_;
    bool started_ = false;
    std::int64_t cur_ = 0;  // index of the open bucket
    Quote last_;            // the last valid observation (all buckets at or after the first one have a state)
    double ofi_ = 0.0;
    bool open_ = false;
};

// Rebuilds the best quotes of symbol `spec.id` from an event stream (Accepted / Trade / Cancelled / Replaced; stops,
// pegs, icebergs, STP decrements and auctions are not modelled) and returns the rows of every bucket from the first two-sided quote
// to the last event. The book is observed at command boundaries, like flow::OfiAccumulator.
struct FeatureSet {
    std::vector<FeatureRow> rows;
    std::vector<Ts> end_ts;
    std::vector<double> mid;
};
[[nodiscard]] FeatureSet build_feature_set(const std::vector<exchange::Event>& events, const exchange::SymbolSpec& spec,
                                           Ts bucket);
[[nodiscard]] std::vector<FeatureRow> build_features(const std::vector<exchange::Event>& events,
                                                     const exchange::SymbolSpec& spec, Ts bucket);

}  // namespace meridian::alpha
