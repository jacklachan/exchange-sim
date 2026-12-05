# Red-black tree of price levels

File: `engine/ds/rb_tree.hpp` (class `RbTree<Node, Trace>`). Used by `OrderBookT` in
`engine/book/order_book.hpp` as `bids_` and `asks_` (node type `RbLevel`).

## What it does

Each side of a book keeps one node per **price level** (all resting orders at one price), sorted
by price. The tree answers:

- `find(price)`: is there already a level at this price?
- `insert(node)` / `erase(node)`: a price level appears / disappears.
- `min()` / `max()`: best ask / best bid, in O(1) because they are cached.
- `next(node)` / `prev(node)`: walk outward from the best price (matching, auctions, the ladder).

## Why this structure

Prices arrive in any order and levels come and go all the time, so a sorted array would need
O(L) shifting per insert. A plain binary search tree can degrade into a linked list when prices
arrive in increasing order (which happens: a rising market adds asks above the old ones). A
red-black tree guarantees height <= 2 log2(L+1), so every operation stays O(log L), and the
cached min/max make the most common question ("what is the best price?") O(1).

It is **intrusive**: the left/right/parent pointers and the colour live inside the price level
itself (`struct RbLevel : PriceLevel`). The tree never allocates; levels come from the object pool.

## Complexity

| Operation | Cost | Notes |
|-----------|------|-------|
| `find` | O(log L) | ordinary BST descent |
| `insert` | O(log L) | descent + at most 2 rotations + O(log L) recolourings |
| `erase` | O(log L) | at most 3 rotations |
| `min` / `max` | O(1) | cached; updated in insert/erase |
| `next` / `prev` | O(log L) worst, O(1) amortised over a full walk | successor via parent links |
| memory | O(L) | 3 pointers + 1 bool per level |

L = number of price levels on that side.

## The rules (checked by `checkProperties()`)

1. Every node is red or black; the root is black; the nil sentinel is black.
2. A red node never has a red child.
3. Every path from a node down to nil has the same number of black nodes.

Rules 2 and 3 together mean the longest path (alternating red/black) is at most twice the
shortest (all black), which is where the height bound comes from.

## Implementation notes

- CLRS chapter 13 with one shared sentinel `nil_` (black) instead of null pointers, so the fixup
  code can read `x->parent` and colours without null checks. `nil_.parent` is reset after erase.
- `insert` (lines "new node is red"): a new node is coloured red, which never breaks rule 3 but
  may break rule 2. `insertFixup` repairs it with three cases (and their mirror images):
  - case 1, red uncle: recolour parent and uncle black, grandparent red, move up two levels;
  - case 2, black uncle and z is an "inner" child (zig-zag): rotate the parent to make it case 3;
  - case 3, black uncle and z is an "outer" child: recolour and rotate the grandparent. Done.
- `erase` splices out the node (or its in-order successor if it has two children, via
  `transplant`) and runs `eraseFixup` if a black node was removed (four cases).
- `min_`/`max_` are updated in `insert` by comparison and in `erase` **before** the structure
  changes (`min_ = next(z)`), so they never point at a freed node.
- Every rotation and recolour calls the `Trace` hook (`rbRotate`, `rbRecolor`). With `NoTrace`
  it compiles to nothing; with `RecordingTrace` the inspector can animate the exact steps.
- Oracle test: `tests/test_oracles.cpp`, "red-black tree vs std::set (1M ops)", runs
  `checkProperties()` throughout.

## Worked example: insert 100, 101, 102, 103 into an empty ask tree

Notation: `B` = black, `R` = red.

1. **Insert 100.** Tree empty, so 100 becomes the root. It is red on insert, then the last line
   of `insertFixup` recolours the root black.

        100B

2. **Insert 101.** 101 > 100, goes right. Its parent is black, nothing to fix.

        100B
           \
           101R

3. **Insert 102.** Goes right of 101. Now 101 (red) has a red child: rule 2 broken.
   Parent p = 101 is the **right** child of grandparent g = 100, so we are in the mirror branch.
   Uncle u = g->left = nil, which is black. z is the right child of p (outer child), so case 2 is
   skipped and we do **case 3**: p becomes black, g becomes red, `rotateLeft(100)`.

        before rotation        after rotateLeft(100)
        100R                        101B
           \                       /    \
           101B                 100R    102R
              \
              102R

   One rotation, tree height back to 2.

4. **Insert 103.** Goes right of 102. Parent 102 is red, uncle 100 is **red**: **case 1**.
   Recolour 100 and 102 black, 101 red, and continue from z = 101. Its parent is nil (black), so
   the loop stops; the root is red, so it is recoloured black.

            101B
           /    \
        100B    102B
                   \
                   103R

   No rotation, just recolouring. Black height is 2 on every path (count 101 plus one more).

Check: `min()` = 100 (best ask), `max()` = 103, height 3 <= 2 log2(5) = 4.6. In the inspector,
step 3 shows one `rbRotate(100, left)` record and step 4 shows recolour records only.

**Zig-zag variant (case 2).** Insert 100, 105, 102: 102 is the *left* child of 105, which is the
right child of 100. Case 2 rotates right at 105 (now 100 -> 102 -> 105 in a straight line), then
case 3 recolours and rotates left at 100, giving root 102 (black) with children 100 and 105 (red).

## Alternatives considered

Skip list and flat array + bitset implement the same interface (`skip_list.md`,
`flat_levels.md`) and are compared in the benchmarks. An AVL tree would be slightly shallower but
does more rotations on erase; levels are erased about as often as they are inserted here.
