# PROGRESS

Build log against SPEC.pdf section 7. A gate is green only when `./verify.sh` passes with it included.

## Gate status

| Gate | Scope | Status |
|------|-------|--------|
| 0 | Scaffold: CMake, in-repo test framework, verify.sh with container ban, Vite shell | green |
| 1 | Event format, brute-force reference book, seeded RNG + order-stream generator; golden 5.1/5.2/5.5 on the reference | green |
| 2 | RB tree, intrusive list, hash map, object pool; limit/market/cancel/modify; 1M differential | green |
| 3 | Fenwick depth, IOC/FOK, iceberg, stops; all-type differential; stop-cascade golden | green |
| 4 | Multi-symbol exchange, gateway, SPSC ring, margin, event log + replay | green (TSan not run, see below) |
| 5 | Call auctions + circuit breakers | green |
| 6 | Segment tree, indexed heap, order-statistic tree, persistent segment tree, skip list, flat levels; time travel; trace recording | green |
| 7 | Five bots, six scenario presets with golden hashes + feature checks; `Simulation` facade | green |
| 8 | WebAssembly build, UI, inspector, presenter controls | in progress (separate agent) |
| 9 | Native benchmarks -> `bench/results.json` (+ `web/public/bench/results.json`), plots in `bench/plots/` | green (results + plots generated; benchmark *view* belongs to the phase-8 UI) |
| 10 (docs part) | `docs/structures/*.md` for all 14 structures, `docs/report.md`, `docs/demo-script.md`, `README.md` | written; `./demo.sh` gate still open (needs phase 8) |

## Deviations and decisions

- **Test framework is written in-repo** (`tests/framework/test.hpp`, ~100 lines: `TEST_CASE`,
  `CHECK`/`REQUIRE`/`CHECK_EQ`, runner with counts and per-test timings) instead of vendoring
  doctest/Catch2, so the build needs no downloads.
- **verify.sh ban list** covers the containers named in the spec plus `std::list`, `std::deque`,
  `std::unordered_set`, `std::multiset/multimap` and the headers `<map> <set> <unordered_*> <list>
  <deque> <queue> <random>`. It also rejects wall-clock / unseeded randomness in `engine/` and
  `<thread>` anywhere in `engine/` except `engine/market/threaded_gateway.hpp` (keeps the
  matching core WASM-compilable).
- **Web shell** is hand-written (package.json, vite.config.ts, tsconfig.json, index.html,
  src/main.tsx): React 19 + TypeScript + Vite 7. `SKIP_WEB=1 ./verify.sh` skips the npm step.

## ThreadSanitizer (gate 4) - NOT RUN on this machine

The gate asks for the two-thread ring-buffer stress test to pass under ThreadSanitizer. TSan is
not available with MinGW-w64 GCC on Windows, so here the stress tests (20M `uint64` items and
2M 56-byte `Command` payloads through a real producer/consumer thread pair, checking order,
count and payload integrity; plus the ThreadedGateway log-equality test) run as normal
native tests only. **Run this on Linux before calling gate 4 fully green:**

    cmake -S . -B build/tsan -DCMAKE_BUILD_TYPE=RelWithDebInfo -DES_TSAN=ON
    cmake --build build/tsan -j && ./build/tsan/es_tests "SPSC ring" && ./build/tsan/es_tests "threaded gateway"

## Exchange layer decisions

- **Gateway order:** validation (`engine/market/gateway.hpp`: account, symbol, qty range, tick
  range, type/TIF/peak combinations, prices must be 0 where unused) -> market status (Closed:
  `MarketClosed`; Halted + market/IOC/FOK: `Halted`; Auction + market/IOC/FOK:
  `NotImmediateInAuction`) -> margin -> order id assigned -> book. Rejected requests get no id
  (log record has id 0).
