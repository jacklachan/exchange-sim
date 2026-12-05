// Intrusive doubly linked list: the FIFO queue of orders at one price level.
// "Intrusive" = the prev/next pointers live inside the element (Order), so there is no separate
// node allocation, and an element we already hold a pointer to (from the hash map) can be
// unlinked from the middle in O(1). Elements must have `T* prev; T* next;`.
#pragma once
#include <cstddef>

namespace es {

template <class T>
class IntrusiveList {
public:
    T* front() const { return head_; }
    T* back() const { return tail_; }
    bool empty() const { return head_ == nullptr; }
    size_t size() const { return size_; }

    void pushBack(T* x) {
        x->prev = tail_;
        x->next = nullptr;
        if (tail_) tail_->next = x; else head_ = x;
        tail_ = x;
        ++size_;
    }

    void remove(T* x) {  // O(1): patch the neighbours around x
        if (x->prev) x->prev->next = x->next; else head_ = x->next;
        if (x->next) x->next->prev = x->prev; else tail_ = x->prev;
        x->prev = x->next = nullptr;
        --size_;
    }

private:
    T* head_ = nullptr;
    T* tail_ = nullptr;
    size_t size_ = 0;
};

}  // namespace es
