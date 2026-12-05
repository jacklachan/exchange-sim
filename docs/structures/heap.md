# Binary heaps for stop orders (min-heap for buy stops, max-heap for sell stops)

File: `engine/ds/heap.hpp` (class `PtrHeap<T, Before, Trace>`). Used in
`engine/book/order_book.hpp` as `buyStops_` (comparator `BuyStopFirst`) and `sellStops_`
(`SellStopFirst`); the triggering loop is `OrderBookT::runStops()`.

## What it does

A stop order waits until the market reaches its trigger price:

- a **buy stop** triggers when the last trade price >= its stop price, so the one that triggers
  first is the one with the **lowest** stop: a min-heap;
- a **sell stop** triggers when the last price <= its stop, so the **highest** stop goes first:
  a max-heap.

After every trade the book only has to look at the two heap tops: if the top does not qualify,
nothing below it does either.

## Why this structure

We need "smallest (or largest) trigger" repeatedly while stops are added and cancelled in any
order. A sorted array costs O(S) per insert; a heap costs O(log S) and peeking is O(1). We do not
need full sorted order (only the top), which is exactly what a heap is good at. Ties on the
trigger price break on `seq` (earlier order first), so the order is deterministic.

The heap stores `Order*` and every order remembers its own position in the heap array
(`Order::heapIdx`). That makes **removing an arbitrary element** O(log S), needed when a pending
stop is cancelled by id (the hash map gives the `Order*`, `heapIdx` gives the position).

## Complexity

| Operation | Cost |
|-----------|------|
| `top` | O(1) |
| `push` | O(log S) |
| `pop` | O(log S) |
| `remove(x)` (cancel a pending stop) | O(log S) |
| memory | one pointer per pending stop + `heapIdx` inside the order |

S = number of pending stops on that side.

## Implementation notes

- Array layout: children of i are 2i+1 and 2i+2, parent is (i-1)/2.
- `Before(a, b)` means "a belongs above b". `BuyStopFirst` compares stop price ascending,
  `SellStopFirst` descending, both then seq ascending. Same heap code for both sides.
- `remove(x)`: swap x with the last element, shrink, then sift the moved element **up and down**
  (it may need to go either way). `pop()` is `remove(top())`.
- `swapAt` keeps both elements' `heapIdx` correct and calls the trace hook (`heapSwap`), which the
  inspector uses to animate pops.
- `runStops()`: pop every qualifying top from both heaps into `batch_`, sort the batch by seq,
  inject each as a market (stop) or limit (stop-limit) order, and repeat while new trades trigger
  more: the **cascade**. If the circuit breaker halts mid-cascade, the rest go back into the heap.
- `check()` verifies the heap property and every `heapIdx`; it runs inside `checkInvariants`.
- Oracle tests: `tests/test_oracles_depth_stops.cpp`; golden cascade tests in
  `tests/test_golden_order_types.cpp`.

## Worked example: buy stops at 105, 103, 108, 101, then a trade at 104

Push (array shown after each push and sift-up):

    push 105: [105]
    push 103: [105, 103]        103 < parent 105  -> swap -> [103, 105]
    push 108: [103, 105, 108]   108 > parent 103  -> stays
    push 101: [103, 105, 108, 101]
              101 at index 3, parent index 1 (105): swap -> [103, 101, 108, 105]
              101 at index 1, parent index 0 (103): swap -> [101, 103, 108, 105]

As a tree:

            101
           /   \
         103   108
         /
       105

A trade prints at **104**. `runStops` checks the buy-stop top:

1. top 101 <= 104: pop. Swap root with last (105), remove the last slot: `[105, 103, 108]`.
   Sift down 105: children 103 and 108, smaller is 103 < 105, swap: `[103, 105, 108]`.
2. top 103 <= 104: pop. Swap with last (108): `[108, 105]`. Sift down: 105 < 108, swap: `[105, 108]`.
3. top 105 > 104: stop. Two stops triggered (101 and 103), two pops of O(log S) each.

The two triggered orders are sorted by seq and enter matching as market buys. If they push the
price to 105 or more, the next round of the loop pops 105 as well: a cascade (scenario 3, "flash
crash", shows this with sell stops).