- **Margin (no short selling):** buy limit / stop-limit reserve `qty x limit`. Market buy reserves
  `qty x buySweepPrice(qty)`: the first tick where *visible* ask depth reaches qty (Fenwick
  descent), or the highest ask if the book is too thin. All fills are provably at or below that
  price (hidden iceberg size only makes the sweep shallower), and the exchange asserts it on every
  trade. **Stop-market buys** reserve at trigger time (the price is unknown before); if buying
  power is short then, the triggered order is rejected with `InsufficientCash` (book callback
  `onTrigger`). Sells reserve shares. Reservations are released on fill (`qty x reserved price`),
  cancel, expiry and reject; a buy pays the trade price, so it can only get cheaper than reserved.
- **Modify** re-checks margin for the new price/qty and rejects without touching the order if it
  does not fit. Only the owner may cancel/modify (`NotOwner`).
- **Cash unit:** integer tick units (price ticks x shares). No floating point anywhere.
- **Event log record (56 bytes, `engine/market/event_log.hpp`):** `seq, timeNs, id, otherId (u64);
  account, symbol (u32); price (i32), qty (u32), aux (i32); kind, side, reason, type (u8)`.
  Trade: id = buy order, otherId = sell order, account = buyer, aux = seller. Accepted: aux = stop
  price, otherId = iceberg peak, type = orderType | tif<<4. Status: aux = new SymbolStatus.
  AccountOpened: id = cash, otherId = shares per symbol. Hash = FNV-1a 64 over the raw records.
- **Command log:** every public call is one 56-byte `Command`; `replay(Session)` re-applies them.
  Sessions save/load as a small binary file (`engine/market/replay.hpp`).
- **Invariant checking in the exchange:** `ExchangeConfig::invariantEvery = N` runs the full
  `checkInvariants()` (every book + cash/share conservation + reservations == open orders + no
  negative/short positions) after every N commands in `ES_INVARIANTS` builds and aborts with the
  invariant's name. Default 0 (off) so long bot runs stay fast; tests set it (1 for a 40k-command
  run, 500 for a 400k-command run with auctions and halts).

## Auction and circuit-breaker decisions (gate 5)

- **Sessions per symbol:** `Open`, `Auction` (pre-open or closing call auction), `Halted`,
  `Closed`. `beginAuction(sym)` works from Open or Closed; `endAuction(sym, closeAfter)` uncrosses
  and goes to Open (or Closed). Closed rejects new orders and modifies (`MarketClosed`); cancels
  still work and resting orders persist to the next session. `ExchangeConfig::startInAuction`
  puts every symbol in a pre-open auction at start.
- **Clearing price tie-breaks:** max volume -> min |imbalance| (spec) -> **lowest price**
  (spec does not say; real venues use a reference price; lowest is simple and deterministic).
- **Breaker:** per symbol, min/max of trade prices over the last 5 simulated minutes (window
  inclusive: a trade exactly 300 s old still counts) via two monotonic deques; trips when
  `(max - min) * 10000 > 500 * min`, i.e. strictly more than 5% of the window minimum (so 5.00%
  does not trip). Auction prints feed the window too.
- **What "halt" does:** the trade that crosses the limit still happens and the current command
  finishes matching (one command = one atomic event), but no further stops trigger (the book's
  `requestHalt()`); stops already popped in that batch go back into their heap. The symbol then
  enters `Halted` = call-auction collection for 60 simulated seconds: limit orders rest without
  matching, cancels/modifies work, market/IOC/FOK are rejected with `Halted`. The spec says
  "reject new matching", which this satisfies while letting the reopening auction collect
  interest. When `advanceTime` passes the halt end, the reopening auction uncrosses at exactly
  the halt-end timestamp, the symbol reopens, and pending stops are evaluated against the
  clearing price.
- **Breaker window resets at reopening**, otherwise the pre-halt prices would re-trip it on the
  first post-halt trade. Documented choice.
- **Auction implementation location:** clearing-price search (`indicativeUncross`, Fenwick
  suffix/prefix sums, O(K log P)) and execution live in `engine/book/order_book.hpp` because they
  need book internals; session control lives in `engine/market/exchange.cpp`. There is no
  separate `engine/market/auction.*` file.

