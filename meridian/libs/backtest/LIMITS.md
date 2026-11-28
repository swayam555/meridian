# backtest: known limits

## WP-13

backtest: ReplayVenue assumes the strategy does not affect the market (no impact, no queue displacement beyond
the queue model). Probabilistic queue models follow the hftbacktest conventions, and their accuracy versus real
queues is unknown. L3Fifo is exact only for the replayed feed's own orders. SimVenue is exact relative to the
simulated market, which is itself a model (flow LIMITS). Latency is a random model, not measured. Fees are a flat
schedule (no tiers). Equity marks to mid.

Discovered while implementing:

- Prob model direction: WORKPLAN says "front decreases by dec·f(0)/(f(0)+f(front)) = 0" for back = 0. research/01
  (verified) says p = f(back)/(f(back)+f(front)) is the probability the decrease was BEHIND us, and
  front' = front - (1-p)·dec + min(back - p·dec, 0). Implemented as research/01. With back = 0, p = 0 (the formula
  value the WORKPLAN quotes) and the whole decrease is in front, which is the "front-of-queue cancel" it calls
  equivalent. Tests check p = 0 and the full decrease. The model works in integer lots: the fractional part of the
  reduction is rounded stochastically (unbiased) from the venue's QueueModel stream; reductions within 1e-9 of an
  integer are snapped to it. Decreases are attributed from the message type (X/D/U are decreases, E are trades), so
  hftbacktest's "cum_trade_qty" correction is not needed. The venue also clamps front to the level's remaining
  external quantity after every change (RiskAverse's "front = min(front, level qty)").
- Fill rules in ReplayVenue: a trade (E/C) of q lots at our level reduces front by q and a negative front is filled
  (partial fills; the order then sits at front 0). A trade at a price strictly worse than ours on our side (an
  aggressor swept through our price) fills the whole remainder at our price. Phases are not modelled beyond the
  'H' trading state (orders are rejected WrongPhase unless 'T'). Auction E messages are treated as ordinary trades.
- L3Fifo ahead/behind uses a venue-local arrival index (an order is ahead of ours iff it was added before we joined;
  a replace sends the new reference to the back), not ITCH reference numbers.
- Replay taker orders walk at most 64 displayed levels and do not consume what they take: two strategy takers at the
  same instant can take the same liquidity. Market data is delivered per timestamp group (one snapshot after all
  messages of a timestamp), the sim delivers one per engine command.
- Timeline contract (SimVenue): the simulator is advanced in lock-step windows of at most min(min_market_data,
  min_ack) of the latency model, so strategy callbacks and order arrivals happen at exactly the clock time they are
  due. Cost is therefore proportional to horizon / that floor (about 3.6e8 windows per simulated hour at a 10 us
  floor). Every md / ack draw is clamped to the model's declared floor (default 1 us, constant and lognormal report
  their own), entry to >= 1 ns. Messages on one channel never overtake each other (arrival = max(draw, previous)).
- Additions to ARCHITECTURE 6.8 (compatible): `Strategy::on_book_for(sym, book, sink)` (default forwards to
  on_book; multi-symbol strategies override it), `LatencyModel::min_market_data/min_ack` (defaults 1 us),
  `QueueModel::exact_l3/prob_behind` (defaults), `RunConfig::{snapshot_levels, tick_px4}`, `ReplayVenue` class
  (run_replay is a wrapper; `queue_front()` for tests). Strategy-facing BookView is a copy of the top
  `snapshot_levels` (default 10, max 16) levels; quantities outside them read 0 and queue_ahead reads -1.
- A cancel / modify of an order the venue has not seen accepted (rejected earlier, or never existed) is answered by
  the venue with Reject::UnknownOrder without reaching the engine; a cancel of a known id goes to the engine.
  Cancel cl_ids that were never issued are ignored silently.
- Fills of auctions: both sides rest, so both are reported as maker fills (buy side = the event's taker).
  FillReport.fee is in micro tick-lots; FillReport.ts is the exchange time, the strategy hears of it later.
- Fees: per-lot + notional·mbps/10 on a 10x scaled integer, truncated once toward zero on the total; min_fee_micro
  lifts only fees that are positive before truncation.
- journal (the strategy event log of the WORKPLAN deps) is not used: the result carries fills and equity. The
  library therefore depends on core, numerics (unused so far), exchange, feed, flow.
- sim_vs_replay: for a one-lot order two ticks behind the touch the replay fills equal the sim fills in all 24 runs.
  At the touch, 2 of 24 runs differ because the strategy's own order becomes the best price in the sim and moves the
  ZI agents' pricing (impact the replay cannot have); reported with a soft check.
- Internal helper header/translation unit not in the WORKPLAN file list: src/venue_core.{hpp,cpp}.
