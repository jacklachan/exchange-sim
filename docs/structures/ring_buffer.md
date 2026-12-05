# SPSC lock-free ring buffer (gateway -> matching core)

File: `engine/ds/ring_buffer.hpp` (class `SpscRing<T>`). Used by
`engine/market/threaded_gateway.hpp`: one thread (the gateway) pushes 56-byte `Command`s, another
thread (the matching core) pops and applies them.

## What it does

A fixed-size circular queue for exactly **one producer thread and one consumer thread**
(single-producer single-consumer, SPSC). `tryPush` fails when full, `tryPop` fails when empty.
No mutex, no system call: the two threads coordinate only through two atomic counters.

## Why this structure

Real exchanges split network handling from matching so a slow client cannot stall the book. A
mutex-protected queue would make both threads take a lock on every message; with one producer
and one consumer that is unnecessary. In an SPSC ring each counter is written by only one thread:

- `tail_` (next slot to write) is written only by the producer;
- `head_` (next slot to read) is written only by the consumer.

So there are never two writers to the same variable, and simple atomic loads and stores with the
right memory ordering are enough.

## Complexity

| Operation | Cost |
|-----------|------|
| `tryPush` | O(1), no locks |
| `tryPop` | O(1), no locks |
| `sizeApprox` | O(1) (approximate while the other thread runs) |
| memory | capacity rounded up to a power of two, times sizeof(T) |

## Implementation notes

- Indices grow forever (`size_t`, wraps after 2^64 operations, i.e. never in practice) and are
  masked into the array: slot = `index & mask_`. Fill level = `tail - head`; full when it equals
  the capacity. No "one empty slot" trick is needed.
- **Memory ordering.** The producer writes the slot, then `tail_.store(t + 1, release)`. The
  consumer does `tail_.load(acquire)`; acquire/release guarantees that if it sees the new tail it
  also sees the slot contents written before it. The same pairing on `head_` tells the producer a
  slot is free to overwrite.
- **Cached counters.** The producer keeps `cachedHead_` and only re-reads the shared `head_` when
  the ring *looks* full; the consumer does the same with `cachedTail_`. This avoids bouncing the
  other thread's cache line on every operation.
- `head_` and `tail_` are `alignas(64)`: separate cache lines, so the two threads do not
  invalidate each other's line on every write (**false sharing**).
- The class uses no threads itself, so it compiles to WebAssembly; threads live only in
  `threaded_gateway.hpp` (verify.sh checks that `<thread>` appears nowhere else in `engine/`).
- Tests (`tests/test_ring_buffer.cpp`): 1M single-threaded ops vs `std::queue`; two-thread stress
  with 20M integers and 2M 56-byte commands checking order, count and payload; and the threaded
  gateway produces the same event log as the single-threaded exchange. **Not run under
  ThreadSanitizer** (not available with MinGW); see `docs/PROGRESS.md`.

## Worked example: capacity 4

The producer starts with `cachedHead_ = 0`. In `tryPush`, t = current tail; the ring "looks
full" when `t - cachedHead_ == 4`, and only then does the producer read the real `head_`.

    step        what happens                                                   head tail cachedHead
    push a      t=0, 0-0=0, write slot 0                                          0    1     0
    push b, c   write slots 1, 2                                                  0    3     0
    pop -> a    consumer reads slot 0                                             1    3     0
    push d      t=3, 3-0=3, write slot 3                                          1    4     0
    push e      t=4, 4-0=4 looks full -> reload head = 1 -> 4-1=3, room.
                write slot 4 & 3 = 0 (a's old slot)                               1    5     1
    push f      t=5, 5-1=4 looks full -> reload head = 1 -> still 4: return false 1    5     1
    pop -> b    consumer reads slot 1                                             2    5     1
    push f      t=5, 5-1=4 looks full -> reload head = 2 -> 3, room. slot 5 & 3 = 1  2    6     2

`t - cachedHead_` can never pass the capacity, because the producer refreshes `cachedHead_` the
moment it reaches it. So the producer touches the consumer's counter only when the ring seems
full, and the consumer touches the producer's counter only when it seems empty.