## Extra checks run by hand (not in verify.sh)

- UBSan (trap mode) + `_GLIBCXX_ASSERTIONS` build of the whole test suite: all tests pass.
  `cmake -S . -B build/ubsan -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_CXX_FLAGS="-fsanitize=undefined -fsanitize-trap=all -D_GLIBCXX_ASSERTIONS"`
- Mutation checks: breaking iceberg re-queueing or the auction tie-break in the engine makes the
  differential test fail within a few hundred / tens of thousands of events.

## Seams left for later phases

- `Exchange` (`engine/market/exchange.hpp`) is the facade for bots, scenarios, WASM bindings and
  the UI: submit/cancel/modify/advanceTime/beginAuction/endAuction/apply, queries for books,
  accounts, status, breaker, the event log (+hash) and the command log.
- `OrderBookT<Levels, Trace>`: the price-level container is a template parameter (default
  `RbTree<RbLevel>`); a skip list / flat array must provide find/insert/erase/min/max/next/prev/
  size/checkProperties over a node type deriving from `PriceLevel`.
- `Trace` hook (`engine/ds/trace.hpp`, default `NoTrace`, compiled out with `if constexpr`):
  RB rotations/recolours, Fenwick indices touched and heap swaps already call it.
- Book events (`BookEvent`) carry everything a time-travel structure needs (price, qty, side per
  change); the exchange's `onEvent` is the single place to hook analytics into.

## Invariant checking strategy

`OrderBook::checkInvariants()` checks the section-8 book invariants in O(P + N): RB properties
(root black, no red-red, equal black height, BST order, parent links, cached min/max), not crossed
outside auctions, every level non-empty with `totalQty` = sum of visible qty, FIFO seq strictly
increasing, Fenwick trees equal to a fresh O(P) rebuild from the book (visible and total), stop
heap property + stored indices, hash-map size = resting + pending stops with every entry pointing
at the live order, and no pool leaks. Because a full check per event is O(P + N), the 1M-event
differential runs check the book every 1,000 events (events themselves are compared after
*every* command), and separate 200k-event runs check everything after *every* event.

**Note on commit history:** the OrderBook landed in the gate-2 commit already containing the
Fenwick, stop-heap, iceberg and auction code paths (one file); they were only gated (oracle tests
for Fenwick/heap, all-type differential) at gate 3, and the exchange-level auction/breaker at gate 5.

## Differential coverage

`engine/sim/order_stream.hpp` produces limit (incl. icebergs), market (incl. market-FOK), IOC,
FOK, stop, stop-limit, cancel, modify (keep-price and new-price) and occasional call auctions
(begin -> 20-400 commands -> uncross). Prices are half passive / half marketable around a slowly
drifting mid. Cancel/modify targets are drawn from recent restable ids, an older reservoir, and
ids that never existed, so the unknown-order path is covered too. The gate-3 test asserts
minimum counts for every order type, refills, triggers, FOK rejects, auction trades and
auction-mode rejects, so a generator change cannot silently drop coverage. Mutation sanity check
done by hand: breaking iceberg re-queueing or the auction tie-break makes the differential fail.

## Book semantics (implemented identically by `reference/` and `engine/book/`)

These resolve points the spec leaves open. The differential test enforces that both books agree.

- **Priority stamp (seq).** Each book has its own counter. A new seq is taken when an order
  arrives, when an iceberg refills, when a stop triggers, and when a modify loses priority. FIFO
  order inside a level is therefore always increasing seq (invariant checked).
- **Limit (GTC):** matches while it crosses, at the resting order's price; remainder rests.
- **Market:** matches up to its qty at any price; the remainder expires (`Done/Expired`). Never rests.
- **IOC:** limit that matches, remainder expires. **FOK:** checked first; if the visible quantity
  at acceptable prices (Fenwick prefix/suffix) is below qty it is `Rejected/FokUnfillable` with no
  trades; otherwise it fills completely. Market+FOK is allowed (no price limit).
