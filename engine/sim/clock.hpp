// Simulated clock: nanoseconds since session start. Only advanced explicitly, never read from the OS.
#pragma once
#include <cstdint>

namespace es {

inline constexpr uint64_t kNsPerSec = 1'000'000'000ull;

struct SimClock {
    uint64_t nowNs = 0;
    void advanceTo(uint64_t t) { if (t > nowNs) nowNs = t; }
};

}  // namespace es
