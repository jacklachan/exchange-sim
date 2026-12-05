// Native-only: a real two-thread gateway. The producer (client/bot thread) posts Commands into
// an SPSC ring; one matching thread pops them and applies them to the Exchange in order.
// All Exchange state is touched by the matching thread only, so results are exactly the same
// as applying the commands on one thread (the determinism test checks the log hash).
// This is the only file in engine/ allowed to use <thread> (not compiled for WASM).
#pragma once
#include <atomic>
#include <thread>

#include "engine/ds/ring_buffer.hpp"
#include "engine/market/exchange.hpp"

namespace es {

class ThreadedGateway {
public:
    explicit ThreadedGateway(Exchange& ex, size_t ringCapacity = 1 << 14)
        : ex_(ex), ring_(ringCapacity), worker_([this] { run(); }) {}
    ~ThreadedGateway() { stop(); }
    ThreadedGateway(const ThreadedGateway&) = delete;
    ThreadedGateway& operator=(const ThreadedGateway&) = delete;

    // Producer thread only. Spins (yielding) while the ring is full: back-pressure.
    void post(const Command& c) {
        while (!ring_.tryPush(c)) std::this_thread::yield();
    }

    // Drains everything already posted, then joins the matching thread.
    void stop() {
        done_.store(true, std::memory_order_release);
        if (worker_.joinable()) worker_.join();
    }

private:
    void run() {
        Command c;
        for (;;) {
            if (ring_.tryPop(c)) { ex_.apply(c); continue; }
            if (done_.load(std::memory_order_acquire)) {
                while (ring_.tryPop(c)) ex_.apply(c);  // posts finished before done_ was set
                return;
            }
            std::this_thread::yield();
        }
    }

    Exchange& ex_;
    SpscRing<Command> ring_;
    std::atomic<bool> done_{false};
    std::thread worker_;  // last member: starts after the ring exists
};

}  // namespace es
