# exchange-sim: a deterministic stock exchange simulator on hand-written data structures

*Report draft, 5 December 2026. Outline follows spec section 12.*

## 1. Introduction and exchange mechanics

A stock exchange keeps, for every stock, an **order book**: the buy orders (bids) and sell
orders (asks) that have not traded yet. The project simulates six stocks, each with its own book,
plus trading bots and a human player, and shows the data structures working live in a browser.

**Price-time priority.** An incoming order trades against the best opposite price first; at
the same price, the oldest order first. Trades happen at the **resting** order's price, so an
aggressive buyer can get a better price than its limit (spec 5.1).

**Order types.**

- *Limit (GTC)*: trade while the price is acceptable, rest the remainder.
- *Market*: trade at any price; the remainder expires (never rests).
- *IOC* (immediate or cancel): a limit that never rests.
- *FOK* (fill or kill): all or nothing. Checked first with the Fenwick tree; rejected with no
  trades if the visible quantity at acceptable prices is short (spec 5.2).
- *Iceberg*: shows only a slice (`peak`); when the slice fills it refills and goes to the back of
  its queue (loses time priority, spec 5.3). Only visible quantity counts for FOK checks.
- *Stop / stop-limit*: wait until the last trade price reaches the trigger, then enter as a
  market / limit order. Triggered stops can trigger more stops (a cascade, spec 5.4).
- *Cancel* and *modify*: a modify that keeps the price and does not increase quantity keeps its
  place; anything else is cancel-and-replace with a new time stamp.

**Call auctions** (spec 5.5). At the open, close, and after a halt, orders collect without
matching. At the end, the single price that maximises executed volume is chosen
(demand(p) = buy quantity with limit >= p, supply(p) = sell quantity with limit <= p, volume =
min of the two); ties go to the smallest imbalance, then (our choice, the spec is silent) the
lowest price. The worked example in spec 5.5 clears at 104, and a golden test checks that.

**Circuit breakers** (spec 5.6). If the trade-price range over the last 5 simulated minutes
exceeds 5% of the window minimum, the stock halts for 60 seconds and reopens with a call auction.
4.99% and 5.00% do not halt, 5.01% does (tested).

**Accounts and margin** (spec 5.7). Before accepting a buy, the gateway checks that cash minus
money already reserved covers `qty x price`; sells need shares (no short selling). Reservations
are released on fill, cancel or expiry. Total cash and total shares never change from trading.

## 2. System architecture and the determinism decision

    UI (React, web/)  <->  Simulation facade (engine/sim/simulation.hpp)
                              |  bots, scheduler (indexed heap), scenarios, candles,
                              |  movers, leaderboard, time travel
                           Exchange (engine/market/exchange.hpp)
                              |  gateway checks, margin, sessions (open / auction / halted /
                              |  closed), circuit breakers, event log, command log
                           OrderBookT (engine/book/order_book.hpp), one per symbol
                                 RB tree of levels, FIFO lists, hash map, 4 Fenwick trees,
                                 2 stop heaps, 2 object pools

- **The book** is a template `OrderBookT<Levels, Trace>`: the price-level container (RB tree,
  skip list or flat array) and the tracing hook are chosen at compile time, so the alternatives
  cost nothing at run time and run the same tests.
- **The exchange** owns the books, accounts and breakers, turns every public call into a 56-byte
  `Command` (the command log) and every outcome into 56-byte event records (the event log).
- **The simulation** schedules bots on simulated time and keeps the analytics structures.
- A **threaded gateway** (`engine/market/threaded_gateway.hpp`) can feed the exchange from a
  second thread through the SPSC ring buffer; it produces the same log as the single-threaded path.

**Determinism.** Everything that affects output is deterministic: prices are integer ticks (no
floating point anywhere in the engine), there is one seeded random generator (xoshiro256**
written by hand, not `<random>`, so the stream is identical on every compiler and in
WebAssembly), time is a simulated clock, and no output depends on the iteration order of a hash
table. `verify.sh` greps `engine/` for wall clocks, `rand()`, `<random>` and the banned standard
containers. The payoffs:

