#include "meridian/alpha/signal_strategy.hpp"

#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>

#include "meridian/ml/labels.hpp"
#include "meridian/ml/logistic.hpp"
#include "meridian/ml/metrics.hpp"

namespace meridian::alpha {
namespace {
inline std::size_t ix(std::int64_t i) { return static_cast<std::size_t>(i); }

TrainingSet subset(const TrainingSet& s, const std::vector<std::int64_t>& idx) {
    TrainingSet o;
    o.X = numerics::Mat(static_cast<int>(idx.size()), s.X.cols);
    for (std::size_t r = 0; r < idx.size(); ++r) {
        for (int c = 0; c < s.X.cols; ++c) o.X(static_cast<int>(r), c) = s.X(static_cast<int>(idx[r]), c);
        o.y.push_back(s.y[ix(idx[r])]), o.t.push_back(s.t[ix(idx[r])]), o.span.push_back(s.span[ix(idx[r])]);
    }
    return o;
}
}  // namespace

double SignalModel::edge(const FeatureRow& r) const {
    const std::vector<double> x = r.as_vector();
    if (kind == SignalConfig::Model::Gbt) return gbt.predict_row(x) - 0.5;
    double z = lin.b;
    for (std::size_t j = 0; j < x.size(); ++j) z += lin.w[j] * (x[j] - sd.mean[j]) / sd.sd[j];
    return kind == SignalConfig::Model::Logistic ? ml::sigmoid(z) - 0.5 : 0.5 * z;
}

TrainingSet make_training_set(const FeatureSet& fs, double barrier_ticks, int horizon_rows) {
    const auto n = static_cast<std::int64_t>(fs.rows.size());
    if (!(barrier_ticks > 0.0) || horizon_rows < 1 || n < horizon_rows + 60)
        throw std::invalid_argument("make_training_set: bad barrier / horizon or too few rows");
    double mean_mid = 0.0;
    for (double m : fs.mid) mean_mid += m;
    mean_mid /= static_cast<double>(n);
    const double frac = barrier_ticks / mean_mid;
    const ml::TripleBarrier tb = ml::triple_barrier(fs.mid, frac, frac, horizon_rows);
    TrainingSet out;
    std::vector<std::vector<double>> rows;
    for (std::int64_t t = 0; t + horizon_rows < n; ++t) {
        if (tb.label[ix(t)] == 0) continue;
        rows.push_back(fs.rows[ix(t)].as_vector());
        out.y.push_back(tb.label[ix(t)] > 0 ? 1.0 : 0.0);
        out.t.push_back(t);
        out.span.push_back(tb.span[ix(t)]);
    }
    if (rows.size() < 50) throw std::invalid_argument("make_training_set: fewer than 50 labelled rows");
    out.X = numerics::Mat(static_cast<int>(rows.size()), kNumFeatures);
    for (std::size_t r = 0; r < rows.size(); ++r)
        for (int c = 0; c < kNumFeatures; ++c) out.X(static_cast<int>(r), c) = rows[r][ix(c)];
    return out;
}

std::shared_ptr<const SignalModel> train_signal_model(const TrainingSet& ts, const SignalConfig& cfg) {
    const double pos = std::count(ts.y.begin(), ts.y.end(), 1.0);
    if (ts.y.size() < 50 || pos == 0.0 || pos == static_cast<double>(ts.y.size()))
        throw std::invalid_argument("train_signal_model: needs >= 50 rows and both classes");
    auto m = std::make_shared<SignalModel>();
    m->kind = cfg.model;
    if (cfg.model == SignalConfig::Model::Gbt) {
        ml::GbtConfig g = cfg.gbt;
        g.loss = ml::GbtConfig::Loss::Logistic;
        m->gbt.fit(ts.X, ts.y, g);
        return m;
    }
    m->sd.fit(ts.X);
    const numerics::Mat Xs = m->sd.transform(ts.X);
    if (cfg.model == SignalConfig::Model::Logistic) {
        m->lin = ml::logistic_irls(Xs, ts.y, cfg.l2).m;
    } else {
        numerics::Vec ypm(ts.y.size());
        for (std::size_t i = 0; i < ypm.size(); ++i) ypm[i] = 2.0 * ts.y[i] - 1.0;
        m->lin = ml::ridge(Xs, ypm, cfg.ridge_lambda);
    }
    return m;
}

double purged_cv_auc(const TrainingSet& ts, const SignalConfig& cfg, int k, double embargo_frac) {
    const auto splits = eval::purged_kfold(ts.span, k, embargo_frac);
    double sum = 0.0;
    int used = 0;
    for (const auto& sp : splits) {
        if (sp.train.size() < 50 || sp.test.empty()) continue;
        const TrainingSet tr = subset(ts, sp.train), te = subset(ts, sp.test);
        const double npos = std::count(tr.y.begin(), tr.y.end(), 1.0);
        if (npos == 0.0 || npos == static_cast<double>(tr.y.size())) continue;
        const auto model = train_signal_model(tr, cfg);
        std::vector<double> score(te.y.size());
        for (std::size_t i = 0; i < score.size(); ++i) {
            FeatureRow r;
            r.ofi = te.X(static_cast<int>(i), 0), r.imb = te.X(static_cast<int>(i), 1), r.spread = te.X(static_cast<int>(i), 2);
            r.microprice_dev = te.X(static_cast<int>(i), 3), r.ret_1 = te.X(static_cast<int>(i), 4);
            r.ret_10 = te.X(static_cast<int>(i), 5), r.vol_10 = te.X(static_cast<int>(i), 6);
            score[i] = model->edge(r);
        }
        const double a = ml::auc(score, te.y);
        if (std::isfinite(a)) sum += a, ++used;
    }
    return used > 0 ? sum / used : std::nan("");
}

namespace {
class SignalStrategy final : public backtest::Strategy {
  public:
    SignalStrategy(const SignalConfig& c, SymbolId sym, std::shared_ptr<const SignalModel> m)
        : cfg_(c), sym_(sym), model_(std::move(m)), fb_(c.bucket) {}
    std::string name() const override { return "ml_signal"; }

