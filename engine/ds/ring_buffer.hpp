// Single-producer single-consumer lock-free ring buffer (gateway thread -> matching thread).
// Only the producer writes tail_, only the consumer writes head_. The release-store of tail_
// publishes the slot contents to the consumer's acquire-load (and vice versa for head_), so no
// locks are needed. Indices grow forever and are masked into a power-of-two array; tail - head
// is the fill level. head_ and tail_ sit on separate cache lines to avoid false sharing.
// The structure itself uses no threads, so it also compiles to WASM.
#pragma once
#include <atomic>
#include <cstddef>
#include <vector>

namespace es {

template <class T>
class SpscRing {
public:
    explicit SpscRing(size_t capacity = 1024) : buf_(roundUpPow2(capacity)), mask_(buf_.size() - 1) {}
    size_t capacity() const { return buf_.size(); }

    bool tryPush(const T& v) {  // producer only
        size_t t = tail_.load(std::memory_order_relaxed);
        if (t - cachedHead_ == buf_.size()) {  // looks full: refresh our view of head
            cachedHead_ = head_.load(std::memory_order_acquire);
            if (t - cachedHead_ == buf_.size()) return false;
        }
        buf_[t & mask_] = v;
        tail_.store(t + 1, std::memory_order_release);
        return true;
    }

    bool tryPop(T& out) {  // consumer only
        size_t h = head_.load(std::memory_order_relaxed);
        if (h == cachedTail_) {  // looks empty: refresh our view of tail
            cachedTail_ = tail_.load(std::memory_order_acquire);
            if (h == cachedTail_) return false;
        }
        out = buf_[h & mask_];
        head_.store(h + 1, std::memory_order_release);
        return true;
    }

    size_t sizeApprox() const { return tail_.load(std::memory_order_acquire) - head_.load(std::memory_order_acquire); }

private:
    static size_t roundUpPow2(size_t n) { size_t c = 2; while (c < n) c <<= 1; return c; }

    std::vector<T> buf_;
    size_t mask_;
    alignas(64) std::atomic<size_t> head_{0};
    size_t cachedTail_ = 0;  // consumer-private copy of tail_
    alignas(64) std::atomic<size_t> tail_{0};
    size_t cachedHead_ = 0;  // producer-private copy of head_
};

}  // namespace es
