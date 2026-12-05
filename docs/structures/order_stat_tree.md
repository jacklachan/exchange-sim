# Order-statistic tree (leaderboard rank)

File: `engine/ds/order_stat_tree.hpp` (class `OrderStatTree`). Used in
`engine/sim/simulation.cpp` for the leaderboard (`Simulation::leaderboard`, `humanRank`).

## What it does

Keeps all accounts sorted by P&L (highest first) and answers, in O(log n):

- `rank(id)`: what place is this account in? (the human's rank on screen)
- `kth(k)`: which account is in place k? (the top-N list)
- `set(id, score)`: an account's P&L changed (erase + re-insert).

## Why this structure

A sorted array gives rank by binary search but costs O(n) per update. A plain balanced tree gives
sorted order but finding "how many are ahead of me" means counting nodes, O(n). Adding **one
field per node, the size of its subtree**, lets the tree count without visiting: at each step you
know how many nodes are in the left subtree. This is the CLRS "augmenting data structures"
example (chapter 14).

## Complexity

| Operation | Cost |
|-----------|------|
| `set` (insert or move) | O(log n) |
| `erase` | O(log n) |
| `rank` | O(log n) |
| `kth` | O(log n) |
| memory | one node per id (score, 3 links, size, colour) |

## Implementation notes

- It is a red-black tree (same case analysis as `rb_tree.hpp`) written separately because
  `rb_tree.hpp` is intrusive and keyed by `priceTicks`, while this one is keyed by
  `(score descending, id ascending)` and stores nodes by **index**: node index = id + 1, index 0 is
  the black nil sentinel with size 0. Ties on score rank the lower id first, so ranks are
  deterministic.
- **Keeping sizes right**:
  - `set`: every node passed on the way down gains one descendant (`++size`).
  - `erase`: before unlinking, subtract 1 on the path from the physically removed node's parent to
    the root; if z's successor y takes z's place, y takes z's size.
  - rotations: `rotateLeft(x)` sets `y.size = x.size` (y now covers exactly what x covered), then
    recomputes x from its children (`fix(x)`). Rotations are the only other place sizes change.
- `rank(id)`: start with size(left) + 1 at the node; walk up, and every time you come from a
  right child, add the parent's left subtree size + 1 (the parent and everything left of it rank
  ahead).
- `kth(k)`: at each node let l = size(left). k == l+1: this node. k <= l: go left. Else go right
  with k -= l + 1.
- `checkProperties()` verifies RB rules, BST order, parent links and **every** subtree size.
- Oracle test: `tests/test_oracles_phase6.cpp` "order-statistic tree vs sorted vector (1M ops)".
  Mutation check from PROGRESS.md: removing a size fix in a rotation makes it fail.

## Worked example

Accounts (id: P&L): A = 0: 500, B = 1: 300, C = 2: 900, D = 3: 300. Inserted in id order.

1. A: root, black, size 1.
2. B (300): ranks after A (lower score), goes right. Red, parent black: fine. A.size = 2.
3. C (900): ranks before A, goes left. Red. A.size = 3.
4. D (300): after A (go right, A.size = 4); vs B: same score, id 3 > 1 so D ranks after B
   (go right, B.size = 2). D is red under red B, uncle C is red: case 1 recolour (B, C black,
   A red, then the root goes back to black). No rotation.

Final tree (size in brackets), in-order = rank order C, A, B, D:

            A(500) [4]
           /          \
       C(900) [1]    B(300) [2]
                          \
                         D(300) [1]

**rank(D)**: at D, r = size(D.left) + 1 = 0 + 1 = 1. D is B's right child: r += size(B.left) + 1
= 0 + 1, r = 2. B is A's right child: r += size(A.left) + 1 = 1 + 1, r = **4**. A is the root, stop.
D is 4th. Correct: C, A, B are ahead (B ties on score but has the lower id).

**kth(3)**: at A, l = size(C) = 1. k = 3 > l + 1 = 2, so go right with k = 3 - 2 = 1. At B, l = 0,
k = 1 = l + 1: answer **B**. Correct.

Each query visited at most the height of the tree (3 nodes), never all four accounts.
