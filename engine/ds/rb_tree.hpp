// Intrusive red-black tree keyed by `priceTicks` (CLRS chapter 13, with a sentinel nil node).
// Node needs: int32_t priceTicks; Node *left, *right, *parent; bool red.
// The tree never allocates: the caller owns nodes (from an ObjectPool) and links them in.
// Keys are unique (one node per price level). min()/max() are cached, so the best bid/ask is O(1).
//
// Red-black rules (checked by checkProperties): root is black; a red node has no red child;
// every root-to-nil path has the same number of black nodes. Together these keep height
// <= 2*log2(n+1), so insert/erase/find are O(log L).
#pragma once
#include <cstddef>
#include <cstdint>

#include "engine/ds/trace.hpp"

namespace es {

template <class Node, class Trace = NoTrace>
class RbTree {
public:
    using NodeType = Node;

    RbTree() {
        nil_.red = false;
        nil_.left = nil_.right = nil_.parent = &nil_;
        root_ = &nil_;
    }
    RbTree(const RbTree&) = delete;  // nodes point at our nil_, so the tree must not move
    RbTree& operator=(const RbTree&) = delete;

    size_t size() const { return size_; }
    bool empty() const { return size_ == 0; }
    Node* min() const { return min_; }  // nullptr when empty
    Node* max() const { return max_; }
    Node* root() const { return root_ == nil() ? nullptr : root_; }
    bool isNil(const Node* n) const { return n == &nil_; }

    Node* find(int32_t key) const {
        Node* x = root_;
        while (x != nil() && x->priceTicks != key) x = key < x->priceTicks ? x->left : x->right;
        return x == nil() ? nullptr : x;
    }

    // In-order successor / predecessor; nullptr at the ends.
    Node* next(Node* x) const {
        if (x->right != nil()) return subtreeMin(x->right);
        Node* y = x->parent;
        while (y != nil() && x == y->right) { x = y; y = y->parent; }
        return y == nil() ? nullptr : y;
    }
    Node* prev(Node* x) const {
        if (x->left != nil()) return subtreeMax(x->left);
        Node* y = x->parent;
        while (y != nil() && x == y->left) { x = y; y = y->parent; }
        return y == nil() ? nullptr : y;
    }

    void insert(Node* z) {
        Node* y = nil();
        Node* x = root_;
        while (x != nil()) { y = x; x = z->priceTicks < x->priceTicks ? x->left : x->right; }
        z->parent = y;
        if (y == nil()) root_ = z;
        else if (z->priceTicks < y->priceTicks) y->left = z;
        else y->right = z;
        z->left = z->right = nil();
        z->red = true;  // new node is red: never changes black heights, may create red-red
        insertFixup(z);
        ++size_;
        if (!min_ || z->priceTicks < min_->priceTicks) min_ = z;
        if (!max_ || z->priceTicks > max_->priceTicks) max_ = z;
    }

    void erase(Node* z) {
        if (z == min_) min_ = next(z);  // update the cache before the structure changes
        if (z == max_) max_ = prev(z);
        Node* y = z;
        Node* x;
        bool yWasRed = y->red;
        if (z->left == nil()) {
            x = z->right;
            transplant(z, z->right);
        } else if (z->right == nil()) {
            x = z->left;
            transplant(z, z->left);
        } else {  // two children: splice out the successor y and put it where z was
            y = subtreeMin(z->right);
            yWasRed = y->red;
            x = y->right;
            if (y->parent == z) {
                x->parent = y;  // x may be nil: the fixup needs its parent
            } else {
                transplant(y, y->right);
                y->right = z->right;
                y->right->parent = y;
            }
            transplant(z, y);
            y->left = z->left;
            y->left->parent = y;
            if (y->red != z->red) setRed(y, z->red);  // y inherits z's colour
        }
        if (!yWasRed) eraseFixup(x);  // removing a black node broke black heights
        --size_;
        nil_.parent = &nil_;
    }

    int height() const { return heightOf(root_); }
    Trace& tracer() { return trace_; }  // lets the owner tag a RecordingTrace

    // Full structural check: BST order, parent links, colours, black height, size, cached min/max.
    bool checkProperties() const {
        if (nil_.red || root_->red) return false;
        size_t count = 0;
        if (blackHeight(root_, nil(), INT64_MIN, INT64_MAX, count) < 0) return false;
        if (count != size_) return false;
        if (size_ == 0) return min_ == nullptr && max_ == nullptr;
        return min_ == subtreeMin(root_) && max_ == subtreeMax(root_);
    }

private:
    Node* nil() const { return const_cast<Node*>(&nil_); }
    Node* subtreeMin(Node* x) const { while (x->left != nil()) x = x->left; return x; }
    Node* subtreeMax(Node* x) const { while (x->right != nil()) x = x->right; return x; }

    void setRed(Node* n, bool red) {
        n->red = red;
        if constexpr (Trace::enabled) trace_.rbRecolor(n->priceTicks, red);
    }