1. **Testing.** Two engines given the same seeded stream must produce the same events, so a
   simple reference engine can check the fast one event by event (section 4).
2. **Golden hashes.** Each scenario's event log has a fixed FNV-1a hash; any behaviour change
   shows up as a hash change.
3. **Replay and time travel.** The command log alone reproduces a session byte for byte, which
   is also the fallback for time-travel positions older than the retained history.
4. **The demo cannot surprise us.** A preset plays out the same way every time.

## 3. Data structures

Each structure has a full walkthrough with a hand-traced example in `docs/structures/`. Summary:

| Structure | Used for | Key operations | Why this one | Alternatives considered |
|-----------|----------|----------------|--------------|-------------------------|
| [Red-black tree](structures/rb_tree.md) | price levels per side | insert/erase O(log L), best price O(1) (cached) | worst-case O(log L), never degrades on sorted price arrivals | skip list, flat array (benchmarked), AVL |
| [Intrusive list](structures/intrusive_list.md) | FIFO queue per price | append, unlink-from-middle O(1) | cancels hit the middle of queues; no node allocation | array (O(k) removal), `std::list` (banned, allocates) |
| [Hash map](structures/hash_map.md) | order id -> order | find/insert/erase O(1) expected | linear probing is cache friendly; backward shift avoids tombstone build-up under cancels | chaining, robin hood |
| [Object pool](structures/object_pool.md) | orders and levels | alloc/free O(1) | no malloc on the hot path, stable pointers | new/delete (benchmarked: 25-33% lower throughput) |
| [Fenwick tree](structures/fenwick.md) | depth per tick | add, prefix, lower bound O(log P) | FOK, auction and margin all need prefix sums; one small array | walking levels (benchmarked), segment tree |
| [Stop heaps](structures/heap.md) | pending stops | top O(1), push/pop/remove O(log S) | only the next trigger matters; `heapIdx` allows cancelling a stop | sorted array |
| [Indexed heap](structures/indexed_heap.md) | top movers, bot scheduler | update key O(log n) | keys change constantly; `pos[]` finds the item without search | plain heap + lazy deletion |
| [SPSC ring](structures/ring_buffer.md) | gateway -> matching thread | push/pop O(1), no locks | one producer, one consumer: atomics suffice | mutex queue |
| [Monotonic deque](structures/monotonic_deque.md) | breaker window min/max | amortised O(1) per trade | each trade enters and leaves once | rescanning the window, heap with lazy deletion |
| [Segment tree](structures/segment_tree.md) | candle range queries | query/update O(log N) | associative, non-commutative merge; updates every trade | sparse table (no updates) |
| [Persistent segment tree](structures/persistent_segtree.md) | time travel | new version O(log P) nodes | path copying shares everything else | full copies (O(P) per event), replay only |
| [Order-statistic tree](structures/order_stat_tree.md) | leaderboard rank | rank / k-th O(log n) | subtree sizes give rank without counting | sorted array (O(n) updates) |
| [Skip list](structures/skip_list.md) | benchmark alternative | O(log L) expected | simpler than a balanced tree | - |
| [Flat array + bitset](structures/flat_levels.md) | benchmark alternative | find O(1), next via bit scans | prices are bounded integers | - |

L = price levels, P = price ticks (4,096 per symbol), S = pending stops or symbols, N = candle buckets.

Implementation details worth knowing for a viva (all in the walkthroughs):

- The RB tree, intrusive list and skip list are **intrusive**: links live inside the price level
  or order, so the structures never allocate and a pointer from the hash map is directly usable.
- Every book keeps **two Fenwick trees per side**: visible depth (FOK and market-buy margin; a
  FOK cannot see hidden iceberg size, which is conservative) and total depth (auctions; so the
  book is guaranteed uncrossed after the uncross).
- The RB tree, Fenwick tree and stop heaps call a `Trace` hook on every rotation, recolour, index
  touched and swap. With `NoTrace` it compiles away (`if constexpr`); with `RecordingTrace` the
  inspector can animate the exact steps of a real operation.

