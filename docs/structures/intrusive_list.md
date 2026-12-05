# Intrusive doubly linked list (FIFO queue at one price)

File: `engine/ds/intrusive_list.hpp` (class `IntrusiveList<T>`). Used as `PriceLevel::orders`
in `engine/book/order_book.hpp`; the links are `Order::prev` and `Order::next`.

## What it does

All orders resting at one price wait in time order (price-time priority: at the same price, the
oldest order trades first). The list supports:

- `pushBack(order)`: a new order joins the back of the queue.
- `front()`: the oldest order, the next one to trade.
- `remove(order)`: take an order out from **anywhere** in the queue (cancel, fill, modify).

## Why this structure

Cancels are the most common message on a real exchange (market makers cancel and re-quote
constantly), and a cancelled order can be anywhere in its queue. With an array, removing from the
middle costs O(k) shifting. A doubly linked list removes a node in O(1) *if you already hold a
pointer to it*, and we do: the hash map (`hash_map.md`) maps order id -> `Order*`.

"Intrusive" means the `prev`/`next` pointers are fields of `Order` itself, not of a separate list
node. Benefits: no extra allocation per order, one fewer pointer jump, and the order object is the
node, so the pointer from the hash map is directly usable for unlinking.

## Complexity

| Operation | Cost |
|-----------|------|
| `pushBack` | O(1) |
| `front` / `back` / `empty` / `size` | O(1) |
| `remove` (anywhere) | O(1) |
| memory | 2 pointers inside each order; head, tail, size per level |

## Implementation notes

- `remove(x)` patches the neighbours: `x->prev->next = x->next` (or `head_` if x was first) and
  `x->next->prev = x->prev` (or `tail_` if x was last), then clears x's links.
- An iceberg whose visible slice is used up is `remove`d and `pushBack`ed again in
  `OrderBookT::fillResting`: it goes to the back of the queue (loses time priority) with a new seq.
- The invariant check (`checkInvariants`) walks every list and verifies that `seq` strictly
  increases from front to back, i.e. the queue really is in time order, and that `size()` matches.
- Oracle test: `tests/test_oracles.cpp`, "intrusive list vs std::vector (1M ops)".

## Worked example: cancel from the middle

Level 101 holds three asks, oldest first: A1 (seq 1), A2 (seq 2), A3 (seq 3).

    head -> [A1] <-> [A2] <-> [A3] <- tail

A cancel for A2 arrives.

1. Hash map: `byId_.find(A2.id)` returns the pointer to A2 (one probe in the common case).
2. `A2->level` is the level 101 node (the back-pointer stored in every resting order).
3. `remove(A2)`: A2->prev is A1, so `A1->next = A3`; A2->next is A3, so `A3->prev = A1`.
   A2's own links are set to null. `size_` goes from 3 to 2.

        head -> [A1] <-> [A3] <- tail

4. The book subtracts A2's visible quantity from the level total and the Fenwick tree. If the
   list had become empty, the level would be erased from the price tree.

No other order was touched, no matter how long the queue is. That is the whole point of the
"cancel storm" scenario (5): tens of thousands of cancels per simulated second at a flat cost.

## Alternatives considered

A `std::list` would do the same but is banned in `engine/` and allocates a node per element.
A ring buffer per level would make middle removal O(k).