    // rotateLeft(x): x's right child y moves up and x becomes y's left child; y's old left
    // subtree becomes x's right subtree. In-order sequence (a x b y c) is unchanged.
    void rotateLeft(Node* x) {
        if constexpr (Trace::enabled) trace_.rbRotate(x->priceTicks, true);
        Node* y = x->right;
        x->right = y->left;
        if (y->left != nil()) y->left->parent = x;
        y->parent = x->parent;
        if (x->parent == nil()) root_ = y;
        else if (x == x->parent->left) x->parent->left = y;
        else x->parent->right = y;
        y->left = x;
        x->parent = y;
    }
    void rotateRight(Node* x) {
        if constexpr (Trace::enabled) trace_.rbRotate(x->priceTicks, false);
        Node* y = x->left;
        x->left = y->right;
        if (y->right != nil()) y->right->parent = x;
        y->parent = x->parent;
        if (x->parent == nil()) root_ = y;
        else if (x == x->parent->right) x->parent->right = y;
        else x->parent->left = y;
        y->right = x;
        x->parent = y;
    }

    void insertFixup(Node* z) {
        while (z->parent->red) {
            Node* p = z->parent;
            Node* g = p->parent;
            if (p == g->left) {
                Node* u = g->right;
                if (u->red) {  // case 1: red uncle -> recolour, move the problem up two levels
                    setRed(p, false); setRed(u, false); setRed(g, true);
                    z = g;
                } else {
                    if (z == p->right) { z = p; rotateLeft(z); }  // case 2: zig-zag -> zig-zig
                    setRed(z->parent, false);                      // case 3: rotate grandparent
                    setRed(z->parent->parent, true);
                    rotateRight(z->parent->parent);
                }
            } else {  // mirror image
                Node* u = g->left;
                if (u->red) {
                    setRed(p, false); setRed(u, false); setRed(g, true);
                    z = g;
                } else {
                    if (z == p->left) { z = p; rotateRight(z); }
                    setRed(z->parent, false);
                    setRed(z->parent->parent, true);
                    rotateLeft(z->parent->parent);
                }
            }
        }
        if (root_->red) setRed(root_, false);
    }

    void transplant(Node* u, Node* v) {
        if (u->parent == nil()) root_ = v;
        else if (u == u->parent->left) u->parent->left = v;
        else u->parent->right = v;
        v->parent = u->parent;
    }

    // x carries an "extra black". Push it up or resolve it with rotations (CLRS cases 1-4).
    void eraseFixup(Node* x) {
        while (x != root_ && !x->red) {
            if (x == x->parent->left) {
                Node* w = x->parent->right;
                if (w->red) {  // case 1: red sibling -> make it black, reduce to cases 2-4
                    setRed(w, false); setRed(x->parent, true);
                    rotateLeft(x->parent);
                    w = x->parent->right;
                }
                if (!w->left->red && !w->right->red) {  // case 2: both nephews black
                    setRed(w, true);
                    x = x->parent;
                } else {
                    if (!w->right->red) {  // case 3: near nephew red -> rotate into case 4
                        setRed(w->left, false); setRed(w, true);
                        rotateRight(w);
                        w = x->parent->right;
                    }
                    setRed(w, x->parent->red);  // case 4: far nephew red -> one rotation finishes
                    setRed(x->parent, false);
                    setRed(w->right, false);
                    rotateLeft(x->parent);
                    x = root_;
                }
            } else {  // mirror image
                Node* w = x->parent->left;
                if (w->red) {
                    setRed(w, false); setRed(x->parent, true);
                    rotateRight(x->parent);
                    w = x->parent->left;
                }
                if (!w->right->red && !w->left->red) {
                    setRed(w, true);
                    x = x->parent;
                } else {
                    if (!w->left->red) {
                        setRed(w->right, false); setRed(w, true);
                        rotateLeft(w);
                        w = x->parent->left;
                    }
                    setRed(w, x->parent->red);
                    setRed(x->parent, false);
                    setRed(w->left, false);
                    rotateRight(x->parent);
                    x = root_;
                }
            }
        }
        if (x != nil() && x->red) setRed(x, false);
    }

    int heightOf(Node* n) const {
        if (n == nil()) return 0;
        int l = heightOf(n->left), r = heightOf(n->right);
        return 1 + (l > r ? l : r);
    }

    // Returns black height of the subtree, or -1 on any violation. Keys must lie in (lo, hi).
    int blackHeight(Node* n, Node* parent, int64_t lo, int64_t hi, size_t& count) const {
        if (n == nil()) return 1;
        if (n->parent != parent) return -1;
        if (n->priceTicks <= lo || n->priceTicks >= hi) return -1;
        if (n->red && (n->left->red || n->right->red)) return -1;
        ++count;
        int l = blackHeight(n->left, n, lo, n->priceTicks, count);
        int r = blackHeight(n->right, n, n->priceTicks, hi, count);
        if (l < 0 || r < 0 || l != r) return -1;
        return l + (n->red ? 0 : 1);
    }

    Node nil_{};
    Node* root_;
    Node* min_ = nullptr;
    Node* max_ = nullptr;
    size_t size_ = 0;
    [[no_unique_address]] Trace trace_{};
};

}  // namespace es
