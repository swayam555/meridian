# exchange: known limits

## WP-05

exchange-I: single-threaded engine, so callers serialise. Price ladders are dense, so symbols must have fewer than
2²⁰ ticks between min_px and max_px (sparse ladders are out of scope). No hidden orders, no minimum quantity, no
odd lots, no self-match trade reporting. The order types in types.hpp marked as WP-07 are rejected with
Unsupported in this version. The reference engine is O(n) per operation and is only for tests. The semantics are
those written in ARCHITECTURE §6.4. They resemble common exchange rules but do not model any specific venue.

Discovered while implementing (choices where ARCHITECTURE 6.4 is silent; Engine and ReferenceEngine share them):

- Range rule: `max_px - min_px` must be below 2^20 (2^20 ticks inclusive is the largest ladder). `min_px` may not be
  `kNoPx`. `add_symbol` throws on a violation or a duplicate id. Each symbol allocates about 25 bytes per tick per side.
- `EngineConfig::max_orders` is allocated up front (64-byte slots; the default 2^22 is about 270 MB per engine).
  `load` builds the new state beside the old one, so it briefly needs twice that.
- `PoolExhausted` is checked before matching: a Day/Gtc limit is refused when the pool is full even if it would have
  filled completely. IOC, FOK and market orders are unaffected.
- Check order for New: UnknownSymbol, Unsupported, WrongPhase, BadTifForType, BadQty, BadPx / PxOutOfRange,
  PoolExhausted, PostOnlyWouldCross, FOK dry run. A rejected New consumes no OrderId.
- `BadTifForType` also covers post-only on IOC / FOK / market and any unknown flag bit. `stop_px`, `peg` and
  `peg_offset` are ignored on Limit and Market orders.
- STP needs a non-zero group on both sides and a taker mode other than None. The maker's mode is never read.
- FOK (rule 2): the dry run walks the whole crossing range (for Market, the first `max_sweep_levels` levels). If the
  quantity outside the taker's STP group is short it is `FokNotFillable`; otherwise any conflicting order anywhere in
  that range gives `FokStpConflict`, even one that execution would never have reached.
- Decrement emits two `Cancelled(Stp)` events, maker first; `qty` is the amount removed and `leaves` what is left.
- A modify that would make a post-only order cross is rejected with `PostOnlyWouldCross` and the order is untouched.
  A modify that re-enters the book matches with the order's stored STP group and mode; the sweep limit applies only to
  Market orders. `new_qty <= 0` is a cancel and ignores `new_px`. A modify to the same price and quantity loses
  priority (rule 5, "every other case").
- Only `SetPhase(Continuous)` is accepted (it emits PhaseChanged); every other phase is `Unsupported`.
- `OrderInfo::type` is always Limit (nothing else can rest in WP-05) and `queue_ahead` is O(orders ahead).
- `state_hash` covers live orders only (and symbol ids / side markers), as specified. It does not cover id and
  sequence counters, phase or last trade price, so equal hashes do not imply equal future event numbering.
- The save format carries no checksum. `load` rejects truncated, trailing, out-of-range and internally inconsistent
  input (strong exception guarantee) but cannot detect corruption that still describes a valid book. It does not cap
  the total ladder memory a snapshot may declare, so only load trusted or size-limited snapshots.
- Codec: fixed 121-byte commands and 146-byte events, all sub-structs always encoded, no version byte or checksum
  (framing and integrity belong to the journal / gateway). Bytes past the fixed size are ignored by decode.
- The bitmap is 64-ary with as many levels as the range needs (up to four for 2^20 ticks), not exactly two.
- The ReferenceEngine is a flat vector of orders with linear scans rather than the `std::map<Px, std::deque>` sketch
  in ARCHITECTURE, to share as little structure as possible with Engine. Both were written by the same author, so
  the differential test cannot catch a shared misreading of the rules; the hand scenarios are the check on that.