- **Iceberg** (limit GTC with `peak` < qty): rests showing `min(peak, qty)`. When the visible slice
  is filled it refills with `min(peak, remaining)`, gets a new seq and moves to the back of its
  level (`Refill` event). An aggressor keeps matching against the refilled slice if it is still
  best. Fenwick depth and level totals only ever contain *visible* quantity, so a FOK cannot count
  hidden size (conservative: a FOK may be rejected even though hidden size could have filled it).
  When an iceberg is the aggressor it uses its full quantity.
- **Stops.** Buy stop triggers when last trade price >= stop; sell stop when last <= stop.
  Stop -> market order, stop-limit -> limit GTC at its limit price. After any trades, all
  qualifying stops are collected, sorted by seq and injected one by one; this repeats until none
  qualify (cascade). A stop whose condition is already true when it arrives (based on the last
  trade price) triggers immediately. Stops cannot be modified (`StopNotModifiable`); they can be
  cancelled. Stops never trigger during an auction.
- **Modify(id, price, qty)** where qty is the new *remaining* quantity (> 0):
  same price and qty <= current => reduced in place, keeps time priority (iceberg visible becomes
  `min(visible, qty)`); any price change or qty increase => loses priority: removed, new seq,
  re-entered like a new limit order (it can match if it now crosses).
- **Call auction:** while in auction mode, limit orders rest without matching (the book may be
  crossed); market/IOC/FOK are rejected (`NotImmediateInAuction`); cancel and modify work (no
  matching on re-entry). At uncross the price is chosen over all resting prices by: max executable
  volume, then min |demand - supply|, then the lowest price. Demand/supply count **total**
  quantity including hidden iceberg size; this guarantees the book is uncrossed afterwards.
  Execution walks best bid vs best ask in priority order at the single clearing price (icebergs
  refill as usual). Trades in an auction have aggressor side `None`. Then stops are run.
- **Events per order** are emitted in this order: trade, then the passive order's `Done/Filled` or
  `Refill`, ...; finally the aggressor's `Done/Filled`, `Done/Expired` or `Rested`.
- **No self-trade prevention** (an account may trade with itself; cash/shares net to zero).

## Gate 6: analytics structures, time travel, alternative level containers

New files: `engine/ds/{segment_tree, indexed_heap, order_stat_tree, persistent_segtree, skip_list,
flat_levels}.hpp`, `engine/sim/time_travel.hpp`. Tests: `tests/test_oracles_phase6.cpp` (1M random
ops per structure against a brute-force version), `tests/test_time_travel.cpp`.

- **Segment tree** (`SegmentTree<Candle>`): iterative bottom-up, grows by doubling. The candle
  merge is associative but not commutative (open from the left part, close from the right), so the
  query keeps separate left/right accumulators. Buckets with no trades are the identity element.
- **Indexed heap**: binary heap + `pos[item]`, key update O(log n). Ties break on the smaller item
  id (deterministic). `topK(k)` walks the heap best-first without modifying it (O(k^2), k small).
- **Order-statistic tree**: separate index-based RB tree (node = id + 1, nil = 0) with subtree
  sizes, keyed by (score desc, id asc). Not a reuse of `rb_tree.hpp`, which is intrusive and keyed
  by `priceTicks`; the case analysis is the same CLRS code.
- **Persistent segment tree**: node 0 is the shared all-zero tree; an update copies exactly
  log2(P)+1 nodes (the oracle checks the count). `levels()` skips zero subtrees, so listing the best
  k levels is O(k log P). Assumes non-negative values (depths).
