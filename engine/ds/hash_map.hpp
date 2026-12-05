// Open-addressing hash map, uint64 key -> V (order id -> Order*).
// Linear probing in one flat array (cache friendly). Deletion uses backward-shift instead of
// tombstones: after removing a slot we pull later entries of the same probe run back, so lookups
// never have to skip dead slots and the table never degrades. Capacity is a power of two and
// doubles at 70% load. Key ~0 is reserved as the empty marker.
#pragma once
#include <cstdint>
#include <vector>

namespace es {

template <class V>
class HashMap {
public:
    static constexpr uint64_t kEmpty = ~0ull;

    explicit HashMap(size_t initialCapacity = 16) {
        size_t c = 16;
        while (c < initialCapacity) c <<= 1;
        slots_.assign(c, Slot{kEmpty, V{}});
        mask_ = c - 1;
    }

    V* find(uint64_t key) {
        for (size_t i = home(key);; i = (i + 1) & mask_) {
            if (slots_[i].key == key) return &slots_[i].val;
            if (slots_[i].key == kEmpty) return nullptr;
        }
    }
    const V* find(uint64_t key) const { return const_cast<HashMap*>(this)->find(key); }

    // Returns false (and changes nothing) if the key is already present.
    bool insert(uint64_t key, V val) {
        if ((size_ + 1) * 10 > slots_.size() * 7) rehash(slots_.size() * 2);
        size_t i = home(key);
        for (; slots_[i].key != kEmpty; i = (i + 1) & mask_)
            if (slots_[i].key == key) return false;
        slots_[i] = Slot{key, val};
        ++size_;
        return true;
    }

    bool erase(uint64_t key) {
        size_t i = home(key);
        for (;; i = (i + 1) & mask_) {
            if (slots_[i].key == kEmpty) return false;
            if (slots_[i].key == key) break;
        }
        // Backward shift: slot i is now a hole. Walk the rest of the run; an entry at j may move
        // into the hole only if its home is not cyclically inside (i, j].
        for (size_t j = (i + 1) & mask_; slots_[j].key != kEmpty; j = (j + 1) & mask_) {
            size_t h = home(slots_[j].key);
            if (((j - h) & mask_) >= ((j - i) & mask_)) {
                slots_[i] = slots_[j];
                i = j;
            }
        }
        slots_[i].key = kEmpty;
        --size_;
        return true;
    }

    size_t size() const { return size_; }
    size_t capacity() const { return slots_.size(); }

    template <class F>
    void forEach(F&& f) const {
        for (auto& s : slots_) if (s.key != kEmpty) f(s.key, s.val);
    }

private:
    struct Slot { uint64_t key; V val; };

    // splitmix64 finaliser: sequential order ids would otherwise cluster in one probe run.
    size_t home(uint64_t k) const {
        k ^= k >> 30; k *= 0xBF58476D1CE4E5B9ull;
        k ^= k >> 27; k *= 0x94D049BB133111EBull;
        k ^= k >> 31;
        return (size_t)k & mask_;
    }

    void rehash(size_t newCap) {
        std::vector<Slot> old;
        old.swap(slots_);
        slots_.assign(newCap, Slot{kEmpty, V{}});
        mask_ = newCap - 1;
        size_ = 0;
        for (auto& s : old) if (s.key != kEmpty) insert(s.key, s.val);
    }

    std::vector<Slot> slots_;
    size_t mask_ = 0;
    size_t size_ = 0;
};

}  // namespace es
