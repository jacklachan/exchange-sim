// Segment tree over candles: OHLC + volume of any range of time buckets in O(log N).
//
// Iterative, bottom-up layout: leaves live at t_[cap .. 2cap), node i covers its children
// 2i and 2i+1, so t_[1] is the whole range. set(i) rewrites one leaf and walks up (log N
// merges); query(l, r) climbs from both ends, keeping a left and a right partial result
// because the merge is NOT commutative (open comes from the left part, close from the right).
// The tree grows by doubling when a new bucket appears past the end (O(N) rebuild, amortised O(1)).
#pragma once
#include <algorithm>
#include <cstdint>
#include <vector>

namespace es {

struct Candle {
    int32_t open = 0, high = 0, low = 0, close = 0;
    uint64_t volume = 0;
    uint32_t trades = 0;
    uint8_t flags = 0;        // kHalted / kAuction, OR-ed over a range
    static constexpr uint8_t kHalted = 1, kAuction = 2;

    bool empty() const { return trades == 0 && flags == 0; }  // the identity element
    void addTrade(int32_t px, uint32_t qty) {
        if (trades == 0) open = high = low = px;
        high = std::max(high, px);
        low = std::min(low, px);
        close = px;
        volume += qty;
        ++trades;
    }
    // a then b in time. Buckets without trades contribute no prices.
    static Candle merge(const Candle& a, const Candle& b) {
        Candle c;
        if (a.trades == 0) c = b;
        else if (b.trades == 0) c = a;
        else c = {a.open, std::max(a.high, b.high), std::min(a.low, b.low), b.close, 0, 0, 0};
        c.volume = a.volume + b.volume;
        c.trades = a.trades + b.trades;
        c.flags = a.flags | b.flags;
        return c;
    }
    bool operator==(const Candle&) const = default;
};

// T needs a default constructor that is the identity and `static T merge(const T&, const T&)`.
template <class T>
class SegmentTree {
public:
    size_t size() const { return n_; }
    const T& at(size_t i) const { return t_[cap_ + i]; }

    void set(size_t i, const T& v) {
        if (i >= cap_) grow(i + 1);
        if (i >= n_) n_ = i + 1;
        size_t p = cap_ + i;
        t_[p] = v;
        for (p >>= 1; p >= 1; p >>= 1) t_[p] = T::merge(t_[2 * p], t_[2 * p + 1]);
    }

    // Merge of elements l..r inclusive (identity if l > r).
    T query(size_t l, size_t r) const {
        T left{}, right{};
        if (l > r || l >= n_) return left;
        r = std::min(r, n_ - 1);
        for (size_t a = l + cap_, b = r + cap_ + 1; a < b; a >>= 1, b >>= 1) {
            if (a & 1) left = T::merge(left, t_[a++]);   // a is a right child: take it, step right
            if (b & 1) right = T::merge(t_[--b], right);  // b-1 is a left child: take it, step left
        }
        return T::merge(left, right);
    }

private:
    void grow(size_t need) {
        size_t cap = cap_ ? cap_ : 1;
        while (cap < need) cap *= 2;
        std::vector<T> t(2 * cap);
        for (size_t i = 0; i < n_; ++i) t[cap + i] = t_[cap_ + i];
        for (size_t p = cap - 1; p >= 1; --p) t[p] = T::merge(t[2 * p], t[2 * p + 1]);
        t_.swap(t);
        cap_ = cap;
    }

    std::vector<T> t_;
    size_t cap_ = 0, n_ = 0;
};

}  // namespace es
