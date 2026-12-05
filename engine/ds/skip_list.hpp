// Skip list of price levels: drop-in alternative to RbTree behind the order book's level seam
// (same find/insert/erase/min/max/next/prev/size/checkProperties interface, intrusive nodes).
//
// Level 0 is a sorted linked list of all nodes; each node also appears in levels 1..h-1, where
// h is random (each extra level with probability 1/2), so level i holds ~n/2^i nodes and a
// search drops down from the top skipping ~half the remaining nodes per level: O(log n)
// expected. A back pointer on level 0 gives O(1) prev(); min is head->fwd[0], max is cached.
// The coin flips use a private fixed-seed Rng: the shape never affects matching output.
#pragma once
#include <cstddef>
#include <cstdint>

#include "engine/sim/rng.hpp"

namespace es {

inline constexpr int kSkipMaxLevel = 16;  // plenty for 2^16 levels; ticks are bounded anyway

// Node must derive from PriceLevel and have: Node* fwd[kSkipMaxLevel]; Node* back; int height.
template <class Node>
class SkipList {
public:
    using NodeType = Node;

    SkipList() {
        for (auto& f : head_.fwd) f = nullptr;
        head_.height = kSkipMaxLevel;
    }
    SkipList(const SkipList&) = delete;
    SkipList& operator=(const SkipList&) = delete;

    size_t size() const { return size_; }
    bool empty() const { return size_ == 0; }
    Node* min() const { return head_.fwd[0]; }
    Node* max() const { return max_; }
    Node* next(Node* x) const { return x->fwd[0]; }
    Node* prev(Node* x) const { return x->back; }
    int height() const { return level_; }

    Node* find(int32_t key) const {
        const Node* x = &head_;
        for (int i = level_ - 1; i >= 0; --i)
            while (x->fwd[i] && x->fwd[i]->priceTicks < key) x = x->fwd[i];
        Node* c = x->fwd[0];
        return c && c->priceTicks == key ? c : nullptr;
    }

    void insert(Node* z) {
        Node* update[kSkipMaxLevel];
        predecessors(z->priceTicks, update);
        int h = 1;
        while (h < kSkipMaxLevel && (coin_.next() & 1)) ++h;
        for (int i = level_; i < h; ++i) update[i] = &head_;
        if (h > level_) level_ = h;
        z->height = h;
        for (int i = 0; i < kSkipMaxLevel; ++i) z->fwd[i] = nullptr;
        for (int i = 0; i < h; ++i) {
            z->fwd[i] = update[i]->fwd[i];
            update[i]->fwd[i] = z;
        }
        z->back = update[0] == &head_ ? nullptr : update[0];
        if (z->fwd[0]) z->fwd[0]->back = z; else max_ = z;
        ++size_;
    }

    void erase(Node* z) {
        Node* update[kSkipMaxLevel];
        predecessors(z->priceTicks, update);
        for (int i = 0; i < z->height; ++i) update[i]->fwd[i] = z->fwd[i];
        if (z->fwd[0]) z->fwd[0]->back = z->back; else max_ = z->back;
        while (level_ > 1 && !head_.fwd[level_ - 1]) --level_;
        --size_;
    }

    // Every level sorted and a sub-list of the one below; back links; size; cached max.
    bool checkProperties() const {
        size_t n = 0;
        const Node* last = nullptr;
        for (const Node* x = head_.fwd[0]; x; x = x->fwd[0]) {
            if (x->back != last || (last && last->priceTicks >= x->priceTicks)) return false;
            if (x->height < 1 || x->height > level_) return false;
            last = x;
            ++n;
        }
        if (n != size_ || last != max_) return false;
        for (int i = 1; i < kSkipMaxLevel; ++i) {
            const Node* below = head_.fwd[i - 1];
            for (const Node* x = head_.fwd[i]; x; x = x->fwd[i]) {
                if (x->height <= i) return false;
                while (below && below != x) below = below->fwd[i - 1];  // x must appear below too
                if (!below) return false;
            }
            if (i >= level_ && head_.fwd[i]) return false;
        }
        return true;
    }

private:
    // update[i] = last node on level i with key < `key` (head if none).
    void predecessors(int32_t key, Node** update) {
        Node* x = &head_;
        for (int i = level_ - 1; i >= 0; --i) {
            while (x->fwd[i] && x->fwd[i]->priceTicks < key) x = x->fwd[i];
            update[i] = x;
        }
    }

    Node head_{};  // sentinel: its fwd[] are the list heads
    Node* max_ = nullptr;
    int level_ = 1;  // levels in use
    size_t size_ = 0;
    Rng coin_{0x5EED};
};

}  // namespace es
