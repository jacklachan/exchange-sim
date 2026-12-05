// Flat array of price levels indexed by tick, plus a two-level bitset of occupied ticks:
// drop-in alternative to RbTree behind the order book's level seam.
//
// Prices are bounded integer ticks, so slot_[tick] finds a level in O(1) with no comparisons.
// bits_ has one bit per tick; summary_ has one bit per 64-bit word of bits_ (set if the word is
// non-zero). next/prev find the nearest occupied tick with count-zero instructions: at most a
// few word scans for 4096 ticks (64 words, 1 summary word). Worse theory than a tree for sparse
// books (memory is O(P), not O(L)) but very cache friendly - the point of the benchmark.
// The arrays grow on demand, so the container needs no constructor argument.
#pragma once
#include <bit>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace es {

// Node must derive from PriceLevel (priceTicks >= 0).
template <class Node>
class FlatLevels {
public:
    using NodeType = Node;

    FlatLevels() = default;
    FlatLevels(const FlatLevels&) = delete;
    FlatLevels& operator=(const FlatLevels&) = delete;

    size_t size() const { return size_; }
    bool empty() const { return size_ == 0; }
    Node* min() const { return min_; }
    Node* max() const { return max_; }
    int height() const { return 1; }

    Node* find(int32_t key) const { return key >= 0 && (size_t)key < slot_.size() ? slot_[key] : nullptr; }
    Node* next(Node* x) const { return at(nextSet(x->priceTicks + 1)); }
    Node* prev(Node* x) const { return at(prevSet(x->priceTicks - 1)); }

    void insert(Node* z) {
        int32_t k = z->priceTicks;
        if ((size_t)k >= slot_.size()) {
            size_t n = slot_.size() ? slot_.size() : 64;
            while (n <= (size_t)k) n *= 2;
            slot_.resize(n, nullptr);
            bits_.resize(n / 64, 0);
            summary_.resize((bits_.size() + 63) / 64, 0);
        }
        slot_[k] = z;
        bits_[k >> 6] |= 1ull << (k & 63);
        summary_[k >> 12] |= 1ull << ((k >> 6) & 63);
        if (!min_ || k < min_->priceTicks) min_ = z;
        if (!max_ || k > max_->priceTicks) max_ = z;
        ++size_;
    }

    void erase(Node* z) {
        int32_t k = z->priceTicks;
        if (z == min_) min_ = next(z);  // before clearing the bit
        if (z == max_) max_ = prev(z);
        slot_[k] = nullptr;
        bits_[k >> 6] &= ~(1ull << (k & 63));
        if (!bits_[k >> 6]) summary_[k >> 12] &= ~(1ull << ((k >> 6) & 63));
        --size_;
    }

    // Slots, bits and summary agree; size and cached min/max are right.
    bool checkProperties() const {
        size_t n = 0;
        Node* lo = nullptr;
        Node* hi = nullptr;
        for (size_t t = 0; t < slot_.size(); ++t) {
            bool bit = (bits_[t >> 6] >> (t & 63)) & 1;
            if (bit != (slot_[t] != nullptr)) return false;
            if (slot_[t]) {
                if (slot_[t]->priceTicks != (int32_t)t) return false;
                if (!lo) lo = slot_[t];
                hi = slot_[t];
                ++n;
            }
        }
        for (size_t w = 0; w < bits_.size(); ++w)
            if (((summary_[w >> 6] >> (w & 63)) & 1) != (bits_[w] != 0)) return false;
        return n == size_ && lo == min_ && hi == max_;
    }

private:
    Node* at(int t) const { return t < 0 ? nullptr : slot_[t]; }

    // Lowest occupied tick >= from, or -1.
    int nextSet(int from) const {
        if (from < 0) from = 0;
        if ((size_t)from >= slot_.size()) return -1;
        size_t w = (size_t)from >> 6;
        uint64_t m = bits_[w] & (~0ull << (from & 63));
        if (m) return (int)(w * 64 + std::countr_zero(m));
        // Next non-zero word after w, from the summary.
        size_t sw = (w + 1) >> 6;
        if (w + 1 >= bits_.size()) return -1;
        uint64_t s = summary_[sw] & (~0ull << ((w + 1) & 63));
        for (;;) {
            if (s) {
                size_t word = sw * 64 + std::countr_zero(s);
                return (int)(word * 64 + std::countr_zero(bits_[word]));
            }
            if (++sw >= summary_.size()) return -1;
            s = summary_[sw];
        }
    }

    // Highest occupied tick <= from, or -1.
    int prevSet(int from) const {
        if (from < 0 || slot_.empty()) return -1;
        if ((size_t)from >= slot_.size()) from = (int)slot_.size() - 1;
        size_t w = (size_t)from >> 6;
        uint64_t m = bits_[w] & (~0ull >> (63 - (from & 63)));
        if (m) return (int)(w * 64 + 63 - std::countl_zero(m));
        if (w == 0) return -1;
        size_t pw = w - 1, sw = pw >> 6;
        uint64_t s = summary_[sw] & (~0ull >> (63 - (pw & 63)));
        for (;;) {
            if (s) {
                size_t word = sw * 64 + 63 - std::countl_zero(s);
                return (int)(word * 64 + 63 - std::countl_zero(bits_[word]));
            }
            if (sw == 0) return -1;
            s = summary_[--sw];
        }
    }

    std::vector<Node*> slot_;
    std::vector<uint64_t> bits_, summary_;
    Node* min_ = nullptr;
    Node* max_ = nullptr;
    size_t size_ = 0;
};

}  // namespace es