## 4. Verification methodology and invariants

The code was written by an AI agent, so the tests had to check behaviour against something
independent instead of trusting tests written alongside the code (spec section 8). Four layers:

1. **Oracle tests** (`tests/test_oracles*.cpp`): every hand-written structure runs at least
   1,000,000 random operations against an obviously correct version (a `std::set`, a sorted
   vector, a plain array, a linear scan; the standard containers are allowed in `tests/`), and
   its own `checkProperties()` / `check()` runs throughout. Example: the persistent segment tree
   is queried on random *old* versions and compared with replayed arrays, and the test checks
   that each update creates exactly log2(P)+1 nodes.
2. **Differential tests** (`tests/test_differential*.cpp`): `reference/reference_book.hpp` is a
   brute-force book on sorted vectors, written to be obviously correct rather than fast. A seeded
   generator (`engine/sim/order_stream.hpp`) produces limit, market, IOC, FOK, iceberg, stop,
   stop-limit, cancel, modify and occasional auctions; both books process the stream and every
   event is compared after **every** command, 1,000,000 events per run (plus 200,000-event runs
   that also compare the full books and check every invariant after every event, and 20 short
   dense runs). The test asserts minimum counts of every order type, refill, trigger, FOK reject
   and auction trade, so a generator change cannot silently drop coverage. The same tests run
   again with the skip-list and flat-array containers (`es_tests_skiplist`, `es_tests_flat`).
   Mutation checks were done by hand: breaking iceberg re-queueing or the auction tie-break makes
   the differential fail within a few hundred / tens of thousands of events.
3. **Golden tests**: the worked examples of spec 5.1, 5.2 and 5.5 reproduced exactly on both
   books (the auction clears at 104), a stop cascade, iceberg refill, modify priority; and each
   scenario preset's event-log hash.
4. **Invariants** (`OrderBookT::checkInvariants`, `Exchange::checkInvariants`), in builds with
   `ES_INVARIANTS` (verify.sh builds with it on):
   - the book is never crossed outside an auction;
   - every Fenwick tree equals a fresh O(P) rebuild from the resting orders;
   - hash-map size = resting orders + pending stops, and every entry points at the live order;
   - inside each level, sequence numbers strictly increase (price-time priority);
   - RB properties: root black, no red-red, equal black height, BST order, parent links, cached
     min/max;
   - level totals = sum of visible quantity; no pool leaks; stop heap property and stored indices;
   - exchange level: total cash and shares conserved, reservations = open orders, no negative or
     short positions (checked after every command in a 40k-command run and every 500 commands in
     a 400k-command run with auctions and halts);
   - determinism: same seed, same log hash; a saved session replays to a byte-identical log.

Other checks: the SPSC ring is stress-tested across two real threads (20M items, and 2M 56-byte
commands); the threaded gateway produces the same log as the single-threaded exchange; a UBSan
(trap mode) + `_GLIBCXX_ASSERTIONS` build of the whole suite passes; time travel equals the
replayed book at 1,000 random past positions. In total 73 test cases plus the three variant
builds, all run by `./verify.sh`.

## 5. Benchmarks

### Methodology

- Native Release build (MinGW-w64 g++ 16.1, `-O3`), Intel Core Ultra 7 255H, Windows 11. The
  harness pins itself to the performance cores (the CPU is hybrid) and runs at high priority.
- Four workloads from spec 9, each pre-generated once against an RB-tree book so that every
  structure gets the same input and every cancel targets a live order (`bench/bench.cpp`):
  - **uniform** (4M messages): limit orders around a drifting mid, about 1 in 4 marketable;
    cancels (37% of messages) hold the book near 5,000 orders on ~90 levels;
  - **cancel-heavy** (2M): 80% cancels of random live orders, starting from 1.2M resting orders;
  - **bursty** (3M): 2,000 quiet passive messages, then 3 market orders sweeping 30-60% of a side;
  - **wide book** (3M): prices over 20,000 ticks per side, ~9,000 levels per side, 1-2 orders
    each, so most adds and cancels create or delete a level.
