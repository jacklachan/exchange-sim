# Open-addressing hash map (order id -> Order*)

File: `engine/ds/hash_map.hpp` (class `HashMap<V>`). Used as `byId_` in
`engine/book/order_book.hpp` (one per book).

## What it does

Given an order id, find the `Order*` in O(1) expected time. Every cancel and modify starts with
this lookup; every resting order and pending stop is in the map.

## Why this structure

- A balanced tree would give O(log N) lookups; a hash map gives O(1) expected.
- **Open addressing with linear probing** stores every entry in one flat array of
  `{key, value}` slots. A collision just tries the next slot. Neighbouring slots are usually on
  the same cache line, so a lookup is typically one cache miss. Chained hashing would follow a
  pointer per bucket entry.
- **Backward-shift deletion** instead of tombstones: tombstones ("deleted" markers) pile up under
  heavy cancel traffic and make every later lookup scan further. Backward shift keeps the table
  exactly as if the deleted key had never been inserted.

## Complexity

| Operation | Expected | Worst case |
|-----------|----------|-----------|
| `find` | O(1) | O(N) (all keys in one probe run; very unlikely with the mixer below) |
| `insert` | O(1) amortised | O(N) when it rehashes (doubling) |
| `erase` | O(1) | O(length of the probe run) |
| memory | 16 bytes per slot, at most 70% full | |

## Implementation notes

- Capacity is a power of two, so `index & mask_` replaces `% capacity`.
- `home(key)` runs the splitmix64 finaliser over the id. Order ids are sequential (1, 2, 3, ...);
  without mixing they would fill consecutive slots and create one long probe run.
- `kEmpty = ~0` marks an empty slot, so that id is reserved (ids start at 1 and never get there).
- `insert` rehashes to double the capacity when the load would pass 70%.
- `erase`: after emptying slot i, walk forward through the run. An entry at slot j whose home is
  h may move back into the hole only if the hole is between h and j (cyclically); the test
  `((j - h) & mask) >= ((j - i) & mask)` says exactly that. Then the hole moves to j and the walk
  continues until an empty slot.
- Iteration order of the map never affects output (determinism rule): the engine only does
  lookups by id, never "for each entry" on the hot path.
- Oracle test: `tests/test_oracles.cpp`, "open-addressing hash map vs std::unordered_map (1M ops)".

## Worked example: insert three keys, delete the first

Capacity 8 (mask 7). Suppose (made-up numbers, to keep it readable) `home(a) = 3`,
`home(b) = 3`, `home(c) = 4`.

    insert a: slot 3 empty                     -> a at 3
    insert b: slot 3 taken, try 4              -> b at 4
    insert c: slot 4 taken (by b), try 5       -> c at 5

    slot:  0  1  2  3  4  5  6  7
           .  .  .  a  b  c  .  .

`find(c)` starts at 4, sees b, moves to 5, finds c.

**erase(a).** Found at i = 3; slot 3 is now a hole.

- j = 4 holds b, home h = 3. (j - h) = 1, (j - i) = 1, 1 >= 1, so b moves into slot 3. Hole is now 4.
- j = 5 holds c, home h = 4. (j - h) = 1, (j - i) = (5 - 4) = 1, 1 >= 1, so c moves into slot 4.
  Hole is now 5.
- j = 6 is empty: stop and clear slot 5.

        slot:  0  1  2  3  4  5  6  7
               .  .  .  b  c  .  .  .

Every remaining key is still reachable from its home without crossing an empty slot.
If c's home had been 5 instead, then (j - h) = 0 < (j - i) = 1 and c would have stayed put
(moving it in front of its home would make it unreachable).

With tombstones, slot 3 would hold a "deleted" marker forever (until a rehash) and every lookup
for b or c would step over it.

## Alternatives considered

`std::unordered_map` is banned in `engine/` (its node allocations and iteration order); robin
hood hashing would bound probe lengths further but adds a distance field and more code.
