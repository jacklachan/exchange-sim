// Indexed priority queue: a binary heap over items 0..n-1 where an item's key can change.
//
// heap_[k] = item at heap position k; pos_[item] = its heap position (-1 = not in the heap).
// Keeping pos_ is what makes "update this item's key" O(log n): jump straight to the item,
// change the key, sift up or down. Used for top movers (key = |% change| per symbol) and for the
// simulation's bot scheduler (key = next wake time). Ties are broken by the smaller item id, so
// the order is fully deterministic.
#pragma once
#include <cstdint>
#include <functional>
#include <vector>

namespace es {

// Before(a, b) == "key a belongs above key b" (std::less -> min-heap, std::greater -> max-heap).
template <class Key, class Before = std::less<Key>>
class IndexedHeap {
public:
    explicit IndexedHeap(size_t n = 0) { resize(n); }
    void resize(size_t n) { pos_.resize(n, -1); key_.resize(n); }

    size_t capacity() const { return pos_.size(); }
    size_t size() const { return heap_.size(); }
    bool empty() const { return heap_.empty(); }
    bool contains(size_t item) const { return item < pos_.size() && pos_[item] >= 0; }
    size_t top() const { return heap_.front(); }
    const Key& key(size_t item) const { return key_[item]; }

    // Insert the item, or change its key if it is already in the heap.
    void set(size_t item, const Key& k) {
        if (item >= pos_.size()) resize(item + 1);
        key_[item] = k;
        if (pos_[item] < 0) {
            heap_.push_back((uint32_t)item);
            pos_[item] = (int32_t)heap_.size() - 1;
        }
        siftUp((size_t)pos_[item]);
        siftDown((size_t)pos_[item]);
    }

    void remove(size_t item) {
        size_t i = (size_t)pos_[item], last = heap_.size() - 1;
        if (i != last) swapAt(i, last);
        heap_.pop_back();
        pos_[item] = -1;
        if (i < heap_.size()) {  // the moved-in item may need to go either way
            uint32_t moved = heap_[i];
            siftUp(i);
            siftDown((size_t)pos_[moved]);
        }
    }

    size_t pop() { size_t t = top(); remove(t); return t; }

    // The k best items in order, without modifying the heap: best-first walk of the heap tree.
    // The next best item is always a child of one already taken, so we keep a small frontier.
    // O(k^2) with a linear frontier scan, fine for k <= ~20 (top-N lists in the UI).
    std::vector<uint32_t> topK(size_t k) const {
        std::vector<uint32_t> out, frontier;  // frontier holds heap positions
        if (!heap_.empty()) frontier.push_back(0);
        while (out.size() < k && !frontier.empty()) {
            size_t b = 0;
            for (size_t j = 1; j < frontier.size(); ++j)
                if (above(frontier[j], frontier[b])) b = j;
            uint32_t p = frontier[b];
            frontier[b] = frontier.back();
            frontier.pop_back();
            out.push_back(heap_[p]);
            for (uint32_t c = 2 * p + 1; c <= 2 * p + 2; ++c)
                if (c < heap_.size()) frontier.push_back(c);
        }
        return out;
    }

    bool check() const {  // heap property + positions consistent
        for (size_t i = 0; i < heap_.size(); ++i) {
            if (pos_[heap_[i]] != (int32_t)i) return false;
            if (i > 0 && above(i, (i - 1) / 2)) return false;
        }
        size_t in = 0;
        for (int32_t p : pos_) in += p >= 0;
        return in == heap_.size();
    }

private:
    // Heap position a should be above heap position b.
    bool above(size_t a, size_t b) const {
        uint32_t x = heap_[a], y = heap_[b];
        if (before_(key_[x], key_[y])) return true;
        if (before_(key_[y], key_[x])) return false;
        return x < y;
    }
    void swapAt(size_t i, size_t j) {
        uint32_t t = heap_[i]; heap_[i] = heap_[j]; heap_[j] = t;
        pos_[heap_[i]] = (int32_t)i;
        pos_[heap_[j]] = (int32_t)j;
    }
    void siftUp(size_t i) {
        while (i > 0 && above(i, (i - 1) / 2)) { swapAt(i, (i - 1) / 2); i = (i - 1) / 2; }
    }
    void siftDown(size_t i) {
        for (;;) {
            size_t l = 2 * i + 1, r = l + 1, best = i;
            if (l < heap_.size() && above(l, best)) best = l;
            if (r < heap_.size() && above(r, best)) best = r;
            if (best == i) return;
            swapAt(i, best);
            i = best;
        }
    }

    std::vector<uint32_t> heap_;
    std::vector<int32_t> pos_;
    std::vector<Key> key_;
    [[no_unique_address]] Before before_{};
};

}  // namespace es
