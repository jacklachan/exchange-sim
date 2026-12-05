// Object pool with an intrusive free list: orders and price levels are recycled instead of
// new/delete on every message, so the hot path never calls malloc once the pool is warm.
// Memory is grabbed in chunks that never move, so pointers to live objects stay valid.
#pragma once
#include <cstddef>
#include <memory>
#include <new>
#include <type_traits>
#include <utility>
#include <vector>

namespace es {

template <class T, size_t ChunkSize = 4096>
class ObjectPool {
    // Live objects are not destroyed when the pool dies, so keep T trivially destructible.
    static_assert(std::is_trivially_destructible_v<T>);
    // A free slot reuses the object's own bytes to store the next-free pointer.
    union Slot {
        Slot* nextFree;
        alignas(T) unsigned char storage[sizeof(T)];
    };

public:
    ObjectPool() = default;
    ObjectPool(const ObjectPool&) = delete;
    ObjectPool& operator=(const ObjectPool&) = delete;

#if defined(ES_NO_POOL)  // benchmark-only build (bench/es_bench_nopool): plain new/delete, to measure what the pool saves
    template <class... Args>
    T* alloc(Args&&... args) { ++live_; return new T(std::forward<Args>(args)...); }
    void free(T* p) { --live_; delete p; }
#else
    template <class... Args>
    T* alloc(Args&&... args) {
        if (!free_) grow();
        Slot* s = free_;
        free_ = s->nextFree;
        ++live_;
        return ::new (static_cast<void*>(s->storage)) T(std::forward<Args>(args)...);
    }

    void free(T* p) {
        p->~T();
        Slot* s = reinterpret_cast<Slot*>(p);
        s->nextFree = free_;
        free_ = s;
        --live_;
    }
#endif

    size_t live() const { return live_; }
    size_t capacity() const { return chunks_.size() * ChunkSize; }

private:
    void grow() {
        chunks_.push_back(std::make_unique<Slot[]>(ChunkSize));
        Slot* c = chunks_.back().get();
        for (size_t i = ChunkSize; i-- > 0;) { c[i].nextFree = free_; free_ = &c[i]; }
    }

    std::vector<std::unique_ptr<Slot[]>> chunks_;
    Slot* free_ = nullptr;
    size_t live_ = 0;
};

}  // namespace es