- Each (workload, structure) pair runs 3 times on a fresh book; we report the median.
  Per-message latency uses `rdtsc` around each call (calibrated against `steady_clock`, whose
  resolution on Windows is only 100 ns); the timer pair costs ~9 ns and is included. Throughput
  comes from a separate untimed pass. Between two full runs, numbers moved by up to ~15%.
- Pool comparison: a second build with `ES_NO_POOL` (object pool replaced by new/delete).
  FOK comparison: 1M availability checks on the final uniform and wide books, half small orders,
  half fat-finger orders that can never fill.
- Reproduce with `bash bench/run.sh` (~80 s). Raw numbers: `bench/results.json`; plots:
  `bench/plots/*.svg`.

### Results

| Workload | Structure | p50 ns | p99 ns | p99.9 ns | M msgs/s |
|---|---|---|---|---|---|
| uniform | rb_tree | 67 | 208 | 430 | 14.57 |
| uniform | skip_list | 77 | 258 | 539 | 12.65 |
| uniform | flat_array | 60 | 232 | 493 | 15.56 |
| cancel_heavy | rb_tree | 397 | 1,409 | 3,360 | 2.49 |
| cancel_heavy | skip_list | 397 | 1,335 | 3,318 | 2.40 |
| cancel_heavy | flat_array | 408 | 1,473 | 3,494 | 2.42 |
| bursty | rb_tree | 52 | 238 | 2,521 | 17.04 |
| bursty | skip_list | 66 | 307 | 3,002 | 12.81 |
| bursty | flat_array | 42 | 219 | 2,173 | 22.29 |
| wide_book | rb_tree | 322 | 1,481 | 3,355 | 2.95 |
| wide_book | skip_list | 469 | 2,078 | 4,824 | 1.98 |
| wide_book | flat_array | 168 | 906 | 2,117 | 6.21 |
| pool_uniform | object_pool | 67 | 208 | 430 | 14.57 |
| pool_uniform | new_delete | 90 | 260 | 426 | 10.93 |
| pool_cancel_heavy | object_pool | 397 | 1,409 | 3,360 | 2.49 |
| pool_cancel_heavy | new_delete | 507 | 1,944 | 5,451 | 1.67 |
| fok_narrow | fenwick | 17 | 26 | 33 | 138.55 (M queries/s) |
| fok_narrow | level_walk | 17 | 67 | 88 | 63.24 (M queries/s) |
| fok_wide | fenwick | 17 | 29 | 163 | 117.82 (M queries/s) |
| fok_wide | level_walk | 66 | 4,141 | 8,014 | 1.17 (M queries/s) |

The pool rows reuse the RB-tree rows of the main build for "object_pool"; "new_delete" is the
`ES_NO_POOL` build run right after it.

### Analysis

- **Level containers, narrow books (uniform).** All three within ~20% (flat 15.6, RB 14.6,
  skip list 12.7 M msgs/s). With ~90 levels everything is in cache, and most of a message's time
  is spent in code all three share (hash map, FIFO list, four Fenwick updates, matching).
  log2(90) < 7 cached comparisons is not worth optimising away.
- **Cancel-heavy.** Identical for all three (2.4-2.5 M msgs/s): a cancel never touches the level
  structure unless the level empties, which almost never happens with ~12,000 orders per level.
  The absolute cost (~400 ns p50) is memory latency: 1.2M orders (~106 MB) plus a 32 MB hash
  table do not fit in cache, so cancelling a random old order misses on the hash slot, the
  order and its two list neighbours. Real market-maker cancels target recent, cache-hot orders;
  this workload is the worst case for the O(1) cancel.
- **Bursty.** Flat array 22.3 vs RB 17.0 vs skip list 12.8. The sweeps erase dozens of levels in a
  row from the best end: the flat array clears a bit and finds the next level with one
  count-trailing-zeros instruction; the tree rebalances on every erase. The sweeps are in the
  p99.9 (2.2-3.0 us).
