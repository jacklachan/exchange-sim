# Segment tree over candles

File: `engine/ds/segment_tree.hpp` (classes `Candle` and `SegmentTree<T>`). Used in
`engine/sim/simulation.cpp`: one `SegmentTree<Candle>` per symbol; `Simulation::rangeQuery`
answers the chart's drag-select.

## What it does

Trades are grouped into time buckets (5 simulated seconds by default). Each bucket is a `Candle`:
open, high, low, close, volume, trade count, flags (halted / auction). The segment tree answers
"open/high/low/close/volume over buckets l..r" in O(log N) and updates one bucket in O(log N).

## Why this structure

Dragging across the chart asks for the high and low of an arbitrary range, and the newest bucket
changes on every trade. A prefix-sum trick works for volume but not for max/min. A sparse table
answers min/max in O(1) but cannot be updated. A segment tree does both in O(log N), and it works
for any **associative** merge, which the candle merge is.

## Complexity

| Operation | Cost |
|-----------|------|
| `set(i, candle)` | O(log N) |
| `query(l, r)` | O(log N) |
| growth (new bucket past capacity) | O(N) rebuild, amortised O(1) per bucket (doubling) |
| memory | 2 x capacity candles |

N = number of buckets.

## The candle merge

`Candle::merge(a, b)` where a is earlier in time than b:
open = a.open, close = b.close, high = max, low = min, volume and trades add, flags OR.
A bucket with no trades is the **identity** (merging it changes nothing).

The merge is associative but **not commutative**: merge(a, b) has a's open, merge(b, a) has b's.
So the query must keep the order of the pieces, which is why it uses two accumulators.

## Implementation notes

- Iterative, bottom-up layout: leaves at `t_[cap .. 2cap)`, node p covers its children 2p and
  2p+1, `t_[1]` is the whole range.
- `set(i)`: write leaf `cap + i`, then walk up `p >>= 1` recomputing each parent (log N merges).
- `query(l, r)`: a = l + cap, b = r + cap + 1 (half-open). While a < b: if a is a right child
  (odd), it is not covered by its parent's range, so merge it into `left` and step right; if b is
  odd, b-1 is a left child, merge it into the **front** of `right` and step left; then go up one
  level. Result = merge(left, right).
- `grow()` doubles capacity and rebuilds the internal nodes.
- Tests: `tests/test_oracles.cpp` "segment tree over candles vs linear merge (1M ops)" and the
  worked-merge test ("keeps open from the left and close from the right").

## Worked example: 4 buckets, query buckets 1..3

Capacity 4, leaves t[4..7]:

    bucket 0 = t[4]: O 100 H 102 L 99  C 101 vol 10
    bucket 1 = t[5]: empty (no trades)
    bucket 2 = t[6]: O 101 H 105 L 100 C 104 vol 20
    bucket 3 = t[7]: O 104 H 104 L 96  C 97  vol 30

    t[2] = merge(t[4], t[5]) = bucket 0
    t[3] = merge(t[6], t[7]) = O 101 H 105 L 96 C 97 vol 50
    t[1] = merge(t[2], t[3]) = O 100 H 105 L 96 C 97 vol 60

`query(1, 3)`: a = 1 + 4 = 5, b = 3 + 4 + 1 = 8.

1. a = 5 is odd: left = merge(left, t[5]) = empty; a = 6. b = 8 is even: nothing.
   Go up: a = 3, b = 4.
2. a = 3 is odd: left = merge(empty, t[3]) = O 101 H 105 L 96 C 97 vol 50; a = 4.
   b = 4 even: nothing. Go up: a = 2, b = 2. Stop.
3. Result = merge(left, right) = **O 101, H 105, L 96, C 97, volume 50**.

Two nodes merged instead of three leaves (and for 1,000 buckets it would be ~20 instead of 1,000).
Check: open comes from bucket 2 (the first bucket with trades), close from bucket 3, high 105 and
low 96 from buckets 2 and 3: correct.

An update to bucket 2 (a new trade) rewrites t[6], then t[3], then t[1]: three nodes.
