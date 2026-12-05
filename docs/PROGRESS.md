# PROGRESS

Build log against SPEC.pdf section 7. A gate is green only when `./verify.sh` passes with it included.

## Gate status

| Gate | Scope | Status |
|------|-------|--------|
| 0 | Scaffold: CMake, in-repo test framework, verify.sh with container ban, Vite shell | green |
| 1 | Event format, brute-force reference book, seeded RNG + order-stream generator; golden 5.1/5.2/5.5 on the reference | green |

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
