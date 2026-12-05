// Structure-trace hook for the phase-8 inspector. Structures take a Trace type parameter and
// call it under `if constexpr (Trace::enabled)`, so with the default NoTrace the calls compile
// away completely (zero cost when off). A recording tracer only needs the same members.
#pragma once
#include <cstdint>

namespace es {

struct NoTrace {
    static constexpr bool enabled = false;
    void rbRotate(int32_t /*pivotKey*/, bool /*left*/) {}
    void rbRecolor(int32_t /*key*/, bool /*red*/) {}
    void fenwickTouch(int /*index*/) {}
    void heapSwap(int /*i*/, int /*j*/) {}
};

}  // namespace es
