// Structure-trace hook for the inspector. Structures take a Trace type parameter and call it
// under `if constexpr (Trace::enabled)`, so with the default NoTrace the calls compile away
// completely (zero cost when off).
//
// RecordingTrace is the "on" version: each structure instance carries a small tag (symbol +
// which structure it is, set by the order book) and appends TraceRecords to the global sink
// gTraceSink while it is non-null. The simulation points gTraceSink at its buffer only while
// stepping with the inspector open, so even a traced build records nothing otherwise.
// The engine is single-threaded, so one global sink is enough (WASM runs it in one worker).
#pragma once
#include <cstdint>
#include <vector>

namespace es {

struct NoTrace {
    static constexpr bool enabled = false;
    void rbRotate(int32_t /*pivotKey*/, bool /*left*/) {}
    void rbRecolor(int32_t /*key*/, bool /*red*/) {}
    void fenwickTouch(int /*index*/) {}
    void heapSwap(int /*i*/, int /*j*/) {}
};

enum class TraceOp : uint8_t {
    RbRotateLeft = 0,   // a = key of the node rotated down (the pivot's parent before the rotation)
    RbRotateRight = 1,  // a = same
    RbRecolor = 2,      // a = key, b = 1 if now red, 0 if black
    FenwickTouch = 3,   // a = tree index visited (by add, prefix or the lowerBound descent)
    HeapSwap = 4,       // a, b = the two array positions swapped
};
enum class TraceStruct : uint8_t {
    BidTree = 0, AskTree = 1,              // price-level red-black trees
    BidVisible = 2, AskVisible = 3,        // Fenwick: visible depth (FOK, sweep)
    BidTotal = 4, AskTotal = 5,            // Fenwick: total depth incl. hidden (auction)
    BuyStops = 6, SellStops = 7,           // stop heaps
};

struct TraceRecord {   // 12 bytes, plain data so it can be copied straight into JS memory
    uint8_t op;        // TraceOp
    uint8_t structure; // TraceStruct
    uint16_t symbol;
    int32_t a, b;
};
static_assert(sizeof(TraceRecord) == 12);

inline std::vector<TraceRecord>* gTraceSink = nullptr;

struct RecordingTrace {
    static constexpr bool enabled = true;
    uint16_t symbol = 0;
    uint8_t structure = 0;

    void rbRotate(int32_t key, bool left) { put(left ? TraceOp::RbRotateLeft : TraceOp::RbRotateRight, key, 0); }
    void rbRecolor(int32_t key, bool red) { put(TraceOp::RbRecolor, key, red ? 1 : 0); }
    void fenwickTouch(int index) { put(TraceOp::FenwickTouch, index, 0); }
    void heapSwap(int i, int j) { put(TraceOp::HeapSwap, i, j); }

private:
    void put(TraceOp op, int32_t a, int32_t b) {
        if (gTraceSink) gTraceSink->push_back(TraceRecord{(uint8_t)op, structure, symbol, a, b});
    }
};

}  // namespace es
