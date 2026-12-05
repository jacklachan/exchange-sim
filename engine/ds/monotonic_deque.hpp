// Monotonic deque over a time window: sliding-window minimum (or maximum) in amortised O(1).
// Entries are kept with prices strictly increasing from front to back (for the min version).
// A new price pops every back entry it beats: those can never be the minimum again, because the
// new entry is both smaller-or-equal and younger. Expired entries leave from the front.
// So the front is always the window minimum. Each entry is pushed and popped at most once.
// Storage is a hand-written circular buffer (the standard deque is banned in engine/).
#pragma once
#include <cstdint>
#include <vector>

namespace es {

template <bool IsMax>
class MonotonicDeque {
public:
    struct Entry { uint64_t t; int32_t p; };

    void push(uint64_t t, int32_t p) {
        while (size_ && (IsMax ? at(size_ - 1).p <= p : at(size_ - 1).p >= p)) --size_;
        if (size_ == buf_.size()) grow();
        at(size_) = Entry{t, p};
        ++size_;
    }
    // Drop entries older than cutoff (t < cutoff).
    void expire(uint64_t cutoff) {
        while (size_ && at(0).t < cutoff) { head_ = (head_ + 1) & (buf_.size() - 1); --size_; }
    }
    bool empty() const { return size_ == 0; }
    size_t size() const { return size_; }
    int32_t best() const { return at(0).p; }
    const Entry& front() const { return at(0); }
    void clear() { head_ = size_ = 0; }

private:
    Entry& at(size_t i) { return buf_[(head_ + i) & (buf_.size() - 1)]; }
    const Entry& at(size_t i) const { return buf_[(head_ + i) & (buf_.size() - 1)]; }
    void grow() {
        std::vector<Entry> n(buf_.empty() ? 16 : buf_.size() * 2);
        for (size_t i = 0; i < size_; ++i) n[i] = at(i);
        buf_.swap(n);
        head_ = 0;
    }
    std::vector<Entry> buf_;
    size_t head_ = 0, size_ = 0;
};

}  // namespace es
