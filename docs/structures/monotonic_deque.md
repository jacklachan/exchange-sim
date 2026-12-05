# Monotonic deque (circuit-breaker sliding window min/max)

Files: `engine/ds/monotonic_deque.hpp` (class `MonotonicDeque<IsMax>`), used by
`engine/market/circuit_breaker.hpp` (class `CircuitBreaker`, members `lo_` and `hi_`).

## What it does

The circuit breaker needs, after every trade, the **minimum and maximum trade price over the last
5 simulated minutes**. If (max - min) / min > 5%, the symbol halts. A monotonic deque gives the
window minimum (or maximum) in amortised O(1) per trade.

## Why this structure

- Rescanning all trades in the window costs O(window) per trade; a busy symbol can have tens of
  thousands of trades in 5 minutes.
- A heap could give the min but cannot cheaply delete expired trades.
- The monotonic deque keeps only the trades that **could still become the minimum** later. A
  trade is useless for the minimum as soon as a newer trade with a lower-or-equal price arrives:
  the newer one is at least as small and will stay in the window longer. So the deque's prices are
  increasing from front to back, the front is the minimum, and each trade enters and leaves the
  deque at most once.

## Complexity

| Operation | Cost |
|-----------|------|
| `push(t, p)` | amortised O(1) (each entry popped at most once) |
| `expire(cutoff)` | amortised O(1) |
| `best()` (window min or max) | O(1) |
| memory | at most the number of trades in the window, usually far fewer |

## Implementation notes

- `IsMax = false` keeps prices strictly increasing front to back (min at the front);
  `IsMax = true` keeps them strictly decreasing (max at the front). The pop condition in `push`
  is `back.p >= p` for the min version and `back.p <= p` for the max version.
- `expire(cutoff)` drops entries with `t < cutoff` from the front. `CircuitBreaker::onTrade` uses
  `cutoff = t - window`, so a trade exactly 5 minutes old is **still inside** the window
  (documented in `docs/PROGRESS.md`).
- Storage is a hand-written circular buffer (power-of-two capacity, doubles when full) because
  `std::deque` is banned in `engine/`.
- The breaker test is done in integers: `(max - min) * 10000 > 500 * min`. So a 4.99% move does not
  trip, 5.00% does not trip, 5.01% trips (`tests/test_auction_breaker.cpp`).
- Oracle test: "monotonic deque window min/max vs brute force (1M ops)".

## Worked example: five trades

Window 300 s. Trades (time in seconds, price): (0, 100), (10, 98), (20, 99), (30, 97), (40, 101).

Min deque (prices increasing front to back):

    push (0,100):  [100]
    push (10,98):  back 100 >= 98 -> pop.             [98]
    push (20,99):  back 98 >= 99? no.                 [98, 99]
    push (30,97):  pop 99, pop 98 (both >= 97).       [97]
    push (40,101): back 97 >= 101? no.                [97, 101]      min = 97

Max deque (prices decreasing front to back):

    push (0,100):  [100]
    push (10,98):  back 100 <= 98? no.                [100, 98]
    push (20,99):  pop 98 (98 <= 99).                 [100, 99]
    push (30,97):                                     [100, 99, 97]
    push (40,101): pop 97, 99, 100 (all <= 101).      [101]          max = 101

Breaker check at t = 40: (101 - 97) x 10000 = 40,000 vs 500 x 97 = 48,500. 40,000 > 48,500 is
false: a 4.1% move, no halt.

Expiry: at a trade at t = 315, the cutoff is 15. Any front entry with t < 15 is dropped; here the
fronts are (30, 97) and (40, 101), both still inside, so nothing expires. The trade at (10, 98) was
already gone: it was popped as soon as (30, 97) arrived, long before it expired.

In scenario 3 ("flash crash") the whale's sweep drives the window range past 5% within one
second, `onTrade` returns true, and the exchange halts the symbol and starts the reopening auction.
