# feed: known limits

## WP-08

feed: "ITCH 5.0-style". Message layouts follow the public TotalView-ITCH 5.0 lengths and field order, but the
encoder has not been validated against real NASDAQ sample files, so that is [UNVERIFIED]. The length-prefixed file
framing is our own. Prices are u32 px4, as in ITCH, so instruments whose px × tick_px4 exceeds 2³²−1 are rejected
at configuration. MoldUDP64 is framing only (no UDP sockets, no retransmission server). The engine has no hidden
orders, so non-cross 'P' messages are never produced, though they are decoded. L3BookBuilder uses std::map and is
not tuned for production feed rates.

Discovered while implementing:

- Field offsets and sizes of all 23 types were compared with the tables of the Nasdaq specification PDF
  (NQTVITCHspecification.pdf). That checks the layout, not conformance against real feed data.
- Addition to the ARCHITECTURE 6.5 interface: `ItchPublisher::end_of_command()` must be called after every
  `Engine::submit`. An incoming or re-priced order rests only when its matching ends, and no event says so; without
  the call its A / U / D is delayed until the next event (and `end_of_day`).
- The publisher works from events alone and relies on engine conventions that ARCHITECTURE does not spell out:
  `leaves` of Accepted / StopTriggered / Replaced is what the order can show (0 = not displayed; the slice size for an
  iceberg), `leaves` of Trade / Cancelled / IcebergRefill is the total remaining, and a partial Cancelled (STP
  decrement) takes `qty` off the displayed slice. If the engine changes these, the L3 consistency tests are what
  catches it. A publisher attached to an engine that already holds orders (for example after `load`) knows nothing of
  them: their later executions are not published.
- Auction trades: BOTH displayed participants get an 'E' (they both rested), not only the maker as the WORKPLAN
  sentence says; publishing the maker alone would leave the taker's shares in the rebuilt book. The auction volume is
  reported once, in the 'Q', so summing 'E' shares over an uncross counts it twice. Real NASDAQ feeds report cross
  executions with 'C' (non-printable); we follow the WORKPLAN and send 'E'.
- An uncross in which one iceberg refills several times produces an E and a new A per slice, as in continuous
  trading. A market order queued for an auction is never published, so only its counterparty's E shows the fill (the Q
  still carries the full volume).
- A modify to the same price and the same quantity loses priority in the engine, so it publishes 'U'.
- Trading state in 'H': 'T' in Continuous, 'H' for Halted and Closed, 'Q' for every order-collection phase.
- 'I' sends the engine's single indicative price as far, near and current reference price; price variation is ' '.
  'R' fields other than stock and locate are fixed placeholders. Tracking number is always 0. System events use
  locate 0.
- Configuration also rejects: SymbolId 65535 (locate = id + 1), names over 8 characters, negative min_px,
  tick_px4 <= 0 and max_order_qty over 2^32-1.
- `decode_one` never returns BadLength (it has no frame to compare with); `mold_decode` and
  `mer_itch_tool validate` do. BadField covers only the buy/sell indicator of A, F and P; other alpha fields are not
  validated.
- Fuzz invariants are structural (level sums, index size, no zero-share order, unknown refs not applied, decode then
  encode gives the same bytes). "Not crossed" is NOT asserted on mutated streams, where a crossed book is a legal
  reading of the input; it is asserted on engine-generated streams in the L3 consistency tests.
- The 200-message engine stream seed is split into two files to stay under 4 KiB each; stream seeds depend on engine
  behaviour and are not pinned byte for byte.
- L3 consistency uses a 3-symbol seeded session (apps/session.hpp) with every order type and random phase walks. The
  book stays small (at most 225 live orders), so deep-book behaviour is not exercised. The slow test (30 x 50 000
  commands, 2.18 M messages) takes about 12 s; depth is compared after every command, all live orders every 64th
  command and a 16-order sample otherwise (the non-slow test compares all live orders after every command).
- The L3 tests and the publisher were run against exchange as WP-07 stood on 2026-11-28, while that work was still in
  progress; later behaviour changes there would show up in these tests.
- Long fuzz runs (release, no failures), 10^7 iterations each: itch seeds 1/2/3 accepted 5 686 505 / 5 687 611 /
  5 688 361; mold seeds 1/2/3 accepted 1 211 035 / 1 209 882 / 1 209 700.
- Bench baseline (build lock held, load average about 3-4): decode 18.8 ns (52.6 M msg/s; a second run gave 48.9, so
  the [S] target of 50 M is met only within noise), encode 15.8 ns (60 M msg/s), builder apply 71 ns (14 M msg/s).
  `l3_apply` includes the decode and uses a small book, so it is optimistic for deep books.