- The differential command generator lives in `apps/random_flow.hpp` (shared with `mer_book`). The slow test
  compares events on every command but depth, invariants, queue_ahead and hash only periodically; the unit test
  compares depth and invariants after every command. The slow test runs its 20 seeds on 8 threads (labelled
  `parallel`, 4 x 20 000 commands under tsan): single-threaded it exceeds the 120 s budget (about 346 s before the
  oracle was optimised, over 120 s after, 131 s on 4 threads).
- Added tests beyond the WORKPLAN list: test_unsupported, test_hash, test_ladder (bitmap and id map against std
  containers) and a `mer.exchange.cli_smoke` run of `mer_book`.
- Slow-test timing on this machine (8 threads): 83 s run alone, but 129 s inside a full release ctest while other work
  was loading the machine (load average about 10-14). It can exceed the 120 s budget under load.
- Bench baseline (taken under the build lock but with load average 9-13, so treat it as pessimistic): 4.9 Mops/s for
  the 1- and 8-symbol mixes, 3.9 Mops/s with 10^6 resting orders (soft target is 4).
- Long fuzz run: `mer_fuzz_codec --iters 10000000 --seed 1`, 1 170 932 accepted, no failure (release build).

## WP-07

exchange-II: stops trigger on the last trade price only (not on the bid/ask), and cascades are capped per command
(max_stop_cascade) with deterministic carry-over. Iceberg refills always lose priority, and refill size is fixed
(no random refill). Pegs reprice after each command, not continuously, and lose priority on every reprice. Uncross
follows the rule in ARCHITECTURE §6.4 rule 11: a plausible composite of common auction rules, not a replica of any
exchange. No volatility interruptions, no price collars, no auction extensions.

The WP-05 paragraphs above that speak of `Unsupported` types, "only SetPhase(Continuous)" and
`OrderInfo::type is always Limit` are superseded by this section.

### Readings chosen where ARCHITECTURE 6.4 is silent or ambiguous

Both engines implement these. The same author wrote both, so the differential test cannot catch a misreading; the
hand scenarios (written before the code) state each reading.

Stops (rule 7):
- Triggers are evaluated only after a trade has printed. A stop already through the market when entered waits for the
  next print that satisfies it.
- When buy and sell stops are eligible together, buys are queued first, then sells. The cascade is breadth-first:
  newly eligible stops join the back of the queue.
- `max_stop_cascade` is one budget per `submit()`, shared by carried and new triggers. It must be at least 1 (new
  `add_symbol` check). Carried stops run only while the symbol is in Continuous. A carried stop can still be
  cancelled if the budget does not reach it; it counts as pending, not untriggered.
- Stop and StopLimit take Day / Gtc only. Modifying an untriggered or pending stop is `Unsupported` (`new_qty <= 0`
  still cancels).

Icebergs (rule 8):
- `0 < display_qty < qty` is an iceberg, allowed on Limit (Day, Gtc, AtOpen, AtClose) and StopLimit. On IOC, FOK,
  Market or Stop it is `BadTifForType`; on a peg it is `Unsupported`; negative or non-lot is `BadQty`.
- FOK's dry run counts the reserve (one sweep can reach it). So do the indicative price and the uncross, which would
  otherwise leave the book crossed. Depth and `queue_ahead` show visible quantity only.
- STP Decrement acts on the visible slice (and refills); CancelOldest / CancelBoth remove the whole order.
- A shrinking modify gives up reserve first, then visible quantity.
- A slice of 1 lot on a large order produces one trade and one refill event per lot: there is no minimum slice.

Pegs (rule 9):
- A peg moves, emits PegRepriced and loses priority only when its target price changes, not on every reference change.
- Passes repeat within one command until the reference stops moving; each pass visits pegs once in OrderId order.
- "Never cross" for Market pegs is enforced against the whole opposite book (pegs included), not only the reference.
  A Market peg held back by an opposite peg moves again only when the reference changes.
- Targets outside [min_px, max_px] are clamped; a Market peg that cannot be placed inside without crossing is parked.
  `|peg_offset| >= 2^20` is `PxOutOfRange`; peg `None` is `BadPx`; pegs take Day / Gtc only, no post-only.
- Pegs reprice in every phase; they only match in Continuous. `Modify::new_px` is ignored for pegs and for waiting
  market orders.

