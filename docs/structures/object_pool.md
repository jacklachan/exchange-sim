# Object pool with a free list

File: `engine/ds/object_pool.hpp` (class `ObjectPool<T, ChunkSize>`). Used in
`engine/book/order_book.hpp` as `orders_` (every `Order`) and `levels_` (every price-level node).

## What it does

Hands out memory for objects (`alloc`) and takes it back (`free`) without calling the general
purpose allocator (`malloc`/`new`) on every message. Freed slots are kept on a **free list** and
reused by the next `alloc`.

## Why this structure

Every new order needs an `Order` object and most die soon after (filled or cancelled). `new` and
`delete` are general purpose: they take locks or thread caches, search size classes, and may
touch memory that is cold in the cache. A pool for one fixed-size type can do both operations in
a few instructions, and because the free list is LIFO the slot handed out next is the one freed
most recently, which is probably still in the CPU cache.

Second reason: **pointer stability**. The hash map, the FIFO lists and the stop heaps all hold
raw `Order*`. The pool allocates in chunks that never move (unlike a growing `std::vector`), so
those pointers stay valid.

## Complexity

| Operation | Cost |
|-----------|------|
| `alloc` | O(1) (amortised; one `grow()` per 4096 allocations) |
| `free` | O(1) |
| `live()` | O(1) (counter, used by the leak check) |
| memory | high-water mark of live objects, rounded up to chunks of 4096 |

Memory is never returned to the OS while the book exists. That is the usual trade-off: the pool
is sized by the busiest moment.

## Implementation notes

- A `Slot` is a union of "next free pointer" and raw storage for one `T`. A free slot reuses the
  object's own bytes for the link, so the free list costs no extra memory.
- `grow()` allocates `ChunkSize` slots with `std::make_unique<Slot[]>` and threads them onto the
  free list in reverse, so they are handed out in address order.
- `alloc` constructs with placement new; `free` calls the destructor and pushes the slot.
- `static_assert(std::is_trivially_destructible_v<T>)`: live objects are not destroyed when the
  pool dies, which is only safe for trivially destructible types (true for `Order` and levels).
- The book's invariant check compares `orders_.live()` with the hash-map size and
  `levels_.live()` with the number of tree nodes, so a leaked order fails the tests.
- **Benchmark switch:** compiling with `ES_NO_POOL` (only the `es_bench_nopool` target does)
  replaces `alloc`/`free` with plain `new`/`delete`, which is how the "with vs without pool"
  numbers in `bench/results.json` were measured.
- Oracle test: `tests/test_oracles.cpp`, "object pool vs live-set (1M ops)" (no two live objects
  share an address, counters right).

## Worked example (ChunkSize 4 for readability)

1. First `alloc()`: free list empty, so `grow()` makes slots s0..s3 and pushes s3, s2, s1, s0.
   Free list: `s0 -> s1 -> s2 -> s3`. Pop s0 and construct order A in it.
   Free list: `s1 -> s2 -> s3`, live = 1.
2. `alloc()` for B: pop s1. Free list `s2 -> s3`, live = 2.
3. A is cancelled: `free(A)` writes "next = s2" into A's bytes and makes s0 the head.
   Free list: `s0 -> s2 -> s3`, live = 1.
4. `alloc()` for C: pops **s0** again, the slot A just left (likely still in L1 cache).
   No call to the system allocator happened after step 1.

## Measured effect

See `bench/results.json`, workloads `pool_uniform` and `pool_cancel_heavy` (summary in
`docs/report.md`): the pool gives 33% (uniform) and 49% (cancel-heavy) more throughput than `new`/`delete` with the
MinGW UCRT allocator, and a lower median latency (67 vs 90 ns on uniform). The tail improves
clearly on cancel-heavy (p99.9 3.4 vs 5.5 us) but not on uniform (430 vs 426 ns, within noise).
