# Skip list of price levels (benchmark alternative)

File: `engine/ds/skip_list.hpp` (class `SkipList<Node>`, node type `SkipLevel` in
`engine/book/order_book.hpp`). Selected with `-DES_LEVELS_SKIPLIST`; the `es_tests_skiplist`
build runs the differential tests and scenario golden hashes with it, and `bench/` measures it.

## What it does

Same job and same interface as the red-black tree (`find/insert/erase/min/max/next/prev/size`):
an ordered set of price levels. It is a drop-in replacement behind the book's `Levels` template
parameter, so the matching code does not change.

## Why it is here

Spec section 9 asks to compare the RB tree with a skip list and a flat array. A skip list is the
classic "simpler than a balanced tree" ordered structure: no rotations, just linked lists with
random express lanes. It gives O(log n) **expected** time instead of worst case.

## How it works

- Level 0 is a sorted linked list of all nodes.
- Each node also appears in levels 1..h-1, where h is random: flip a coin, every heads adds a
  level. So level i holds about n / 2^i nodes.
- Search starts at the top level of the head sentinel, moves right while the next key is smaller,
  then drops one level. Each level skips about half of the remaining nodes.

## Complexity

| Operation | Expected | Worst case |
|-----------|----------|-----------|
| `find`, `insert`, `erase` | O(log L) | O(L) (astronomically unlikely) |
| `min` | O(1) (`head_.fwd[0]`) | |
| `max` | O(1) (cached `max_`) | |
| `next` / `prev` | O(1) (`fwd[0]` / `back` pointer) | |
| memory | 16 forward pointers per node in this implementation (fixed array), ~2 used on average | |

## Implementation notes

- `kSkipMaxLevel = 16` (enough for 65,536 levels). Each node has a fixed `fwd[16]` array, which
  makes `SkipLevel` about 180 bytes: simple, but it hurts cache use (see benchmarks).
- `predecessors(key, update)` fills `update[i]` = last node on level i with a smaller key; insert
  splices the new node after each `update[i]` for i < h; erase unlinks it from each.
- A level-0 `back` pointer gives O(1) `prev()` (needed to walk bids from the best price down).
- The coin flips use a private `Rng` with a fixed seed, so the shape is reproducible and, more
  importantly, **never affects output**: the order of levels is the same whatever the shape.
- `checkProperties()`: every level sorted and a sub-list of the level below, back links, size,
  cached max.
- Oracle test: `tests/test_oracles_phase6.cpp` "skip list of price levels vs std::set (1M ops)".

## Worked example

Levels 100 (h = 1), 102 (h = 3), 105 (h = 1), 107 (h = 2). `level_` = 3.

    level 2:  head ---------> 102 ----------------------> null
    level 1:  head ---------> 102 ----------------> 107 -> null
    level 0:  head -> 100 --> 102 -> 105 ---------> 107 -> null

**find(105)**:

- level 2: head.fwd[2] = 102 < 105, move to 102. 102.fwd[2] = null, drop.
- level 1: 102.fwd[1] = 107, not < 105, drop.
- level 0: 102.fwd[0] = 105, not < 105, stop. Candidate x.fwd[0] = 105 == key: found.

Visited one node (102) before landing on 105, skipping 100.

**insert(104)** with coin flips giving h = 2: `predecessors(104)` gives update[1] = 102 and
update[0] = 102. Link 104 after 102 on levels 0 and 1:

    level 2:  head ---------> 102 ----------------------> null
    level 1:  head ---------> 102 -> 104 ---------> 107 -> null
    level 0:  head -> 100 --> 102 -> 104 -> 105 --> 107 -> null

and set 104.back = 102, 105.back = 104. No rebalancing of any kind.

## Benchmark result

Slowest of the three containers in every workload (see `bench/results.json`): on the wide book
(~9,000 levels per side) 2.0 M msgs/s vs 3.0 for the RB tree and 6.2 for the flat array. Same
O(log L) as the tree in theory, but more pointer hops with worse locality and bigger nodes.
