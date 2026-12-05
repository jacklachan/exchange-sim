# exchange-sim

A deterministic stock exchange simulator written in C++20, built as a data-structures lab
project. Six stocks, price-time priority matching, every common order type (limit, market, IOC,
FOK, iceberg, stop, stop-limit), call auctions, circuit breakers, margin checks, five kinds of
trading bots, time travel over the order book, and a browser UI with a live data-structure
inspector. Every core structure is written by hand (the standard containers `std::map`,
`std::set`, `std::unordered_map`, `std::priority_queue`, `std::list`, `std::deque` are banned
under `engine/`, and `verify.sh` checks that).

The specification is `SPEC.pdf`; the build log and every design decision is `docs/PROGRESS.md`.

## Screenshots

Screenshots at 1366x768 and 1920x1080 go in `docs/screens/` (saved automatically by the phase-8
browser test). *Placeholder: not generated yet, the UI is still being built.*

## Build and test

Needs CMake >= 3.20, a C++20 compiler (tested with MinGW-w64 g++ 16 on Windows; GCC/Clang on
Linux should work), Ninja (optional), Node.js for the web app, and Python 3 for the benchmark
plots.

    ./verify.sh            # builds everything (Release, invariants on) and runs every gate check
    SKIP_WEB=1 ./verify.sh # same, without the npm build

`verify.sh` runs: the container/clock/thread bans under `engine/`, the full test suite
(`es_tests`), the three engine variants (skip-list levels, flat-array levels, tracing on), a
1/1000-size smoke run of the benchmark harness, and the web build.

## Run the demo

    ./demo.sh

Builds the web app and serves it locally, offline (spec 6.5). *Not implemented yet: it lands with
phase 8/10.* The presenter script with the real keys is `docs/demo-script.md`.

## Repository layout

    engine/ds/       the hand-written data structures (one header each)
    engine/book/     order book and matching (order_book.hpp), shared types (order_types.hpp)
    engine/market/   exchange facade, gateway checks, accounts/margin, circuit breaker,
                     event log, replay, SPSC threaded gateway
    engine/sim/      seeded RNG, simulated clock, order-stream generator, bots, scenario presets,
                     Simulation facade (for the WASM/UI layer), time travel
    reference/       brute-force reference book (sorted vectors, obviously correct)
    tests/           in-repo test framework; unit, oracle, golden, differential, scenario tests
    bench/           benchmark harness, results.json, plots/, run.sh
    web/             React + TypeScript UI (Vite)
    docs/            PROGRESS.md, report.md, demo-script.md, structures/*.md, screens/

## Data structures

| Structure | File | Used for | Walkthrough |
|-----------|------|----------|-------------|
| Red-black tree | `engine/ds/rb_tree.hpp` | price levels per book side, O(1) best price | [rb_tree.md](docs/structures/rb_tree.md) |
| Intrusive doubly linked list | `engine/ds/intrusive_list.hpp` | FIFO queue at each price, O(1) cancel | [intrusive_list.md](docs/structures/intrusive_list.md) |
| Open-addressing hash map | `engine/ds/hash_map.hpp` | order id -> order | [hash_map.md](docs/structures/hash_map.md) |
| Object pool | `engine/ds/object_pool.hpp` | no malloc on the hot path | [object_pool.md](docs/structures/object_pool.md) |
| Fenwick tree | `engine/ds/fenwick.hpp` | depth per tick: FOK check, auction, sweep price | [fenwick.md](docs/structures/fenwick.md) |
| Binary heaps (stops) | `engine/ds/heap.hpp` | buy-stop min-heap, sell-stop max-heap | [heap.md](docs/structures/heap.md) |
| Indexed priority queue | `engine/ds/indexed_heap.hpp` | top movers, bot scheduler | [indexed_heap.md](docs/structures/indexed_heap.md) |
| SPSC ring buffer | `engine/ds/ring_buffer.hpp` | gateway thread -> matching thread | [ring_buffer.md](docs/structures/ring_buffer.md) |
| Monotonic deque | `engine/ds/monotonic_deque.hpp` | circuit-breaker window min/max | [monotonic_deque.md](docs/structures/monotonic_deque.md) |
| Segment tree | `engine/ds/segment_tree.hpp` | candle range queries (chart) | [segment_tree.md](docs/structures/segment_tree.md) |
| Persistent segment tree | `engine/ds/persistent_segtree.hpp` | time travel over book depth | [persistent_segtree.md](docs/structures/persistent_segtree.md) |
| Order-statistic tree | `engine/ds/order_stat_tree.hpp` | leaderboard rank | [order_stat_tree.md](docs/structures/order_stat_tree.md) |
| Skip list | `engine/ds/skip_list.hpp` | benchmark alternative for price levels | [skip_list.md](docs/structures/skip_list.md) |
| Flat array + bitset | `engine/ds/flat_levels.hpp` | benchmark alternative for price levels | [flat_levels.md](docs/structures/flat_levels.md) |

## Determinism and golden hashes

The engine uses integer prices (ticks), one seeded generator (`engine/sim/rng.hpp`,
xoshiro256**), a simulated clock, and no wall clock or unordered iteration anywhere that affects
output. So the same scenario always produces a byte-identical event log. The test suite checks an
FNV-1a hash of each preset's event log:

| Scenario | Seed | Checked after | Golden hash |
|----------|------|---------------|-------------|
| 1 Opening bell | 101 | 45 s | `0x6072e99e2848aa51` |
| 2 Normal day | 202 | 60 s | `0xaaea8b33b1f95b13` |
| 3 Flash crash | 303 | 120 s | `0xa5deefc023d92898` |
| 4 Fat finger | 404 | 25 s | `0x5b351eb0531d3a98` |
| 5 Cancel storm | 505 | 3 s | `0xc4df64c0438c5aaf` |
| 6 Free play | 606 | 30 s | `0xe7485e6088903108` |

The hashes are identical with the RB tree, skip list and flat array level containers, with
tracing on, and at -O0. Replaying a saved command log reproduces the same bytes.

## Benchmarks

`bash bench/run.sh` (about 80 s of benchmarking) writes `bench/results.json` (copied to
`web/public/bench/results.json` for the UI) and `bench/plots/*.svg`. Throughput in million
messages per second on an Intel Core Ultra 7 255H, Windows 11, g++ 16.1 -O3 (median of 3 runs):

| Workload | RB tree | Skip list | Flat array |
|----------|---------|-----------|------------|
| uniform (4M msgs, ~90 levels) | 14.6 | 12.7 | 15.6 |
| cancel-heavy (2M msgs, 80% cancels) | 2.49 | 2.40 | 2.42 |
| bursty (3M msgs, multi-level sweeps) | 17.0 | 12.8 | 22.3 |
| wide book (3M msgs, ~9,000 levels/side) | 2.95 | 1.98 | 6.21 |

- Object pool vs new/delete: +33% throughput (uniform), +49% (cancel-heavy).
- FOK check, wide book: Fenwick 118 M queries/s (p99 29 ns) vs walking the levels 1.2 M/s
  (p99 4.1 us).

Each result has a one-paragraph explanation in `bench/results.json` (`notes`) and in
`docs/report.md`. Hardware cache counters were not measured (no `perf stat` on Windows).

## Credits and AI use

The code was written with an AI coding agent working from `SPEC.pdf`, gate by gate, with the
differential tests, oracles and invariants as the safety net. See `docs/report.md` for the
declaration; check your course's rules on how AI-generated code must be declared.