- **Time travel** (`TimeTravel`, an `Exchange` `DepthObserver`). The book now reports every change
  of *visible* depth through `BookListener::onDepth` (one funnel, `addVisible`), the exchange
  stamps it with `log().size()` (= the event that describes the change, or the event right after a
  fill's Trade) and the store path-copies a new version. Per symbol a sorted array of
  `(seq, bidRoot, askRoot)`; changes with the same stamp share one version.
  *Deviation:* the spec's "array seq -> root" is a per-symbol array searched by binary search
  (O(log V)) rather than one slot per global seq (6x less memory, the log is shared by 6 books).
  *Gate test:* positions are command boundaries (seq = last event of a command), because replay
  can only stop between commands. 1,000 random boundaries over a 150k-step random session with
  auctions and halts: every level of both sides of all 3 books equals the replayed book.
  *Memory guard:* past `nodeBudget` nodes (default 4M = 64 MB) history is cut: each symbol
  restarts from one version with its current depth and `oldestSeq()` moves forward; earlier
  positions return false and the `Simulation` answers them by replaying the command log. Tested
  with a small budget (exact after the cut, refuses before it).
- **Skip list / flat array + bitset** price levels implement the same seam as `RbTree`
  (`find/insert/erase/min/max/next/prev/size/height/checkProperties`). Node types `SkipLevel`,
  `FlatLevel` sit next to `RbLevel` in `order_book.hpp`. The skip list's coin flips use a private
  fixed-seed `Rng` (shape never affects output). The flat array grows on demand, so it needs no
  constructor argument. `DefaultLevels` is chosen by `ES_LEVELS_SKIPLIST` / `ES_LEVELS_FLAT`;
  CMake builds `es_tests_skiplist` and `es_tests_flat` (the three differential test cases, 1M +
  200k + 20x20k events against the reference; since gate 7 also the scenario golden hashes) and
  verify.sh runs both.
- **Trace recording**: `RecordingTrace` (in `trace.hpp`) appends 12-byte `TraceRecord {op,
  structure, symbol, a, b}` to the global `gTraceSink` while it is non-null. RB rotations and
  recolours (also the two recolours CLRS writes directly: the spliced successor taking z's colour
  and the final `x->red = false`), Fenwick indices touched (add, prefix, lowerBound descent) and
  stop-heap swaps are recorded. The book tags each structure with its symbol and role
  (`setTraceSymbol`, called by the Exchange). `ES_TRACE` makes the Exchange's default book traced
  (for the inspector build); default builds use `NoTrace` and compile every hook away. A test
  checks the records of a known insert sequence / FOK / stop push and that tracing never changes
  the book's events.
- Mutation checks done by hand: removing a size fix in the order-statistic rotation, or folding
  versions with neighbouring stamps in time travel, makes the respective gate test fail.

## Gate 7: bots, scenario presets, Simulation facade

New files: `engine/sim/bots.hpp`, `engine/sim/scenarios.cpp`, `engine/sim/simulation.{hpp,cpp}`;
test `tests/test_scenarios.cpp`.

- **Bots** (spec 5.9), one account each, submitting through `Exchange::submit/cancel` (same
  validation, margin and command log as the human) with the Simulation's single seeded `Rng`.
  Integer arithmetic only (no floats, no libm), so native and WASM produce the same bytes.
  - Market maker: `levels` quotes per side around fair = last pulled 1/4 towards the reference
    price, skewed against inventory (1 tick per 400 shares, max 10), cancels and replaces every
    quote every ~100 ms. `quoteWar` mode: overbid/undercut the rival's best by a tick until the
    spread is tight, then back off (cancel storm).
  - Noise trader: Poisson arrivals approximated by 1 ms Bernoulli trials (geometric gaps, ~5/s),
    random side/size, 20% market orders, limits within ~0.7% of an anchored price; keeps at most 8
    resting orders (cancels the oldest).
  - Momentum: 5- vs 20-sample moving-average crossover on 0.5 s samples; buys at market on an
    up-cross and parks a sell stop 1.5% under; sells on a down-cross.
  - Mean reversion: EMA (fixed point, alpha 1/16); a limit order towards it when the price is >1%
    away; one working order.
  - Whale: every 40-90 s, a 4,000-12,000 share iceberg (peak 300) 0.6% through the market on a
    random symbol.
  - *Tuning decision:* noise and market-maker prices are pulled towards each symbol's reference
    price and noise offsets scale with price. Without that the prices random-walk and the 5%
    breaker fired every few simulated minutes in "Normal day" (now: no halt in 15 simulated min).
- **Scheduler / step granularity.** Bots sit in an `IndexedHeap` keyed by next wake time (ties: bot
  index); scripted injections run before a bot due at the same instant. *Deviation:* `step()` is
  one scheduled action (one bot wake or one injection), which can be several commands (a market
  maker's wake = 6 cancels + 6 submits). Making a step exactly one command would need bots to
  submit asynchronously and receive order ids later; the inspector can still step a single human
  order. Every action is preceded by an `AdvanceTime` command, so the command log alone replays
  the run (tested: replay is byte-identical, and stepping == running).
- **Scenarios** (`makeScenario(id)`, each = seed + config + setup with scripted injections; account
  0 is always the human "You", 2,000,000 tick-units of cash):
  1. Opening bell (seed 101): `startInAuction`, all bots, `endAuction` on every symbol at 30 s.
  2. Normal day (202): 6 stocks x (MM, 3 noise, momentum, mean reversion) + a roaming whale.
  3. Flash crash (303): normal day + on ACME a 10-100 tick resting ladder at 0 s, 14 sell stops
     1.2-5.1% down at 15 s, at 20 s a 30,000-share iceberg (peak 500) sell 1.5% down. It sweeps,
     stops cascade (4 trigger in 2 rounds), the breaker halts ACME at 20 s; at 50 s "bargain
     hunters" bid 4-7.5% down (absorbs the stops still pending at reopening; without them the
     reopening re-crashed and re-halted at once); reopening auction at 80 s; the price recovers
     to the whale's level and the iceberg refills.
  4. Fat finger (404): at 10 s a 900,000-share FOK buy (rejected `FokUnfillable` by the Fenwick
     check, no trades, no reservation left); at 15 s the human's 5,000 x ~1000 limit buy
     (rejected `InsufficientCash`).
  5. Cancel storm (505): two quote-war market makers on ACME waking every ~50 us (+ light
     background): ~80,000 cancels per simulated second.
  6. Free play (606): normal day; the human starts with 10,000,000 cash and 1,000 shares/symbol.
- **Golden hashes** (event-log FNV-1a after `goldenNs`): 1 `0x6072e99e2848aa51` (45 s),
  2 `0xaaea8b33b1f95b13` (60 s), 3 `0xa5deefc023d92898` (120 s), 4 `0x5b351eb0531d3a98` (25 s),
  5 `0xc4df64c0438c5aaf` (3 s), 6 `0xe7485e6088903108` (30 s). Checked by hand to be identical at
  -O0, with skip-list levels, flat levels and `ES_TRACE` (and by verify.sh for the three variants).
- **Feature checks** per preset: every symbol's opening uncross at exactly 30 s with volume and no
  trade before it; trades on all 6 symbols, all 5 bot kinds active, no halt, movers/leaderboard/
  candles populated and range query == linear merge; halt in [20 s, 21 s), >= 3 stops triggered
  between the whale and the halt, whale iceberg refills, reopening uncross at exactly halt + 60 s,
  trading after it; both fat-finger rejects with their reasons; >= 20,000 ACME cancels in each of
  the 3 simulated seconds; human balance, a human fill, human orders outlined on the ladder.

### Simulation facade (for the WASM / UI phase)

`engine/sim/simulation.hpp`. Plain C++20, no threads/files/clocks, so it compiles with
Emscripten. Control: `load(id)`, `step()`, `run(simNs)`, `nextActionNs()`, `setTracing(bool)`,
`lastTrace()`. Human: `placeHumanOrder(OrderRequest)`, `cancelHumanOrder(id)`, `humanAccount()`.
Snapshots (all return copies): `book(sym, levels)`, `recentTrades(n, sym)`, `candles(sym, from,
count)`, `rangeQuery(sym, fromBucket, toBucket)`, `movers(n)`, `leaderboard(n)`, `humanRank()`,
`status(sym)`, `auction(sym, maxPoints)`, `depthAt(sym, seq, levels)`, `seqAtTime(ns)`, `stats()`,
plus `exchange()`, `accounts()`, `bots()`, `symbols()`, `scenarioName()`.

- Candles: 5 simulated-second buckets by default (`setCandleNs`, applies on the next load), one
  `SegmentTree<Candle>` per symbol; `Candle.flags` marks halted buckets (filled in when the halt
  ends) and buckets containing auction prints.
- Movers: indexed max-heap on |change in bps| vs the reference price, updated per trade.
- Leaderboard: order-statistic tree on P&L = mark-to-market equity - equity at the reference
  prices; refreshed for all accounts after every action that traded (O(A log A), A ~ 40).
- Time travel: `depthAt` answers from the persistent trees; positions older than the retained
  history (memory guard) are rebuilt by replaying the command log (`fromReplay = true`).
- Engine stats: counts, resting/stop orders, tree heights, time-travel size. Messages/s and
  latency percentiles are left to the UI layer (they need a wall clock, which the engine must not read).
- Tracing: with an `ES_TRACE` build, `setTracing(true)` records the `TraceRecord`s of each step /
  human order into `lastTrace()` (cleared per action). Without `ES_TRACE` it stays empty.

### Not done / left open

- The memory guard's replay fallback is O(commands) per query (fine for a slider drag every few
  hundred ms on demo-length runs; checkpoints would bound it).

