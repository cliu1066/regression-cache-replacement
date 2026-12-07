// FP-free stand-in for std::unordered_set, used only by the A* workload.
//
// libstdc++'s unordered_set keeps its maximum load factor as a float and
// computes bucket counts with floating point, so merely constructing one
// executes F instructions, which trap on the FPU-less BaselineConfig core.
// This is a plain separate-chaining hash set (power-of-two buckets, grown
// at load factor 1, one heap node per element, like libstdc++) providing just
// the members stlastar.h uses: insert, find, begin/end, iteration, clear.
//
// bench_main.cpp maps the library's std::unordered_set onto it with a macro.
#ifndef WL_HASH_SET_H
#define WL_HASH_SET_H

#include <cstddef>
#include <utility>

template <class T, class Hash, class Eq>
class wl_hash_set {
    struct node {
        node* next;
        T val;
    };

    node** buckets_ = nullptr;
    size_t nbuckets_ = 0;
    size_t size_ = 0;
    Hash hash_;
    Eq eq_;

    size_t index(const T& v) const { return hash_(v) & (nbuckets_ - 1); }

    void grow() {
        size_t n = nbuckets_ ? nbuckets_ * 2 : 16;
        node** b = new node*[n]();
        for (size_t i = 0; i < nbuckets_; i++) {
            node* p = buckets_[i];
            while (p) {
                node* next = p->next;
                size_t j = hash_(p->val) & (n - 1);
                p->next = b[j];
                b[j] = p;
                p = next;
            }
        }
        delete[] buckets_;
        buckets_ = b;
        nbuckets_ = n;
    }

   public:
    class iterator {
        friend class wl_hash_set;
        const wl_hash_set* set_ = nullptr;
        size_t bucket_ = 0;
        node* node_ = nullptr;

        iterator(const wl_hash_set* s, size_t b, node* n) : set_(s), bucket_(b), node_(n) {}

       public:
        iterator() {}
        T& operator*() const { return node_->val; }
        iterator& operator++() {
            node_ = node_->next;
            while (!node_ && ++bucket_ < set_->nbuckets_)
                node_ = set_->buckets_[bucket_];
            return *this;
        }
        bool operator==(const iterator& o) const { return node_ == o.node_; }
        bool operator!=(const iterator& o) const { return node_ != o.node_; }
    };

    wl_hash_set() {}
    wl_hash_set(const wl_hash_set&) = delete;
    wl_hash_set& operator=(const wl_hash_set&) = delete;
    ~wl_hash_set() {
        clear();
        delete[] buckets_;
    }

    iterator begin() const {
        for (size_t i = 0; i < nbuckets_; i++)
            if (buckets_[i])
                return iterator(this, i, buckets_[i]);
        return end();
    }
    iterator end() const { return iterator(this, nbuckets_, nullptr); }
    size_t size() const { return size_; }
    bool empty() const { return size_ == 0; }

    iterator find(const T& v) const {
        if (!nbuckets_)
            return end();
        size_t i = index(v);
        for (node* p = buckets_[i]; p; p = p->next)
            if (eq_(p->val, v))
                return iterator(this, i, p);
        return end();
    }

    std::pair<iterator, bool> insert(const T& v) {
        iterator it = find(v);
        if (it != end())
            return std::make_pair(it, false);
        if (size_ + 1 > nbuckets_)
            grow();
        size_t i = index(v);
        node* p = new node{buckets_[i], v};
        buckets_[i] = p;
        size_++;
        return std::make_pair(iterator(this, i, p), true);
    }

    // Frees the elements but keeps the bucket array, as libstdc++ does.
    void clear() {
        for (size_t i = 0; i < nbuckets_; i++) {
            node* p = buckets_[i];
            while (p) {
                node* next = p->next;
                delete p;
                p = next;
            }
            buckets_[i] = nullptr;
        }
        size_ = 0;
    }
};

#endif  // WL_HASH_SET_H
