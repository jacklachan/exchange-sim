# Fenwick tree (binary indexed tree) over price ticks

File: `engine/ds/fenwick.hpp` (class `Fenwick<Trace>`). Each book in
`engine/book/order_book.hpp` has four: `visBid_`, `visAsk_` (visible depth) and `totBid_`,
`totAsk_` (total depth including hidden iceberg size).

## What it does

Keeps "quantity at each price tick" so that these are all O(log P):

- `add(tick, delta)`: an order rests, fills or is cancelled.
- `prefix(tick)`: total quantity at ticks 1..tick (asks at or below a buy's limit).
- `suffix(tick)`: total at ticks tick..P (bids at or above a sell's limit).
- `lowerBound(q)`: the smallest tick t with prefix(t) >= q ("how far would a market order of q
  shares sweep?").

## Why this structure

Three features ask "how much quantity is there up to price X?":

1. **FOK check** (`fokAvailable` in the book): a fill-or-kill buy of 250 at 102 must be rejected
   with no trades if fewer than 250 shares are offered at <= 102. Walking the levels costs
   O(levels up to the limit); the Fenwick tree costs O(log P) no matter how deep the book is.
2. **Call auction** (`indicativeUncross`): demand(p) = suffix on the bid tree, supply(p) =
   prefix on the ask tree, for every candidate price: O(K log P) for K candidates.
3. **Margin for market buys** (`buySweepPrice`): `lowerBound` finds the worst price the order
   could pay, which is what must be reserved.

A prefix-sum array would answer queries in O(1) but need O(P) work per update; the book updates
far more often than it queries. A segment tree would also work but uses 2-4x the memory and more
code; the Fenwick tree is one array of P+1 integers.

## Complexity

| Operation | Cost |
|-----------|------|
| `add` | O(log P) |
| `prefix`, `suffix`, `at` | O(log P) |
| `lowerBound` | O(log P) |
| `build` (from an array, used by the invariant check) | O(P) |
| memory | P + 1 `int64` (4097 x 8 bytes = 32 KB for P = 4096) |

P = number of price ticks (4096 in the scenarios).

## How it works

Let lowbit(i) = i & -i, the value of the lowest set bit of i. Cell `tree[i]` stores the sum of
the lowbit(i) ticks **ending at i**, i.e. ticks (i - lowbit(i), i].

- `prefix(i)`: add `tree[i]`, then jump to i - lowbit(i) (clear the lowest set bit), until 0.
  Each jump removes one bit, so at most log2(P) steps.
- `add(i, d)`: add d to `tree[i]`, then jump to i + lowbit(i) (the next cell whose range also
  covers tick i), until past P.
- `lowerBound(q)`: start at pos = 0 and try steps of 2048, 1024, ..., 1 (`top_` is the highest
  power of two <= P). If `tree[pos + step] < q`, the answer is to the right: take that block
  (pos += step, q -= tree[pos]). The answer is pos + 1. This is a binary search done in one pass.

Implementation notes: ticks are 1-based (tick 0 is never a price). `prefix` clamps i to P, so a
limit above the top tick is safe. All values are non-negative quantities, which `lowerBound`
relies on. Every index visited calls the trace hook (`fenwickTouch`), which is how the inspector
highlights the cells. Oracle test: `tests/test_oracles.cpp`, "Fenwick tree vs plain array (1M
ops)"; the book's invariant check rebuilds all four trees from scratch and compares them.

## Worked example 1: prefix(13) visits 13, 12, 8

    13 = 1101b  tree[13] covers tick 13           (lowbit 1)   13 - 1 = 12
    12 = 1100b  tree[12] covers ticks 9..12       (lowbit 4)   12 - 4 = 8
     8 = 1000b  tree[8]  covers ticks 1..8        (lowbit 8)    8 - 8 = 0, stop

prefix(13) = tree[13] + tree[12] + tree[8]: three cells instead of thirteen ticks. The three
ranges [13], [9..12], [1..8] cover 1..13 exactly once.

`add(5, d)` goes the other way: 5 (0101b) -> 5 + 1 = 6 (0110b) -> 6 + 2 = 8 -> 8 + 8 = 16 -> ...
Cells 5, 6, 8, 16, ... are exactly the cells whose ranges contain tick 5.

## Worked example 2: lowerBound(100) with P = 8

Ask quantities: 50 at tick 3, 30 at tick 5, 100 at tick 6, nothing else. The tree array:

    i:        1   2   3   4    5   6    7   8
    covers:   1  1-2  3  1-4   5  5-6   7  1-8
    tree[i]:  0   0  50  50   30  130   0  180

`top_` = 8. pos = 0, q = 100.

- step 8: tree[8] = 180 < 100? No (the answer is inside 1..8).
- step 4: tree[4] = 50 < 100? Yes: pos = 4, q = 100 - 50 = 50.
- step 2: tree[6] = 130 < 50? No.
- step 1: tree[5] = 30 < 50? Yes: pos = 5, q = 20.
- return pos + 1 = **6**.

Check: prefix(5) = 80 < 100 and prefix(6) = 180 >= 100. A market buy of 100 sweeps up to tick 6.
A FOK buy of 250 with limit 6 sees prefix(6) = 180 < 250 and is rejected without touching the
book (this is spec 5.2, and scenario 4 "fat finger" does it with a 900,000-share order).

## Design choice: visible vs total

The FOK and sweep queries use **visible** depth only, so a FOK cannot count hidden iceberg size
(conservative: it may be rejected although hidden size could have filled it). The auction uses
**total** depth, so the clearing price accounts for hidden size and the book is guaranteed to be
uncrossed afterwards. That is why there are two trees per side.
