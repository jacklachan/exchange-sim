// Order-statistic tree: a red-black tree where every node also stores the size of its subtree.
// That one extra field answers the leaderboard questions in O(log n):
//   rank(id): 1 + (number of entries ranked above id)  -- walk up, adding left-subtree sizes
//   kth(k):   the entry at rank k                      -- walk down, comparing k with sizes
// Entries are (score, id); a higher score ranks first, equal scores rank by lower id, so the
// order is total and deterministic. One node per id (ids are small dense integers such as
// account numbers), stored by index in a vector: node index = id + 1, index 0 is the black nil
// sentinel with size 0. Updating a score = erase + re-insert.
//
// Size maintenance: insert adds 1 on the way down; erase subtracts 1 on the path above the node
// that is physically unlinked; a rotation recomputes the two nodes it moves.
#pragma once
#include <cstdint>
#include <vector>

namespace es {

class OrderStatTree {
public:
    OrderStatTree() : n_(1) {}  // nil

    size_t size() const { return sizeOf(root_); }
    bool contains(uint32_t id) const { return id + 1 < n_.size() && n_[id + 1].in; }
    int64_t score(uint32_t id) const { return n_[id + 1].score; }

    // Insert id with this score, or move it if it is already present.
    void set(uint32_t id, int64_t score) {
        if (contains(id)) erase(id);
        if (id + 1 >= n_.size()) n_.resize(id + 2);
        uint32_t z = id + 1;
        n_[z] = Node{score, kNil, kNil, kNil, 1, true, true};
        uint32_t y = kNil, x = root_;
        while (x != kNil) {  // standard BST descent; every node passed gains one descendant
            y = x;
            ++n_[x].size;
            x = before(z, x) ? n_[x].left : n_[x].right;
        }
        n_[z].parent = y;
        if (y == kNil) root_ = z;
        else if (before(z, y)) n_[y].left = z;
        else n_[y].right = z;
        insertFixup(z);
    }

    void erase(uint32_t id) {
        uint32_t z = id + 1;
        // y = the node that physically leaves its position (z itself, or z's successor).
        uint32_t y = (n_[z].left == kNil || n_[z].right == kNil) ? z : subtreeMin(n_[z].right);
        for (uint32_t p = n_[y].parent; p != kNil; p = n_[p].parent) --n_[p].size;
        bool yWasRed = n_[y].red;
        uint32_t x;
        if (n_[z].left == kNil) {
            x = n_[z].right;
            transplant(z, x);
        } else if (n_[z].right == kNil) {
            x = n_[z].left;
            transplant(z, x);
        } else {
            x = n_[y].right;
            if (n_[y].parent == z) {
                n_[x].parent = y;
            } else {
                transplant(y, n_[y].right);
                n_[y].right = n_[z].right;
                n_[n_[y].right].parent = y;
            }
            transplant(z, y);
            n_[y].left = n_[z].left;
            n_[n_[y].left].parent = y;
            n_[y].red = n_[z].red;
            n_[y].size = n_[z].size;  // y takes z's place (z's size already lost the removed node)
        }
        if (!yWasRed) eraseFixup(x);
        n_[z].in = false;
        n_[kNil].parent = kNil;
        n_[kNil].size = 0;
    }

    // 1-based rank of id (1 = best).
    uint32_t rank(uint32_t id) const {
        uint32_t x = id + 1;
        uint32_t r = sizeOf(n_[x].left) + 1;
        for (; x != root_; x = n_[x].parent)
            if (x == n_[n_[x].parent].right) r += sizeOf(n_[n_[x].parent].left) + 1;
        return r;
    }

    // id at 1-based rank k (k <= size()).
    uint32_t kth(uint32_t k) const {
        uint32_t x = root_;
        for (;;) {
            uint32_t l = sizeOf(n_[x].left);
            if (k == l + 1) return x - 1;
            if (k <= l) x = n_[x].left;
            else { k -= l + 1; x = n_[x].right; }
        }
    }

    int height() const { return heightOf(root_); }

    // RB properties, BST order, parent links and every subtree size.
    bool checkProperties() const {
        if (n_[kNil].red || n_[root_].red || n_[kNil].size != 0) return false;
        size_t in = 0;
        for (size_t i = 1; i < n_.size(); ++i) in += n_[i].in;
        uint32_t prev = kNil;
        return check(root_, kNil, prev) >= 0 && sizeOf(root_) == in;
    }

private:
    static constexpr uint32_t kNil = 0;
    struct Node {
        int64_t score = 0;
        uint32_t left = kNil, right = kNil, parent = kNil;
        uint32_t size = 0;
        bool red = false, in = false;
    };

    uint32_t sizeOf(uint32_t x) const { return n_[x].size; }
    bool before(uint32_t a, uint32_t b) const {
        return n_[a].score != n_[b].score ? n_[a].score > n_[b].score : a < b;
    }
    uint32_t subtreeMin(uint32_t x) const { while (n_[x].left != kNil) x = n_[x].left; return x; }
    void fix(uint32_t x) { n_[x].size = sizeOf(n_[x].left) + sizeOf(n_[x].right) + 1; }

