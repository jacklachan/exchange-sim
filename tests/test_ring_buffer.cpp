// SPSC ring buffer: single-thread oracle (1M ops vs std::queue) and a real two-thread stress
// test (tens of millions of items; order and count checked). ThreadSanitizer is not available
// with MinGW; on Linux configure with -DES_TSAN=ON and run this test (see docs/PROGRESS.md).
#include <queue>
#include <thread>

#include "engine/ds/ring_buffer.hpp"
#include "engine/market/command.hpp"
#include "engine/sim/rng.hpp"
#include "tests/framework/test.hpp"

using namespace es;

TEST_CASE("oracle: SPSC ring single-threaded vs std::queue (1M ops)") {
    SpscRing<uint64_t> r(64);
    std::queue<uint64_t> o;
    Rng rng(8);
    int bad = 0;
    uint64_t next = 0;
    for (int op = 0; op < 1'000'000; ++op) {
        if (rng.chance(((op / 1000) % 2) ? 70 : 30)) {
            bool pushed = r.tryPush(next);
            if (pushed != (o.size() < r.capacity())) ++bad;
            if (pushed) o.push(next);
            ++next;
        } else {
            uint64_t v;
            bool popped = r.tryPop(v);
            if (popped != !o.empty()) ++bad;
            if (popped) { if (v != o.front()) ++bad; o.pop(); }
        }
        if (r.sizeApprox() != o.size()) ++bad;
    }
    CHECK_EQ(bad, 0);
    CHECK_EQ(r.capacity(), 64u);
}

TEST_CASE("SPSC ring: two-thread stress, 20M items in order") {
    constexpr uint64_t N = 20'000'000;
    SpscRing<uint64_t> r(1024);
    uint64_t received = 0, outOfOrder = 0, sum = 0;
    std::thread consumer([&] {
        uint64_t expect = 0, v;
        while (expect < N) {
            if (r.tryPop(v)) {
                if (v != expect) ++outOfOrder;
                sum += v;
                ++expect;
            }
        }
        received = expect;
    });
    std::thread producer([&] {
        for (uint64_t i = 0; i < N;) if (r.tryPush(i)) ++i;
    });
    producer.join();
    consumer.join();
    CHECK_EQ(received, N);
    CHECK_EQ(outOfOrder, 0u);
    CHECK_EQ(sum, N * (N - 1) / 2);
    uint64_t v;
    CHECK(!r.tryPop(v));
}

TEST_CASE("SPSC ring: two-thread stress with 56-byte Command payloads (2M items)") {
    constexpr uint32_t N = 2'000'000;
    SpscRing<Command> r(256);
    uint32_t bad = 0;
    std::thread consumer([&] {
        Command c;
        for (uint32_t i = 0; i < N;) {
            if (!r.tryPop(c)) continue;
            // Every field must arrive intact (no torn or reordered writes).
            if (c.qty != i || c.orderId != (uint64_t)i * 3 || c.value != -(int64_t)i || c.account != (i ^ 0xABCD)) ++bad;
            ++i;
        }
    });
    for (uint32_t i = 0; i < N;) {
        Command c{};
        c.qty = i; c.orderId = (uint64_t)i * 3; c.value = -(int64_t)i; c.account = i ^ 0xABCD;
        if (r.tryPush(c)) ++i;
    }
    consumer.join();
    CHECK_EQ(bad, 0u);
}