- **Wide book: theory vs cache.** Flat array 6.2, RB tree 3.0, skip list 2.0 M msgs/s (p50 168 vs
  322 vs 469 ns). The RB tree and skip list are both O(log L), ~14 steps for 9,000 levels, but each
  step is a dependent pointer load that misses L1 once the tree is bigger than the cache. The skip
  list is worse still: ~180-byte nodes and forward pointers spread over several levels. The flat
  array has worse theory (O(P) memory: 512 KB of slots for 65,536 ticks) but finds a level with one
  array read. This matches the spec's expectation that cache behaviour beats asymptotics on
  bounded-price books.
- **Object pool.** +33% throughput on uniform (p50 67 vs 90 ns) and +49% on cancel-heavy (p99.9
  3.4 vs 5.5 us). The pool's LIFO free list hands back a cache-warm slot in two pointer moves; the
  general allocator picks size classes and scatters 1.2M orders over the heap. On uniform the
  p99.9 is the same within noise (430 vs 426 ns).
- **Fenwick FOK vs walking levels.** On a narrow book they tie at the median (both at the ~17 ns
  measurement floor); on the wide book a fat-finger order makes the walk visit ~900 levels (p99
  4.1 us) while the Fenwick check is at most 16 array reads (p99 29 ns): about 100x faster in
  throughput. That is the reason for the design: rejection time must not depend on book depth.
- **Cache misses were not measured.** `perf stat` is Linux-only and this machine runs Windows, so
  the cache explanations above are reasoning from data sizes and access patterns. Running the
  harness under `perf stat -e cache-misses,L1-dcache-load-misses` on Linux would confirm them.

Default choice: the RB tree stays the default container because it does not depend on prices
being small bounded integers and it is what the inspector visualises; the flat array is the
"know your data" optimisation, proven equivalent by the same differential tests and golden hashes.

## 6. Limitations and future work

- **No short selling.** Sells need shares in the account (spec Tier 2). Adding it needs a margin
  requirement on short positions and a borrow model.
- **ThreadSanitizer not run.** TSan is not available with MinGW-w64 on Windows. The SPSC ring
  passed two-thread stress tests as a normal native build only; gate 4 asks for TSan, so this
  must be run on Linux (`cmake -DES_TSAN=ON`, commands in `docs/PROGRESS.md`).
- **No hardware counter data** for the benchmarks (no `perf` on Windows), see section 5.
- **Single-threaded matching.** All symbols are matched on one thread. Books are independent, so
  matching each symbol on its own thread (one SPSC ring each) is the natural next step.
- **No network protocol.** Orders come from bots and the UI in-process. A FIX-like or binary
  order-entry protocol over TCP/WebSocket would make it a real venue simulator.
- **Simplifications documented in PROGRESS.md:** no self-trade prevention; FOK ignores hidden
  iceberg size (conservative); auction tie-break after imbalance is the lowest price (real venues
  use a reference price); one simulation step can be several commands (a market maker's wake).
- **Time-travel memory guard** falls back to replaying the command log, O(commands) per query
  for very old positions; periodic checkpoints would bound it.
- **Benchmarks are from one laptop**, with run-to-run variation up to ~15%; absolute numbers on
  other machines will differ.
- **UI status:** at the time of this draft the web UI (phase 8) and `./demo.sh` are still being
  built, and the screenshots in `docs/screens/` do not exist yet.

## 7. Declaration: use of an AI coding agent

The code, tests, benchmarks and these documents were produced with an AI coding agent working
from the project specification (`SPEC.pdf`), phase by phase, with each phase gated by
`./verify.sh`. The team's job was to specify, review, run and understand it. Spec section 10 asks
teams to **check their course's rules on AI-generated code and how it must be declared**; do that
before submitting, and adjust this section to the required wording.

The verification strategy in section 4 exists because of this: differential tests against an
independent reference, oracle tests and invariants check behaviour without trusting tests written
by the same agent. To own the code for the viva, each team member should take 3-4 structures,
learn their walkthroughs in `docs/structures/`, trace one worked example by hand, and make one
small change in their area and get `./verify.sh` green again (spec section 10).