    void rotateLeft(uint32_t x) {
        uint32_t y = n_[x].right;
        n_[x].right = n_[y].left;
        if (n_[y].left != kNil) n_[n_[y].left].parent = x;
        n_[y].parent = n_[x].parent;
        if (n_[x].parent == kNil) root_ = y;
        else if (x == n_[n_[x].parent].left) n_[n_[x].parent].left = y;
        else n_[n_[x].parent].right = y;
        n_[y].left = x;
        n_[x].parent = y;
        n_[y].size = n_[x].size;  // y now covers exactly what x covered
        fix(x);
    }
    void rotateRight(uint32_t x) {
        uint32_t y = n_[x].left;
        n_[x].left = n_[y].right;
        if (n_[y].right != kNil) n_[n_[y].right].parent = x;
        n_[y].parent = n_[x].parent;
        if (n_[x].parent == kNil) root_ = y;
        else if (x == n_[n_[x].parent].right) n_[n_[x].parent].right = y;
        else n_[n_[x].parent].left = y;
        n_[y].right = x;
        n_[x].parent = y;
        n_[y].size = n_[x].size;
        fix(x);
    }

    // Same case analysis as engine/ds/rb_tree.hpp (CLRS 13.3).
    void insertFixup(uint32_t z) {
        while (n_[n_[z].parent].red) {
            uint32_t p = n_[z].parent, g = n_[p].parent;
            bool pLeft = p == n_[g].left;
            uint32_t u = pLeft ? n_[g].right : n_[g].left;
            if (n_[u].red) {
                n_[p].red = n_[u].red = false;
                n_[g].red = true;
                z = g;
                continue;
            }
            if (z == (pLeft ? n_[p].right : n_[p].left)) {
                z = p;
                pLeft ? rotateLeft(z) : rotateRight(z);
            }
            n_[n_[z].parent].red = false;
            n_[n_[n_[z].parent].parent].red = true;
            pLeft ? rotateRight(n_[n_[z].parent].parent) : rotateLeft(n_[n_[z].parent].parent);
        }
        n_[root_].red = false;
    }

    void transplant(uint32_t u, uint32_t v) {
        if (n_[u].parent == kNil) root_ = v;
        else if (u == n_[n_[u].parent].left) n_[n_[u].parent].left = v;
        else n_[n_[u].parent].right = v;
        n_[v].parent = n_[u].parent;
    }

    // CLRS 13.4 cases 1-4, written once for both mirror images.
    void eraseFixup(uint32_t x) {
        while (x != root_ && !n_[x].red) {
            uint32_t p = n_[x].parent;
            bool xLeft = x == n_[p].left;
            auto near = [&](uint32_t w) { return xLeft ? n_[w].left : n_[w].right; };
            auto far = [&](uint32_t w) { return xLeft ? n_[w].right : n_[w].left; };
            auto rotToX = [&](uint32_t a) { xLeft ? rotateLeft(a) : rotateRight(a); };
            auto rotAway = [&](uint32_t a) { xLeft ? rotateRight(a) : rotateLeft(a); };
            uint32_t w = xLeft ? n_[p].right : n_[p].left;
            if (n_[w].red) {  // case 1
                n_[w].red = false;
                n_[p].red = true;
                rotToX(p);
                w = xLeft ? n_[p].right : n_[p].left;
            }
            if (!n_[near(w)].red && !n_[far(w)].red) {  // case 2
                n_[w].red = true;
                x = p;
            } else {
                if (!n_[far(w)].red) {  // case 3
                    n_[near(w)].red = false;
                    n_[w].red = true;
                    rotAway(w);
                    w = xLeft ? n_[p].right : n_[p].left;
                }
                n_[w].red = n_[p].red;  // case 4
                n_[p].red = false;
                n_[far(w)].red = false;
                rotToX(p);
                x = root_;
            }
        }
        n_[x].red = false;
    }

    int heightOf(uint32_t x) const {
        if (x == kNil) return 0;
        int l = heightOf(n_[x].left), r = heightOf(n_[x].right);
        return 1 + (l > r ? l : r);
    }
    // Black height, or -1 on any violation (order, links, colours, sizes).
    // `prev` = previous node in in-order, so the whole sequence must be strictly ordered.
    int check(uint32_t x, uint32_t parent, uint32_t& prev) const {
        if (x == kNil) return 1;
        const Node& a = n_[x];
        if (!a.in || a.parent != parent) return -1;
        if (a.red && (n_[a.left].red || n_[a.right].red)) return -1;
        if (a.size != sizeOf(a.left) + sizeOf(a.right) + 1) return -1;
        int l = check(a.left, x, prev);
        if (prev != kNil && !before(prev, x)) return -1;
        prev = x;
        int r = check(a.right, x, prev);
        if (l < 0 || r < 0 || l != r) return -1;
        return l + (a.red ? 0 : 1);
    }

    std::vector<Node> n_;
    uint32_t root_ = kNil;
};

}  // namespace es