Phases and auctions (rules 10, 11):
- Every SetPhase transition is accepted. The uncross runs on OpeningAuction to Continuous, ClosingAuction to Closed,
  and on any other non-Continuous phase to Continuous (so the continuous book is never crossed). Other transitions,
  for example PreClose to Closed, only change the phase. The book may be crossed in collecting, Halted and Closed.
- At any uncross every waiting order takes part (including AtClose after PreClose to Continuous). Market and AtOpen /
  AtClose remainders are then cancelled `AuctionUnfilled`. Into Closed, everything else on the book, Gtc and parked
  pegs included, is cancelled `Expired`, as rule 11 says literally. Untriggered and pending stops are not expired.
  These cancels are emitted in OrderId order, before PhaseChanged.
- No STP in auctions (there is no taker; applying it could leave the book crossed). Post-only keeps rule 4 in every
  phase. Modify is `WrongPhase` in Closed and Halted; only cancel works there.
- Imbalance is emitted after a command that changed the auction book, not on the phase change itself. With no
  executable volume it carries `ind_px = kNoPx` and zeros. Uncross is emitted only when something executes.
- TESTPLAN D-2 says "try every price in the book's range" while rule 11 restricts candidates to prices holding a
  limit order. The brute force follows rule 11 and also checks that no other price would execute more.

### Event field conventions (for feed, gateway, backtest)

- Accepted, Replaced, StopTriggered, PegRepriced: `qty` = total remaining, `leaves` = the most the order can show
  (slice size for an iceberg, 0 for an untriggered stop or a parked / unpriceable peg). After an in-place shrink,
  `Replaced.leaves` is the new visible quantity. `px = kNoPx` for market and parked orders.
- IcebergRefill: `qty` = new visible slice, `leaves` = total remaining; it follows the event that emptied the slice.
  `Trade.maker_done` means nothing is left, reserve included.
- Auction trades: `auction = true`, `taker` is the buy order and `maker` the sell order. Both were resting.

### Other limits and changes

- `uncross_price` and the indicative are O(price levels + icebergs) after every command in a collecting phase.
- Finding the peg reference skips over pegs order by order, so many pegs at the best price make each command
  O(pegs). Side data for icebergs, stops and pegs (40 bytes per pool slot) is allocated when the first one arrives.
- The save format is now "EXC2"; "EXC1" snapshots from WP-05 are rejected. `state_hash` of a book holding only plain
  orders is computed as in WP-05; the other queues are appended only when non-empty.

### WP-05 tests changed

- `test_unsupported`: rewritten. Stops, pegs, icebergs, AtOpen / AtClose and other phases are no longer Unsupported.
- `apps/random_flow.hpp` (used by `test_diff_random*`): two "invalid" cases would have become valid. `display_qty = 1`
  became a peg iceberg (still Unsupported) and a random phase now targets unknown symbol 9, so that flow stays in
  Continuous with plain orders. Seeds, command counts and assertions are unchanged.
- `fuzz_target.hpp`: `max_order_qty = 2000`, `max_stop_cascade = 3`, four new seed files, snapshot seed regenerated.
- `scenario_util.hpp`: new syntax and event strings; the Rig now also compares phase, `order()` and `queue_ahead`.
- Bench: the per-command sequencing (carried stops, triggers, peg and auction steps) costs plain order flow some
  throughput even with a fast path. Measured back to back with identical flags at load 4-6: about 182 ns p50 per
  operation for WP-05 and 205-215 ns now on the 1- and 8-symbol mixes (238 vs 262 on the deep book), i.e. 10-18%
  slower. `bench/baseline.csv` was left unchanged (still inside the 1.5x rule).
- `diff_random_slow`: same seeds, command and event counts (20 x 2e6; 57 311 124 events). The oracle now keeps
  per-symbol stop and peg counts and skips those scans (577 to 377 CPU-s), and the test uses 10 threads instead
  of 8. Alone it took about 83 s wall before; it was 94 s inside a loaded full release run with 8 threads (129 s
  before). Its time is still dominated by O(resting orders) scans (the book reaches about 7000 orders).
  This supersedes the WP-05 timing note above.
