# Persistent segment tree (time travel over book depth)

Files: `engine/ds/persistent_segtree.hpp` (class `PersistentSegTree`), used by
`engine/sim/time_travel.hpp` (class `TimeTravel`), which `Simulation::depthAt` queries for the
time-travel slider.

## What it does

Stores the visible depth (quantity per price tick) of a book side, and keeps **every past
version**. "Show me the book as it was at event 482,113" is a lookup of that version's root plus
a normal tree walk.

## Why this structure

Options for "the book at any past moment":

- Replay the event log from the start: O(events) per query, too slow for a slider.
- Store a full copy of the depth array per event: O(P) memory per event (4,096 ticks x 8 bytes =
  32 KB per event, 32 GB for a million events).
- **Persistent segment tree**: a change at one tick only affects the O(log P) nodes on the path
  from the root to that tick. Copy just those nodes and point the copies at the unchanged
  subtrees of the previous version. Every old root still describes its version exactly, and a new
  version costs log2(P) + 1 = 13 nodes (16 bytes each) for P = 4,096.

## Complexity

| Operation | Cost |
|-----------|------|
| `update(root, tick, delta)` -> new root | O(log P) time, log2(P)+1 new nodes |
| `at(root, tick)` | O(log P) |
| `total(root)` | O(1) |
| `levels(root, k)` (best k non-empty ticks) | O(k log P) (empty subtrees skipped) |
| finding the version for a seq (`TimeTravel`) | O(log V) binary search |
| memory | 16 bytes x (log2 P + 1) per depth change |

## Implementation notes

- Nodes live in one `std::vector<Node>` and refer to children by **index** (`int32_t l, r`), not
  pointer, so the vector can grow. `upd` copies the node by value first, because the recursive
  `push_back` may reallocate the vector.
- **Node 0 is the shared all-zero tree**: its children are itself, so root 0 is an empty book of
  any size without allocating anything.
- `levels()` skips any subtree whose sum is 0, so listing the top 20 levels of a sparse book does
  not visit 4,096 leaves.
- Assumes non-negative values (depths), which `levels()` relies on.
- `TimeTravel` keeps, per symbol, a sorted array of `(seq, bidRoot, askRoot)`. Depth changes with
  the same event stamp are folded into one version. A query binary-searches the last version with
  seq <= the asked seq. This is the spec's "array seq -> root", stored per symbol and searched,
  because six books share one log (documented deviation in `docs/PROGRESS.md`).
- **Memory guard**: past `nodeBudget` nodes (default 4M = 64 MB) old history is dropped and
  older positions are answered by replaying the command log (`fromReplay = true`), the
  checkpoint-plus-replay fallback from spec 5.8.
- Tests: `tests/test_oracles_phase6.cpp` "persistent segment tree, queries on old versions vs
  replayed arrays (1M ops)" (also checks that each update creates exactly log2(P)+1 nodes);
  `tests/test_time_travel.cpp` "depth at 1,000 random past positions == replayed book".

## Worked example: 8 ticks, two updates

Version 0 is root 0 (the all-zero node, children 0 and 0).

**Update 1: +50 at tick 3**, from root 0. `upd(node, lo, hi)` copies the node, adds 50 to its sum,
and recurses into the half that contains tick 3:

    upd(0, 1..8): mid 4, tick 3 <= 4 -> left
      upd(0, 1..4): mid 2, tick 3 > 2 -> right
        upd(0, 3..4): mid 3, tick 3 <= 3 -> left
          upd(0, 3..3): leaf. new node #1 {sum 50}
        new node #2 (3..4) {l = 1, r = 0, sum 50}
      new node #3 (1..4) {l = 0, r = 2, sum 50}
    new node #4 (1..8) {l = 3, r = 0, sum 50}       <- version 1 root = 4

4 new nodes = log2(8) + 1. Every "0" child is the shared empty tree.

**Update 2: +30 at tick 6**, from root 4:

    upd(4, 1..8): mid 4, tick 6 > 4 -> right (left child 3 is kept, shared)
      upd(0, 5..8): mid 6, tick 6 <= 6 -> left
        upd(0, 5..6): mid 5, tick 6 > 5 -> right
          upd(0, 6..6): leaf. new node #5 {sum 30}
        new node #6 (5..6) {l = 0, r = 5, sum 30}
      new node #7 (5..8) {l = 6, r = 0, sum 30}
    new node #8 (1..8) {l = 3, r = 7, sum 80}       <- version 2 root = 8

Now:

- `total(4)` = 50 and `at(4, 6)` = 0: version 1 is unchanged, it never saw the second order.
- `total(8)` = 80, `at(8, 3)` = 50 (through shared nodes 3 -> 2 -> 1), `at(8, 6)` = 30.
- Nodes 1, 2, 3 belong to both versions. Version 2 cost 4 nodes, not a full copy.

With P = 4,096 each version costs 13 nodes = 208 bytes, so a million depth changes are about
200 MB, matching the estimate in spec 5.8. That is why the memory guard exists.
