// Per-symbol circuit breaker (spec 5.6): min and max trade price over the last window
// (5 simulated minutes) from two monotonic deques. Trips when (max - min) / min > limit,
// checked in integers: (max - min) * 10000 > bps * min, so 4.99% does not trip and 5.01% does.
// An entry exactly `window` old is still inside the window.
#pragma once
#include <cstdint>

#include "engine/ds/monotonic_deque.hpp"

namespace es {

class CircuitBreaker {
public:
    CircuitBreaker(uint64_t windowNs, uint32_t bps) : windowNs_(windowNs), bps_(bps) {}

    // Record a trade; returns true if the window move now exceeds the limit.
    bool onTrade(uint64_t t, int32_t price) {
        lo_.push(t, price);
        hi_.push(t, price);
        uint64_t cutoff = t >= windowNs_ ? t - windowNs_ : 0;
        lo_.expire(cutoff);
        hi_.expire(cutoff);
        return (int64_t)(hi_.best() - lo_.best()) * 10000 > (int64_t)bps_ * lo_.best();
    }
    void reset() { lo_.clear(); hi_.clear(); }
    bool empty() const { return lo_.empty(); }
    int32_t windowMin() const { return lo_.best(); }
    int32_t windowMax() const { return hi_.best(); }

private:
    uint64_t windowNs_;
    uint32_t bps_;
    MonotonicDeque<false> lo_;
    MonotonicDeque<true> hi_;
};

}  // namespace es