    void on_book_for(SymbolId s, const exchange::BookView& b, backtest::OrderSink& out) override {
        if (s != sym_) return;
        const Px bid = b.best_bid(), ask = b.best_ask();
        if (bid == kNoPx || ask == kNoPx) return;
        const int done = fb_.observe(Quote{out.now(), bid, ask, b.bid_qty_at(bid), b.ask_qty_at(ask)});
        if (done > 0) {
            const double edge = model_->edge(fb_.rows().back());
            hold_ = std::max(0, hold_ - done);
            const bool closing = cfg_.flatten_at > 0 && out.now() >= cfg_.flatten_at;
            if (closing) {
                tgt_ = 0, hold_ = 0;
            } else if (std::fabs(edge) > cfg_.threshold && (tgt_ == 0 || (edge > 0) != (tgt_ > 0))) {
                tgt_ = edge > 0 ? cfg_.size : -cfg_.size, hold_ = cfg_.horizon_events;
            } else if (hold_ == 0) {
                tgt_ = 0;
            }
        }
        reconcile(out);
    }
    void on_fill(const backtest::FillReport& f, backtest::OrderSink&) override {
        pos_ += f.side == Side::Buy ? f.qty : -f.qty;
        if (f.order_done) live_.erase(f.cl_id);
    }
    void on_reject(ClientOrderId cl, exchange::Reject, backtest::OrderSink&) override { live_.erase(cl); }
    void on_cancel(ClientOrderId cl, backtest::OrderSink&) override { live_.erase(cl); }

  private:
    void reconcile(backtest::OrderSink& out) {
        const Qty gap = tgt_ - pos_;
        if (!live_.empty() || gap == 0) return;
        exchange::NewOrder n;
        n.sym = sym_, n.side = gap > 0 ? Side::Buy : Side::Sell, n.type = exchange::OrdType::Market;
        n.tif = exchange::Tif::Ioc, n.qty = gap > 0 ? gap : -gap;
        live_.insert(out.send(n));
    }
    SignalConfig cfg_;
    SymbolId sym_;
    std::shared_ptr<const SignalModel> model_;
    FeatureBuilder fb_;
    Qty pos_ = 0, tgt_ = 0;
    int hold_ = 0;
    std::set<ClientOrderId> live_;
};
}  // namespace

std::unique_ptr<backtest::Strategy> make_signal_strategy(const SignalConfig& cfg, SymbolId sym,
                                                         std::shared_ptr<const void> trained) {
    const auto m = std::static_pointer_cast<const SignalModel>(trained);
    if (!m) throw std::invalid_argument("make_signal_strategy: no trained model");
    if (cfg.size < 1 || cfg.horizon_events < 1 || cfg.bucket < 1 || !(cfg.threshold >= 0.0))
        throw std::invalid_argument("make_signal_strategy: bad config");
    return std::make_unique<SignalStrategy>(cfg, sym, m);
}

}  // namespace meridian::alpha