## Gate 9: benchmarks

New files: `bench/bench.cpp` (harness), `bench/CMakeLists.txt` (targets `es_bench` and
`es_bench_nopool`), `bench/run.sh` (build + run + merge, ~80 s of benchmarking),
`bench/make_results.py` (merges the raw JSON with `bench/notes.json`, writes
`bench/results.json` and `web/public/bench/results.json`, draws `bench/plots/*.svg`; standard
library only), `bench/notes.json` (one honest paragraph per workload/comparison).

- **Workloads** (spec 9): uniform 4M, cancel-heavy 2M (80% cancels, from a 1.2M-order prefill
  that drains), bursty 3M (quiet phases + multi-level market sweeps), wide book 3M (~9,000
  levels per side). Each stream is generated once against an RB-tree book so every cancel
  targets a live order, then replayed identically into each container. Prefill is untimed.
- **Comparisons:** RB tree vs skip list vs flat array (one binary: the container is a template
  parameter, no macro needed); object pool vs new/delete (new compile switch `ES_NO_POOL` in
  `engine/ds/object_pool.hpp`, used only by `es_bench_nopool`); Fenwick FOK check vs walking the
  levels (on the final uniform and wide books).
- **Measurement:** rdtsc around every message (calibrated against `steady_clock`, which has only
  100 ns resolution on Windows; the timer pair costs ~9 ns and is included), throughput from a
  separate untimed pass, median of 3 rounds, pinned to the P-cores of the hybrid CPU at high
  priority. Clocks are read only in `bench/`, never in `engine/`.
- **perf stat is not available on Windows**, so cache misses were not counted; the notes explain
  cache effects qualitatively and say so.
- **Results** (Core Ultra 7 255H, g++ 16.1 -O3, M msgs/s RB / skip / flat): uniform 14.6 / 12.7 /
  15.6; cancel-heavy 2.49 / 2.40 / 2.42; bursty 17.0 / 12.8 / 22.3; wide book 2.95 / 1.98 / 6.21.
  Pool +33% (uniform), +49% (cancel-heavy). FOK on the wide book: Fenwick p99 29 ns vs level walk
  p99 4.1 us. Full table and analysis: `docs/report.md` section 5. Run-to-run variation between
  two full runs was up to ~15%.
- verify.sh now builds the bench targets (they are part of the CMake project) and runs a
  1/1000-size `--smoke` pass of both binaries; it does not run the full benchmark.
- **Open:** the benchmark view in the UI (spec 6.1/6.6) is part of the phase-8 web work; it reads
  `web/public/bench/results.json`.
