// Binary heap of pointers with position tracking (used for stop orders).
// Each element stores its own array index in `heapIdx`, which makes "remove this element"
// O(log S): swap it with the last element, shrink, then sift the moved element up or down.
// That is what lets a pending stop be cancelled by id. Before(a, b) == "a belongs above b",
// so a min-heap on trigger price for buy stops and a max-heap for sell stops are the same code.
#pragma once
#include <cstdint>
#include <vector>

#include "engine/ds/trace.hpp"

namespace es {

template <class T, class Before, class Trace = NoTrace>
class PtrHeap {
public:
    bool empty() const { return a_.empty(); }
    size_t size() const { return a_.size(); }
    T* top() const { return a_.front(); }
    T* at(size_t i) const { return a_[i]; }
    Trace& tracer() { return trace_; }

    void push(T* x) {
        a_.push_back(x);
        x->heapIdx = (int32_t)a_.size() - 1;
        siftUp(a_.size() - 1);
    }

    T* pop() {
        T* t = a_.front();
        remove(t);
        return t;
    }

    void remove(T* x) {
        size_t i = (size_t)x->heapIdx;
        size_t last = a_.size() - 1;
        if (i != last) swapAt(i, last);
        a_.pop_back();
        x->heapIdx = -1;
        if (i < a_.size()) { siftUp(i); siftDown(i); }  // the moved element may go either way
    }

    // Heap property + every element knows its index.
    bool check() const {
        for (size_t i = 0; i < a_.size(); ++i) {
            if (a_[i]->heapIdx != (int32_t)i) return false;
            if (i > 0 && before_(a_[i], a_[(i - 1) / 2])) return false;
        }
        return true;
    }

private:
    void swapAt(size_t i, size_t j) {
        if constexpr (Trace::enabled) trace_.heapSwap((int)i, (int)j);
        T* t = a_[i]; a_[i] = a_[j]; a_[j] = t;
        a_[i]->heapIdx = (int32_t)i;
        a_[j]->heapIdx = (int32_t)j;
    }
    void siftUp(size_t i) {
        while (i > 0) {
            size_t p = (i - 1) / 2;
            if (!before_(a_[i], a_[p])) break;
            swapAt(i, p);
            i = p;
        }
    }
    void siftDown(size_t i) {
        for (;;) {
            size_t l = 2 * i + 1, r = l + 1, best = i;
            if (l < a_.size() && before_(a_[l], a_[best])) best = l;
            if (r < a_.size() && before_(a_[r], a_[best])) best = r;
            if (best == i) break;
            swapAt(i, best);
            i = best;
        }
    }

    std::vector<T*> a_;
    [[no_unique_address]] Before before_{};
    [[no_unique_address]] Trace trace_{};
};

}  // namespace es
