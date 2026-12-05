# Demo script (about 8 minutes)

Adapted from spec section 6.6 to the real keys (`web/src/App.tsx`, shown in-app with `?`) and the
six scenario presets (`engine/sim/scenarios.cpp`). Rehearse it at least twice on the presenting
machine (spec section 10).

> Status on 2026-12-05: the web UI (phase 8) is still being built, and `./demo.sh` is not
> implemented yet. Re-check every key and timing below against the finished UI before the
> evaluation.

## Keys

| Key | Action | Key | Action |
|-----|--------|-----|--------|
| Space | pause / resume | 1-6 | load scenario 1-6 |
| Right arrow | step one action (while paused) | S | cycle speed (1x, 10x, 100x, max) |
| I | open / close the inspector | T | time-travel slider |
| B | benchmark view | R | restart the current scenario |
| P | presenter mode (larger text, hides order entry) | L | light theme (bright projectors) |
| ? | key map | Esc | close the top-most panel |

## Before you start

- `./verify.sh` green on the presenting laptop; `./demo.sh` opens the app offline.
- Browser zoom 100%, window 1366x768 or 1920x1080, presenter mode (P) on, light theme (L) if the
  projector is bright.
- Know the golden hashes: they are in `docs/PROGRESS.md` (gate 7) and in `tests/test_scenarios.cpp`.

## Script

| Time | Do | Say |
|------|----|-----|
| 0:00 | Press **1** (Opening bell). Let the 30 simulated seconds of pre-open run; open the inspector (**I**) to show the auction view: demand and supply step curves. | "During pre-open, orders collect without matching. At 30 s every symbol uncrosses at one price: the price that maximises traded volume, ties broken by the smallest imbalance. Each candidate price costs two Fenwick queries, demand is a suffix sum on the bid tree and supply a prefix sum on the ask tree." Point at the clearing price where the curves cross. |
| 1:00 | Press **2** (Normal day), **S** to 10x. Close the inspector. Turn presenter mode off briefly (**P**) and place a human limit order that crosses the spread; it fills. | "Six stocks, five kinds of bots: market makers, noise traders, momentum, mean reversion, a whale. Price-time priority: best price first, oldest first at a price. My order trades at the resting order's price, so I get price improvement." Show the fill on the tape and the human's rank on the leaderboard (order-statistic tree). |
| 2:30 | Press **3** (Flash crash). Watch ACME at 15-20 s: the whale's 30,000-share iceberg sell, stops cascading, the HALTED badge, then the reopening auction at +60 s. | "The iceberg shows 500 shares at a time and refills at the back of the queue. Its sweep triggers sell stops; they wait in a max-heap, so after each trade we only look at the top. The cascade moves the price more than 5% inside the 5-minute window, which two monotonic deques track in O(1) per trade, so the breaker halts ACME. Sixty seconds later it reopens with the same call auction we saw in scenario 1." |
| 4:00 | **Space** to pause, **T** for time travel; drag back to just before the whale order (~20 s) and forward again. | "Every depth change created a new version of a persistent segment tree: only the 13 nodes on the path to the changed price are copied, the rest is shared with the old version. So any past book is a binary search for the version plus a normal tree walk." |
| 4:45 | Still paused, **I** for the inspector. Step with **Right arrow**: one insert that creates a new price level (watch the red-black rotation), one cancel (the FIFO unlink and the single hash-map jump), then load **4** (Fat finger) and step to the 900,000-share FOK. | "Insert: new node is red, red uncle means recolour, black uncle means rotate. Cancel: the hash map gives the order pointer, the doubly linked list unlinks it in O(1). FOK: prefix(limit) on the Fenwick tree visits log P cells, like 13, 12, 8 for prefix(13), and the order is rejected without touching the book. The next order is rejected by the margin check: buying power minus reservations." |
| 6:00 | Press **5** (Cancel storm). Point at messages/s and p99 in the bottom strip. | "Two market makers in a quote war: tens of thousands of cancels per simulated second. Latency stays flat because a cancel is a hash lookup plus an O(1) unlink, whatever the size of the queue." |
| 6:45 | Press **B** (benchmark view). | "Same book, three price-level containers swapped at compile time. On the wide book with 9,000 levels per side the flat array does 6.2 million messages per second, the red-black tree 3.0, the skip list 2.0: same big-O for tree and skip list, but the flat array has no pointer chasing and uses the cache well. On the cancel-heavy workload all three are identical, because a cancel never touches the level structure. The Fenwick FOK check is about 100x faster than walking the levels for a fat-finger order on the wide book." |
| 7:30 | **Esc**, press **R** to restart a scenario and show it plays out identically. Then, in a terminal, run `./build/verify/es_tests scenario` and show the golden-hash tests pass (the UI does not show the log hash yet; add it to the stats strip if time allows). | "The engine is deterministic: one seeded generator, integer prices, no wall clock. The same seed gives a byte-identical event log, and the test suite checks a hash of each preset. That is also how we tested it: a simple reference engine with sorted vectors processes the same random stream, and we compare every event, a million events per run." |

## If something goes wrong

- Restart the scenario with **R** (every preset starts from a clean state in under a second).
- If the browser fails, play the screen recording (spec 6.5).
- If asked "how do you know it is correct?": differential test against `reference/`, oracle
  tests per structure (1M random ops each), invariants after every event, golden hashes. See
  `docs/report.md`, section "Verification".
