// Persistent segment tree over price ticks 1..n: depth per tick, with every old version kept.
//
// A version is just a root index. update(root, tick, delta) never changes an existing node: it
// copies the O(log n) nodes on the path from the root to that tick and points the copies at the
// untouched (shared) subtrees of the old version. So a new version costs ~log2(n)+1 nodes
// (13 for 4096 ticks) and every old root still describes its book exactly. Node 0 is the shared
// all-zero tree (its children are itself), so root 0 is the empty book.
//
// Used by time travel (spec 5.8): one tree per book side, a new version per depth change.
#pragma once
#include <cstdint>
#include <utility>
#include <vector>

namespace es {

class PersistentSegTree {
public:
    explicit PersistentSegTree(int n = 1) : n_(n) { clear(); }

    int ticks() const { return n_; }
    size_t nodeCount() const { return nodes_.size(); }
    void clear() { nodes_.assign(1, Node{0, 0, 0}); }

    // New version = old version with `delta` added at `tick`. Returns the new root.
    int32_t update(int32_t root, int tick, int64_t delta) { return upd(root, 1, n_, tick, delta); }

    int64_t at(int32_t root, int tick) const {
        int lo = 1, hi = n_;
        while (lo < hi) {  // walk down to the leaf
            int mid = lo + (hi - lo) / 2;
            if (tick <= mid) { root = nodes_[root].l; hi = mid; }
            else { root = nodes_[root].r; lo = mid + 1; }
        }
        return nodes_[root].sum;
    }
    int64_t total(int32_t root) const { return nodes_[root].sum; }

    // Up to k non-zero ticks as (tick, depth): highest first if `descending` (bids), else lowest
    // first (asks). Zero subtrees are skipped whole, so this is O(k log n).
    void levels(int32_t root, bool descending, size_t k, std::vector<std::pair<int32_t, int64_t>>& out) const {
        out.clear();
        collect(root, 1, n_, descending, k, out);
    }

private:
    struct Node { int32_t l, r; int64_t sum; };  // 16 bytes

    int32_t upd(int32_t x, int lo, int hi, int tick, int64_t delta) {
        Node copy = nodes_[x];  // copy by value: push_back below may move the vector
        copy.sum += delta;
        if (lo < hi) {
            int mid = lo + (hi - lo) / 2;
            if (tick <= mid) copy.l = upd(copy.l, lo, mid, tick, delta);
            else copy.r = upd(copy.r, mid + 1, hi, tick, delta);
        }
        nodes_.push_back(copy);
        return (int32_t)nodes_.size() - 1;
    }

    void collect(int32_t x, int lo, int hi, bool desc, size_t k, std::vector<std::pair<int32_t, int64_t>>& out) const {
        if (out.size() >= k || nodes_[x].sum == 0) return;
        if (lo == hi) { out.push_back({lo, nodes_[x].sum}); return; }
        int mid = lo + (hi - lo) / 2;
        if (desc) { collect(nodes_[x].r, mid + 1, hi, desc, k, out); collect(nodes_[x].l, lo, mid, desc, k, out); }
        else { collect(nodes_[x].l, lo, mid, desc, k, out); collect(nodes_[x].r, mid + 1, hi, desc, k, out); }
    }

    int n_;
    std::vector<Node> nodes_;
};

}  // namespace es
