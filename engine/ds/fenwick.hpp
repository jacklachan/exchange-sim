// Fenwick (binary indexed) tree over price ticks 1..n: the depth index of one book side.
// tree[i] holds the sum of the last lowbit(i) ticks ending at i (lowbit(i) = i & -i), so
//   add(i, d):  walk i += lowbit(i)   (every node whose range covers i)
//   prefix(i):  walk i -= lowbit(i)   (e.g. 13 -> 12 -> 8 -> 0: three cells, not thirteen)
// both O(log P). lowerBound(q) finds the smallest tick t with prefix(t) >= q by descending from
// the highest power of two: that is how far a market order of q shares would sweep.
#pragma once
#include <cstdint>
#include <vector>

#include "engine/ds/trace.hpp"

namespace es {

template <class Trace = NoTrace>
class Fenwick {
public:
    explicit Fenwick(int n = 0) : n_(n), tree_(n + 1, 0) {
        top_ = 1;
        while (top_ * 2 <= n_) top_ *= 2;
    }

    int size() const { return n_; }
    Trace& tracer() { return trace_; }

    void add(int i, int64_t delta) {
        for (; i <= n_; i += i & -i) {
            if constexpr (Trace::enabled) trace_.fenwickTouch(i);
            tree_[i] += delta;
        }
    }

    int64_t prefix(int i) const {  // sum of ticks 1..i (i clamped to [0, n])
        if (i > n_) i = n_;
        int64_t s = 0;
        for (; i > 0; i -= i & -i) {
            if constexpr (Trace::enabled) trace_.fenwickTouch(i);
            s += tree_[i];
        }
        return s;
    }
    int64_t total() const { return prefix(n_); }
    int64_t suffix(int i) const { return total() - prefix(i - 1); }  // ticks i..n
    int64_t at(int i) const { return prefix(i) - prefix(i - 1); }

    // Smallest t with prefix(t) >= q (q >= 1), or n+1 if the total is below q.
    // Requires all point values to be non-negative (true for quantities).
    int lowerBound(int64_t q) const {
        int pos = 0;
        for (int step = top_; step > 0; step >>= 1) {
            if (pos + step <= n_ && tree_[pos + step] < q) {
                pos += step;
                q -= tree_[pos];
                if constexpr (Trace::enabled) trace_.fenwickTouch(pos);
            }
        }
        return pos + 1;
    }

    // Raw node array, for the invariant check (compare against a freshly built tree).
    const std::vector<int64_t>& raw() const { return tree_; }

    // O(n) construction from point values v[1..n] (v[0] ignored).
    static std::vector<int64_t> build(const std::vector<int64_t>& v) {
        std::vector<int64_t> t(v);
        int n = (int)t.size() - 1;
        for (int i = 1; i <= n; ++i) {
            int j = i + (i & -i);
            if (j <= n) t[j] += t[i];
        }
        return t;
    }

private:
    int n_;
    int top_;
    std::vector<int64_t> tree_;
    [[no_unique_address]] mutable Trace trace_{};
};

}  // namespace es
