# Indexed priority queue (top movers, bot scheduler)

File: `engine/ds/indexed_heap.hpp` (class `IndexedHeap<Key, Before>`). Used in
`engine/sim/simulation.cpp` for **top movers** (max-heap on |% change| per symbol) and for the
**bot scheduler** (min-heap on next wake-up time per bot).

## What it does

A binary heap over a fixed set of items 0..n-1 (symbols, bots) where an item's key **changes**:

- `set(item, key)`: insert the item, or change its key if it is already there;
- `top()` / `pop()`: the best item;
- `remove(item)`;
- `topK(k)`: the k best items in order, without modifying the heap (the movers list).

## Why this structure

A symbol's % change moves on every trade. With a plain heap you cannot find "the node for ACME"
without scanning the array (O(n)). The indexed heap keeps a second array `pos_[item]` = where the
item currently sits in the heap, so "ACME's key changed" is: jump to `pos_[ACME]`, change the
key, sift up or down: O(log n). The same structure schedules the bots: each bot's key is its next
wake time, the scheduler pops the earliest, runs it, and `set`s its new wake time.

## Complexity

| Operation | Cost |
|-----------|------|
| `top`, `contains`, `key` | O(1) |
| `set` (insert or change key) | O(log n) |
| `pop`, `remove` | O(log n) |
| `topK(k)` | O(k^2) (linear frontier scan; k <= ~20 in the UI) |
| memory | 3 arrays of n entries (heap, pos, key) |

## Implementation notes

- `heap_[k]` = item at heap position k; `pos_[item]` = its position or -1. `swapAt` always
  updates both, so `pos_[heap_[k]] == k` holds at all times (`check()` verifies it).
- Ties are broken by the smaller item id (`above()`), so the order never depends on insertion
  history: important for determinism (two bots due at the same nanosecond always run in the same
  order).
- `set` calls `siftUp` then `siftDown`; only one of them moves anything.
- `topK` walks the heap best-first: the next best item is always a child of an item already
  taken, so it keeps a small frontier of candidate positions.
- Oracle tests: `tests/test_oracles_phase6.cpp` ("indexed heap (min) vs linear scan (1M ops)",
  max variant 200k ops) and `tests/test_oracles.cpp`.

## Worked example: top movers (max-heap), then ACME jumps

Items: 0 = ACME, 1 = BOLT, 2 = CRUX. Keys = |change| in basis points.

    set(0, 120): heap [0]                  pos: ACME 0
    set(1, 50):  heap [0, 1]               50 is not above 120, stays.  pos: BOLT 1
    set(2, 300): heap [0, 1, 2]            CRUX at position 2, parent position 0 holds ACME (120).
                 300 above 120 -> swap ->  heap [2, 1, 0]   pos: CRUX 0, BOLT 1, ACME 2

Top mover is CRUX. Now ACME trades sharply and its change becomes 400 bps:

    set(0, 400): pos_[0] = 2, so go straight to heap position 2 (no search).
                 key 400; parent position 0 holds CRUX (300). 400 above 300 -> swap.
                 heap [0, 1, 2]   pos: ACME 0, BOLT 1, CRUX 2

One comparison and one swap; the heap never had to look for ACME. `topK(3)` now returns
ACME, CRUX, BOLT.
