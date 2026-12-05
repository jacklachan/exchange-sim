# Flat array + bitset of price levels (benchmark alternative)

File: `engine/ds/flat_levels.hpp` (class `FlatLevels<Node>`, node type `FlatLevel` in
`engine/book/order_book.hpp`). Selected with `-DES_LEVELS_FLAT`; `es_tests_flat` runs the
differential tests and scenario golden hashes with it, and `bench/` measures it.

## What it does

Same interface as the red-black tree, but uses the fact that prices are **bounded integer
ticks**: `slot_[tick]` is the level at that price (or null). To find the next occupied price it
uses a bitset with one bit per tick, plus a summary bitset with one bit per 64-bit word.

## Why it is here

Spec section 9: compare the tree with a flat array. In theory it is worse (memory O(P) for P
possible ticks instead of O(L) for L levels, and `next` is not O(1) for a very sparse book). In
practice it is the fastest container in every benchmark, because finding a level is one array
read with no comparisons, and scanning 64 ticks at a time with one CPU instruction is very cache
friendly. This is the "theory vs cache" point of the benchmark view.

## Complexity

| Operation | Cost |
|-----------|------|
| `find(price)` | O(1) |
| `insert` / `erase` | O(1) (plus the min/max update on erase, below) |
| `min` / `max` | O(1) (cached) |
| `next` / `prev` | O(P / 4096) word scans worst case; 1-2 word reads in practice |
| erase of the best level | one `next`/`prev` to update the cached min/max |
| memory | P pointers + P/8 bytes of bits (65,536 ticks: 512 KB + 8 KB) |

## Implementation notes

- Arrays grow on demand (doubling, starting at 64), so no constructor argument is needed.
- `bits_[k >> 6]` bit `k & 63` = tick k occupied. `summary_[w >> 6]` bit `w & 63` = word w of
  `bits_` is non-zero. One summary word covers 4,096 ticks.
- `nextSet(from)`: mask off bits below `from` in its word; if anything is left, the answer is
  `std::countr_zero` (count trailing zeros, one instruction). Otherwise use the summary to jump
  to the next non-zero word, then `countr_zero` inside it. `prevSet` mirrors this with
  `std::countl_zero`.
- `erase` updates `min_`/`max_` with `next`/`prev` **before** clearing the bit, and clears the
  summary bit only when the whole word becomes zero.
- Oracle test: `tests/test_oracles_phase6.cpp` "flat array + bitset price levels vs std::set (1M
  ops)".

## Worked example

Occupied ticks 5, 70 and 4100 (array size 8,192, so 128 bit words and 2 summary words).

    tick 5:    bits_[0]  bit 5        (5 >> 6 = 0,    5 & 63 = 5)
    tick 70:   bits_[1]  bit 6        (70 >> 6 = 1,   70 & 63 = 6)
    tick 4100: bits_[64] bit 4        (4100 >> 6 = 64, 4100 & 63 = 4)

    summary_[0] = bits 0 and 1 (words 0 and 1 non-zero)
    summary_[1] = bit 0          (word 64 non-zero; 64 >> 6 = 1, 64 & 63 = 0)

**next(level 5)** = `nextSet(6)`:

1. w = 0. bits_[0] masked to bits >= 6: zero (only bit 5 was set).
2. Summary: words after 0 in summary_[0] are bits >= 1: bit 1 is set, so word 1.
3. countr_zero(bits_[1]) = 6, answer 1 x 64 + 6 = **70**.

**next(level 70)** = `nextSet(71)`:

1. w = 1. bits_[1] masked to bits >= 7: zero.
2. summary_[0] masked to bits >= 2: zero. Move to summary_[1] = bit 0, so word 1 x 64 + 0 = 64.
3. countr_zero(bits_[64]) = 4, answer 64 x 64 + 4 = **4100**.

It skipped 4,029 empty ticks with about five word reads. A tree would have followed pointers
from node to node; here everything sits in two or three cache lines.

## Benchmark result

Fastest in every level-sensitive workload (`bench/results.json`): wide book 6.2 M msgs/s vs 3.0
(RB tree) and 2.0 (skip list), p50 168 vs 322 vs 469 ns; bursty 22.3 vs 17.0 vs 12.8. On the
uniform and cancel-heavy workloads the three are within noise of each other, because the level
structure is not the bottleneck there.

## Why the RB tree is still the default

The flat array only works because prices are small bounded integers (4,096 ticks per symbol in the
scenarios). A real venue with wide price ranges or many symbols would pay O(P) memory per book
side. The RB tree is the general solution and the one the inspector draws; the flat array is the
"know your data" optimisation, and the tests prove both behave identically.
