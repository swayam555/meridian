# flow: known limits

## WP-11

flow: simulated order flow is a model, not data. The latent liquidity crowd follows the Donier et al. (2015)
mechanism qualitatively. Its parameters are not calibrated to any market. ZI agents produce unrealistic queue
dynamics (Smith-Farmer). OFI regression results on simulated data are not evidence about real markets. Hawkes code
is moved from orderflow-lab (exponential kernels only). MarketSim is single-threaded per run, and parallelism
comes from running independent seeds.

Discovered while implementing:

- Latent crowd model (see the header of `latent.hpp`): every latent unit is renewed at refresh_rate (immigration-death,
  stationary mean density_slope * x lots at distance x from the anchor), the whole latent book moves rigidly with the
  fundamental, and intentions within reveal_ticks of the side's best are posted. cancel_rate only kills posted orders.
  Defaults (slope 20, reveal 5 ticks, memory 600 s, fundamental vol 0.1 tick/sqrt(s), unit 5 lots, 60 ticks) were set
  from the mechanism before any impact run and were not tuned toward any exponent. The default crowd has a wide
  spread (about 5.8 ticks in `mer_flow_sim`) and thin flow (about 2100 lots/h with the default NoiseTaker), so the
  microprice table of `mer_flow_sim` is empty at spread 1 for it; use `--kind=zi`.
- Concavity smoke (soft, 48 seeds, 30 min burn-in, 120 s TWAP in 60 child market orders, paired against the same seed
  without a metaorder): paired impact 0.23 +- 0.14 ticks at Q/V = 0.01 and 0.56 +- 0.15 at 0.04; ratio 2.45 (linear 4,
  square root 2), so `soft_flow_concavity_ratio_lt_2` FAILS (the se of the ratio is large, roughly 1.5). Reported, not
  tuned. The real experiment is WP-17.
- `hawkes_fit_em(times, T, dims)` estimates ONE shared decay rate (EM profile likelihood over a log grid plus golden
  section); non-uniform beta needs `fit_em` with a known beta matrix. `HawkesParams` has no `dim` field (it is
  `dim()` = mu.size()); `stationary_rates` was renamed `hawkes_stationary_mean` and throws when rho >= 1.
- ZiAgent thinning: the cancel rate depends on the live-order count at scheduling time; a draw past the current list
  is a null event, so rates stay exact. limit_rate / market_rate are per side.
- Microprice: an even `n_imb` puts imbalance exactly 0 (1 lot v 1 lot, very common) on a bucket edge, always on the up
  side; without `symmetrise` that biased g(0) to about -0.1 ticks on a symmetric ZI market. Buckets are now mirror
  symmetric and the raw test uses 11 buckets (g(0) = 0.005, worst asymmetry 0.0075 at |x| <= 0.7). Buckets with
  |imbalance| > 0.8 hold < 100 samples and are noisy.
- OFI on a ZI hour: beta 0.238, t 48.6, R2 0.40 (soft thresholds t > 10, R2 > 0.3 both pass).
- Observation points (OFI, QuoteRecorder) are command boundaries (`CommandBoundarySink::on_command_end`), so a
  driver other than MarketSim must call it itself.
- Bench (release, machine under shared load): sim_events 280 ns/step (3.5 M/s), hawkes_sim_1e6 110 ns/event.
