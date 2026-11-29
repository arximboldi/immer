//
// immer: immutable data structures for C++
// Copyright (C) 2016, 2017, 2018 Juan Pedro Bolivar Puente
//
// This software is distributed under the Boost Software License, Version 1.0.
// See accompanying file LICENSE or copy at http://boost.org/LICENSE_1_0.txt
//

#pragma once

#include <immer/config.hpp>
#include <immer/detail/bts/bits.hpp>
#include <immer/detail/bts/node.hpp>
#include <immer/detail/type_traits.hpp>

#include <cassert>
#include <cstddef>
#include <iterator>
#include <limits>
#include <type_traits>
#include <utility>

namespace immer {
namespace detail {
namespace bts {

#if IMMER_DEBUG_STATS
struct btree_debug_stats
{
    std::size_t bits{};
    std::size_t bits_leaf{};
    std::size_t value_size{};
    std::size_t key_size{};

    std::size_t leaf_count{};
    std::size_t inner_count{};
    std::size_t value_count{};
    std::size_t child_count{};
};
#endif

// A persistent (a,b)-tree with values in the leaves.
//
// Every leaf lives at distance `depth` from the root, so the kind of
// a node is always known from the context of the traversal.  Inner
// nodes hold `count() - 1` separator keys: `sep[i]` partitions the
// children such that `keys(child[i]) < sep[i] <= keys(child[i+1])` --
// a separator does not need to be present in the tree, which spares
// erasure from ever rewriting inner keys.
template <typename T,
          typename KeyFn,
          typename Compare,
          typename MemoryPolicy,
          bits_t B,
          bits_t BL>
struct btree
{
    static constexpr auto bits      = B;
    static constexpr auto bits_leaf = BL;

    using value_t   = T;
    using key_fn_t  = KeyFn;
    using compare_t = Compare;
    using key_t     = std::decay_t<decltype(KeyFn{}(std::declval<const T&>()))>;
    using node_t    = node<T, key_t, MemoryPolicy, B, BL>;
    using edit_t    = typename MemoryPolicy::transience_t::edit;
    using owner_t   = typename MemoryPolicy::transience_t::owner;

    // in-place manipulation of the values of owned leaves requires
    // that a torn operation can not leave a node half-written
    constexpr static auto inplace_values =
        std::is_nothrow_move_constructible<T>::value &&
        std::is_nothrow_move_assignable<T>::value;

    // likewise for the separator keys of owned inner nodes
    constexpr static auto inplace_keys =
        std::is_nothrow_move_constructible<key_t>::value &&
        std::is_nothrow_move_assignable<key_t>::value;

    // donating values to a sibling stages the separator copy before
    // mutating anything, so keys may still throw on copy
    constexpr static auto inplace_donate = inplace_values && inplace_keys;

    // splitting a node in place requires producing the separator
    // inside a nothrow window: the parent derives it once the node is
    // already split, with this very expression, which copies the key
    // only when the key function returns a reference to it
    constexpr static auto inplace_split =
        inplace_values && inplace_keys &&
        noexcept(key_t(KeyFn{}(std::declval<const T&>())));

    // in-node searches scan linearly when comparisons are cheap
    // enough that avoiding branch mispredictions wins over doing
    // fewer of them
    constexpr static auto linear_search =
        std::is_arithmetic<key_t>::value &&
        (std::is_same<Compare, std::less<key_t>>::value ||
         std::is_same<Compare, std::greater<key_t>>::value ||
         std::is_same<Compare, std::less<>>::value ||
         std::is_same<Compare, std::greater<>>::value);

    node_t* root;
    size_t size;
    count_t depth; // number of inner levels; 0 means the root is a leaf

    static node_t* empty_root()
    {
        static const auto empty_ = [] {
            // an empty leaf needs less than this, but an object can
            // not be made where its type does not fit
            static std::aligned_storage_t<sizeof(node_t), alignof(node_t)>
                storage;
            return node_t::make_leaf_into(&storage, 0u);
        }();
        return empty_->inc();
    }

    static btree empty() { return {empty_root(), 0u, 0u}; }

    // subtree sizes are tracked in local_size_t, which bounds the
    // number of elements a tree can hold
    constexpr static size_t max_size()
    {
        return std::numeric_limits<local_size_t>::max();
    }

    template <typename U>
    static auto from_initializer_list(std::initializer_list<U> values)
    {
        return from_range(values.begin(), values.end());
    }

    template <typename Iter,
              typename Sent,
              std::enable_if_t<compatible_sentinel_v<Iter, Sent>, bool> = true>
    static auto from_range(Iter first, Sent last)
    {
        return from_range_impl(
            first,
            last,
            typename std::iterator_traits<Iter>::iterator_category{});
    }

    template <typename Iter, typename Sent>
    static btree from_range_impl(Iter first, Sent last, std::input_iterator_tag)
    {
        auto e      = owner_t{};
        auto result = btree{empty()};
        for (; first != last; ++first)
            result.add_mut(e, *first);
        return result;
    }

    // Telling whether a range is sorted reads its elements before they
    // are put in the tree.  That is harmless unless the iterator hands
    // out rvalues of some other type: finding the key of one of those
    // takes a conversion, and the conversion takes its contents away.
    template <typename Iter>
    constexpr static bool can_peek =
        !std::is_rvalue_reference<
            typename std::iterator_traits<Iter>::reference>::value ||
        std::is_same<
            std::decay_t<typename std::iterator_traits<Iter>::reference>,
            T>::value;

    template <typename Iter, typename Sent>
    static btree
    from_range_impl(Iter first, Sent last, std::forward_iterator_tag)
    {
        if (can_peek<Iter> && is_sorted_unique(first, last))
            return from_sorted(first, last);
        return from_range_impl(first, last, std::input_iterator_tag{});
    }

    template <typename Iter, typename Sent>
    static bool is_sorted_unique(Iter first, Sent last)
    {
        if (first == last)
            return true;
        auto prev = first;
        auto it   = first;
        for (++it; it != last; ++it, ++prev)
            if (!Compare{}(KeyFn{}(*prev), KeyFn{}(*it)))
                return false;
        return true;
    }

    // Shape of a level of a packed tree: `total` items in consecutive
    // chunks that all take `cap` of them, except for the last two,
    // which share theirs so that neither falls under `min`.
    struct packing
    {
        size_t total;
        size_t cap;
        size_t chunks;
        size_t before_last; // size of the chunk before the last one
        size_t last;        // size of the last chunk

        packing() = default;

        packing(size_t total_, size_t cap_, size_t min)
            : total{total_}
            , cap{cap_}
            , chunks{(total_ + cap_ - 1u) / cap_}
            , before_last{cap_}
            , last{total_ - (chunks - 1u) * cap_}
        {
            if (chunks > 1u && last < min) {
                auto shared = cap + last;
                before_last = (shared + 1u) / 2u;
                last        = shared / 2u;
            }
        }

        size_t size(size_t chunk) const
        {
            return chunk + 2u < chunks   ? cap
                   : chunk + 1u < chunks ? before_last
                                         : last;
        }

        size_t offset(size_t chunk) const
        {
            return chunk + 1u < chunks ? chunk * cap : total - last;
        }
    };

    // builds a packed tree out of values strictly sorted by key
    template <typename Iter, typename Sent>
    static btree from_sorted(Iter first, Sent last)
    {
        auto n = static_cast<size_t>(detail::distance(first, last));
        if (n == 0u)
            return empty();
        assert(n <= max_size());
        // the shape of every level, from the leaves up to the level
        // that is made of the root alone
        packing levels[max_depth<B> + 1u];
        auto depth = count_t{0};
        levels[0]  = packing{n, branches<BL>, min_branches<BL>};
        while (levels[depth].chunks > 1u) {
            assert(depth < max_depth<B>);
            levels[depth + 1u] =
                packing{levels[depth].chunks, branches<B>, min_branches<B>};
            ++depth;
        }
        return btree{from_sorted_node(first, levels, depth, 0u), n, depth};
    }

    // Builds the node number `index` of a level of a packed tree, and
    // all there is below it, reading the values from `it` as it goes.
    // The nodes are built depth first and attached to their parent as
    // soon as they exist: only the nodes on the way to the leaf that
    // is being filled are held by the stack alone, which is where a
    // garbage collector looks for them.
    template <typename Iter>
    static node_t* from_sorted_node(Iter& it,
                                    const packing* levels,
                                    count_t level,
                                    size_t index)
    {
        auto n = static_cast<count_t>(levels[level].size(index));
        if (level == 0u) {
            auto p     = node_t::make_leaf_n(n);
            auto dst   = p->values();
            auto built = count_t{0};
            IMMER_TRY {
                for (; built < n; ++built, ++it)
                    new (dst + built) T(*it);
            }
            IMMER_CATCH (...) {
                detail::destroy_n(dst, built);
                node_t::deallocate_leaf(p);
                IMMER_RETHROW;
            }
            return p;
        }
        auto from     = levels[level].offset(index);
        auto p        = node_t::make_inner_n(n);
        auto children = count_t{0};
        auto keys     = count_t{0};
        auto size     = local_size_t{0};
        IMMER_TRY {
            for (; children < n;) {
                auto child =
                    from_sorted_node(it, levels, level - 1u, from + children);
                p->children()[children] = child;
                size += subtree_size(child, level - 1u);
                p->sizes()[children] = size;
                if (++children > 1u) {
                    new (p->keys() + keys) key_t(first_key(child, level - 1u));
                    ++keys;
                }
            }
        }
        IMMER_CATCH (...) {
            detail::destroy_n(p->keys(), keys);
            for (auto i = count_t{0}; i < children; ++i)
                if (p->children()[i]->dec())
                    node_t::delete_deep(p->children()[i], level - 1u);
            node_t::deallocate_inner(p);
            IMMER_RETHROW;
        }
        return p;
    }

    btree(node_t* r, size_t sz, count_t d) noexcept
        : root{r}
        , size{sz}
        , depth{d}
    {
    }

    btree(const btree& other) noexcept
        : btree{other.root, other.size, other.depth}
    {
        inc();
    }

    btree(btree&& other) noexcept
        : btree{empty_root(), 0u, 0u}
    {
        swap(*this, other);
    }

    btree& operator=(const btree& other)
    {
        auto next = other;
        swap(*this, next);
        return *this;
    }

    btree& operator=(btree&& other) noexcept
    {
        swap(*this, other);
        return *this;
    }

    friend void swap(btree& x, btree& y) noexcept
    {
        using std::swap;
        swap(x.root, y.root);
        swap(x.size, y.size);
        swap(x.depth, y.depth);
    }

    ~btree() { dec(); }

    void inc() const { root->inc(); }

    void dec() const
    {
        if (root->dec())
            node_t::delete_deep(root, depth);
    }

    // A key of the type of the keys of the tree is equivalent to one
    // of them at most, but a key of some other type may only tell
    // some of them apart and be equivalent to a whole run of them,
    // one that separators may fall inside of.  Finding where such a
    // run ends takes descending past the separators that are not
    // greater than the key, and finding where it starts, past the
    // ones that are less than it only.

    // index of the last child of `p` whose subtree may contain a key
    // that is not greater than `k`, this is, the number of separators
    // s such that `s <= k`; the one and only child that may contain
    // `k` itself when it is of the type of the keys
    template <typename Key>
    static count_t inner_index(const node_t* p, const Key& k)
    {
        auto keys = p->keys();
        if (linear_search) {
            auto n = p->count() - 1u;
            auto i = count_t{0};
            while (i < n && !Compare{}(k, keys[i]))
                ++i;
            return i;
        }
        auto lo = count_t{0};
        auto hi = p->count() - 1u;
        while (lo < hi) {
            auto mid = (lo + hi) / 2u;
            if (Compare{}(k, keys[mid]))
                hi = mid;
            else
                lo = mid + 1u;
        }
        return lo;
    }

    // index of the first child of `p` whose subtree may contain a key
    // that is not less than `k`, this is, the number of separators s
    // such that `s < k`; all the keys of that child may still be less
    // than `k`, the first one that is not being the next one after
    // them
    template <typename Key>
    static count_t inner_index_lower(const node_t* p, const Key& k)
    {
        auto keys = p->keys();
        if (linear_search) {
            auto n = p->count() - 1u;
            auto i = count_t{0};
            while (i < n && Compare{}(keys[i], k))
                ++i;
            return i;
        }
        auto lo = count_t{0};
        auto hi = p->count() - 1u;
        while (lo < hi) {
            auto mid = (lo + hi) / 2u;
            if (Compare{}(keys[mid], k))
                lo = mid + 1u;
            else
                hi = mid;
        }
        return lo;
    }

    // index of the first value of leaf `p` whose key is not less
    // than `k`, which is `p->count()` when there is none
    template <typename Key>
    static count_t leaf_index(const node_t* p, const Key& k)
    {
        auto values = p->values();
        if (linear_search) {
            auto n = p->count();
            auto i = count_t{0};
            while (i < n && Compare{}(KeyFn{}(values[i]), k))
                ++i;
            return i;
        }
        auto lo = count_t{0};
        auto hi = p->count();
        while (lo < hi) {
            auto mid = (lo + hi) / 2u;
            if (Compare{}(KeyFn{}(values[mid]), k))
                lo = mid + 1u;
            else
                hi = mid;
        }
        return lo;
    }

    // index of the first value of leaf `p` whose key is greater than
    // `k`, which is `p->count()` when there is none
    template <typename Key>
    static count_t leaf_index_upper(const node_t* p, const Key& k)
    {
        auto values = p->values();
        if (linear_search) {
            auto n = p->count();
            auto i = count_t{0};
            while (i < n && !Compare{}(k, KeyFn{}(values[i])))
                ++i;
            return i;
        }
        auto lo = count_t{0};
        auto hi = p->count();
        while (lo < hi) {
            auto mid = (lo + hi) / 2u;
            if (Compare{}(k, KeyFn{}(values[mid])))
                hi = mid;
            else
                lo = mid + 1u;
        }
        return lo;
    }

    // the first value whose key is not less than `k`, if any
    template <typename Key>
    const T* lower_ptr(const Key& k) const
    {
        auto p          = root;
        auto next       = static_cast<const node_t*>(nullptr);
        auto next_level = count_t{0};
        for (auto level = depth; level > 0u; --level) {
            auto idx = inner_index_lower(p, k);
            if (idx + 1u < p->count()) {
                next       = p->children()[idx + 1u];
                next_level = level - 1u;
            }
            p = p->children()[idx];
        }
        auto idx = leaf_index(p, k);
        if (idx < p->count())
            return p->values() + idx;
        if (!next)
            return nullptr;
        for (; next_level > 0u; --next_level)
            next = next->children()[0];
        return next->values();
    }

    // the value under `k`, or the first of those that are equivalent
    // to it, if any
    template <typename Key>
    const T* lookup(const Key& k) const
    {
        if (std::is_same<Key, key_t>::value) {
            auto p = root;
            for (auto level = depth; level > 0u; --level)
                p = p->children()[inner_index(p, k)];
            auto idx = leaf_index(p, k);
            return idx < p->count() && !Compare{}(k, KeyFn{}(p->values()[idx]))
                       ? p->values() + idx
                       : nullptr;
        }
        auto v = lower_ptr(k);
        return v && !Compare{}(k, KeyFn{}(*v)) ? v : nullptr;
    }

    template <typename Project, typename Default, typename Key>
    decltype(auto) get(const Key& k) const
    {
        auto v = lookup(k);
        if (v)
            return Project{}(*v);
        else
            return Default{}();
    }

    // smallest key of the subtree rooted at `p`; used to derive the
    // separator for a freshly split node, which spares threading key
    // copies through the recursion
    static decltype(auto) first_key(const node_t* p, count_t level)
    {
        for (; level > 0u; --level)
            p = p->children()[0];
        return KeyFn{}(p->values()[0]);
    }

    static local_size_t subtree_size(const node_t* p, count_t level)
    {
        return level == 0u ? p->count() : p->sizes()[p->count() - 1u];
    }

    template <typename Fn>
    void for_each_chunk(Fn&& fn) const
    {
        for_each_chunk_traversal(root, depth, fn);
    }

    template <typename Fn>
    static void for_each_chunk_traversal(const node_t* p, count_t level, Fn& fn)
    {
        if (level == 0u) {
            fn(p->values(), p->values() + p->count());
        } else {
            auto fst = p->children();
            auto lst = fst + p->count();
            for (; fst != lst; ++fst)
                for_each_chunk_traversal(*fst, level - 1u, fn);
        }
    }

    template <typename Fn>
    bool for_each_chunk_p(Fn&& fn) const
    {
        return for_each_chunk_p_traversal(root, depth, fn);
    }

    template <typename Fn>
    static bool
    for_each_chunk_p_traversal(const node_t* p, count_t level, Fn& fn)
    {
        if (level == 0u)
            return fn(p->values(), p->values() + p->count());
        auto fst = p->children();
        auto lst = fst + p->count();
        for (; fst != lst; ++fst)
            if (!for_each_chunk_p_traversal(*fst, level - 1u, fn))
                return false;
        return true;
    }

    struct add_result
    {
        node_t* node;
        node_t* split; // when non-null, new right sibling of `node`
    };

    btree add(T v) const
    {
        assert(size < max_size());
        auto added    = false;
        auto r        = do_add(root, depth, std::move(v), added);
        auto new_size = size + (added ? 1u : 0u);
        if (!r.split)
            return {r.node, new_size, depth};
        IMMER_TRY {
            auto new_root = node_t::make_inner_2(r.node,
                                                 r.split,
                                                 first_key(r.split, depth),
                                                 subtree_size(r.node, depth),
                                                 subtree_size(r.split, depth));
            return {new_root, new_size, depth + 1u};
        }
        IMMER_CATCH (...) {
            if (r.node->dec())
                node_t::delete_deep(r.node, depth);
            if (r.split->dec())
                node_t::delete_deep(r.split, depth);
            IMMER_RETHROW;
        }
    }

    add_result do_add(node_t* p, count_t level, T v, bool& added) const
    {
        if (level == 0u) {
            auto n   = p->count();
            auto idx = leaf_index(p, KeyFn{}(v));
            auto found =
                idx < n && !Compare{}(KeyFn{}(v), KeyFn{}(p->values()[idx]));
            if (found) {
                added = false;
                return {node_t::copy_leaf_replace(p, idx, std::move(v)),
                        nullptr};
            }
            added = true;
            if (n < branches<BL>)
                return {node_t::copy_leaf_insert(p, idx, std::move(v)),
                        nullptr};
            auto lr = node_t::copy_leaf_split_insert(p, idx, std::move(v));
            return {lr.first, lr.second};
        }
        auto idx = inner_index(p, KeyFn{}(v));
        auto r   = do_add(p->children()[idx], level - 1u, std::move(v), added);
        return integrate(
            p, level, idx, r, static_cast<local_size_t>(added ? 1u : 0u));
    }

    // rebuilds `p` replacing the child at `idx` with the result `r`
    // of an operation over it that changed the element count below by
    // `delta` (interpreted modulo the size type); consumes `r`
    static add_result integrate(
        node_t* p, count_t level, count_t idx, add_result r, local_size_t delta)
    {
        if (!r.split) {
            IMMER_TRY {
                return {node_t::copy_inner_replace(p, idx, r.node, delta),
                        nullptr};
            }
            IMMER_CATCH (...) {
                if (r.node->dec())
                    node_t::delete_deep(r.node, level - 1u);
                IMMER_RETHROW;
            }
        }
        IMMER_TRY {
            decltype(auto) sep = first_key(r.split, level - 1u);
            auto size_l        = subtree_size(r.node, level - 1u);
            if (p->count() < branches<B>)
                return {node_t::copy_inner_insert_split(
                            p, idx, r.node, r.split, sep, size_l, delta),
                        nullptr};
            auto size_r = subtree_size(r.split, level - 1u);
            auto lr     = node_t::copy_inner_split_insert(
                p, idx, r.node, r.split, sep, size_l, size_r);
            return {lr.first, lr.second};
        }
        IMMER_CATCH (...) {
            if (r.node->dec())
                node_t::delete_deep(r.node, level - 1u);
            if (r.split->dec())
                node_t::delete_deep(r.split, level - 1u);
            IMMER_RETHROW;
        }
    }

    // when the leaf that `k` descends into is full, donating part of
    // it to a mutable non-full sibling avoids a split and packs the
    // tree tighter; returns the child index to descend into, which
    // may move past the updated separator
    template <typename Key>
    static count_t
    donate_before_split(edit_t e, node_t* p, count_t idx, const Key& k)
    {
        auto child = p->children()[idx];
        if (child->count() < branches<BL> || !child->can_mutate(e))
            return idx;
        if (idx > 0u) {
            auto sib = p->children()[idx - 1u];
            if (sib->count() < branches<BL> && sib->can_mutate(e)) {
                auto m = (branches<BL> - sib->count()) / 2u;
                if (m == 0u)
                    m = 1u;
                // the separator copy is staged before any mutation,
                // preserving the strong exception guarantee
                auto sep = key_t(KeyFn{}(child->values()[m]));
                node_t::donate_left_mut(sib, child, m);
                p->keys()[idx - 1u] = std::move(sep);
                p->sizes()[idx - 1u] += m;
                return Compare{}(k, p->keys()[idx - 1u]) ? idx - 1u : idx;
            }
        }
        if (idx + 1u < p->count()) {
            auto sib = p->children()[idx + 1u];
            if (sib->count() < branches<BL> && sib->can_mutate(e)) {
                auto m = (branches<BL> - sib->count()) / 2u;
                if (m == 0u)
                    m = 1u;
                auto sep = key_t(KeyFn{}(child->values()[child->count() - m]));
                node_t::donate_right_mut(child, sib, m);
                p->keys()[idx] = std::move(sep);
                p->sizes()[idx] -= m;
                return Compare{}(k, p->keys()[idx]) ? idx : idx + 1u;
            }
        }
        return idx;
    }

    struct add_mut_result
    {
        node_t* node;
        node_t* split; // when non-null, new right sibling of `node`
        bool mutated;  // `node` is the input node, edited in place
    };

    void add_mut(edit_t e, T v)
    {
        assert(size < max_size());
        auto added = false;
        // growing the root allocates, so the root itself never
        // splits in place
        auto r = do_add_mut(e, root, depth, std::move(v), added, false);
        if (r.split) {
            assert(!r.mutated);
            IMMER_TRY {
                auto new_root =
                    node_t::make_inner_2(r.node,
                                         r.split,
                                         first_key(r.split, depth),
                                         subtree_size(r.node, depth),
                                         subtree_size(r.split, depth));
                node_t::owned(new_root, e);
                if (root->dec())
                    node_t::delete_deep(root, depth);
                root = new_root;
                ++depth;
            }
            IMMER_CATCH (...) {
                if (r.node->dec())
                    node_t::delete_deep(r.node, depth);
                if (r.split->dec())
                    node_t::delete_deep(r.split, depth);
                IMMER_RETHROW;
            }
        } else if (!r.mutated) {
            auto old = root;
            root     = r.node;
            if (old->dec())
                node_t::delete_deep(old, depth);
        }
        size += added ? 1u : 0u;
    }

    // `attach_nothrow` promises that the parent can absorb a split
    // of this node without throwing, allowing the split to keep the
    // node as the left half instead of copying it
    add_mut_result do_add_mut(edit_t e,
                              node_t* p,
                              count_t level,
                              T v,
                              bool& added,
                              bool attach_nothrow)
    {
        if (level == 0u) {
            auto n   = p->count();
            auto idx = leaf_index(p, KeyFn{}(v));
            auto found =
                idx < n && !Compare{}(KeyFn{}(v), KeyFn{}(p->values()[idx]));
            if (found) {
                added = false;
                if (p->can_mutate(e)) {
                    auto done = detail::static_if<inplace_values, bool>(
                        [&](auto) {
                            node_t::replace_value_mut(p, idx, std::move(v));
                            return true;
                        },
                        [&](auto) { return false; });
                    if (done)
                        return {p, nullptr, true};
                }
                return {node_t::owned(
                            node_t::copy_leaf_replace(p, idx, std::move(v)), e),
                        nullptr,
                        false};
            }
            added = true;
            if (n < branches<BL>) {
                if (p->can_mutate(e)) {
                    auto done = detail::static_if<inplace_values, bool>(
                        [&](auto) {
                            node_t::insert_value_mut(p, idx, std::move(v));
                            return true;
                        },
                        [&](auto) { return false; });
                    if (done)
                        return {p, nullptr, true};
                }
                return {node_t::owned(
                            node_t::copy_leaf_insert(p, idx, std::move(v)), e),
                        nullptr,
                        false};
            }
            if (attach_nothrow && p->can_mutate(e)) {
                auto right = detail::static_if<inplace_split, node_t*>(
                    [&](auto) {
                        // the right sibling is allocated before
                        // anything is mutated; everything past this
                        // point is nothrow
                        auto q = node_t::owned(node_t::make_leaf_n(0u), e);
                        node_t::split_leaf_insert_mut(p, q, idx, std::move(v));
                        return q;
                    },
                    [](auto) { return nullptr; });
                if (right)
                    return {p, right, true};
            }
            auto lr = node_t::copy_leaf_split_insert(p, idx, std::move(v));
            node_t::owned(lr.first, e);
            node_t::owned(lr.second, e);
            return {lr.first, lr.second, false};
        }
        if (!p->can_mutate(e)) {
            // in-place manipulation must stop for the whole subtree:
            // even a unique descendant may be shared transitively
            // through this shared node
            auto r = do_add(p, level, std::move(v), added);
            node_t::owned(r.node, e);
            if (r.split)
                node_t::owned(r.split, e);
            return {r.node, r.split, false};
        }
        auto idx = inner_index(p, KeyFn{}(v));
        if (level == 1u)
            idx = detail::static_if<inplace_donate, count_t>(
                [&](auto) {
                    return donate_before_split(e, p, idx, KeyFn{}(v));
                },
                [&](auto) { return idx; });
        auto child = p->children()[idx];
        auto r     = do_add_mut(e,
                            child,
                            level - 1u,
                            std::move(v),
                            added,
                            inplace_split && p->count() < branches<B>);
        auto delta = static_cast<local_size_t>(added ? 1u : 0u);
        if (!r.split) {
            if (!r.mutated) {
                p->children()[idx] = r.node;
                if (child->dec())
                    node_t::delete_deep(child, level - 1u);
            }
            if (delta) {
                auto sizes = p->sizes();
                for (auto j = idx; j < p->count(); ++j)
                    sizes[j] += delta;
            }
            return {p, nullptr, true};
        }
        if (r.mutated) {
            // the child kept itself as the left half; this attach
            // was promised nothrow before descending
            assert(p->count() < branches<B>);
            detail::static_if<inplace_split>([&](auto) {
                // the child is already split, so the separator has
                // to be produced by the very expression that
                // `inplace_split` checks to be nothrow
                node_t::insert_child_mut(p,
                                         idx,
                                         key_t(first_key(r.split, level - 1u)),
                                         r.split,
                                         subtree_size(r.node, level - 1u),
                                         subtree_size(r.split, level - 1u),
                                         delta);
            });
            return {p, nullptr, true};
        }
        IMMER_TRY {
            decltype(auto) sep = first_key(r.split, level - 1u);
            auto size_l        = subtree_size(r.node, level - 1u);
            if (p->count() < branches<B>) {
                auto done = detail::static_if<inplace_split, bool>(
                    [&](auto) {
                        // swap in the copied halves in place; the
                        // separator copy is staged before any
                        // mutation, the rest is nothrow
                        auto staged        = key_t(sep);
                        p->children()[idx] = r.node;
                        if (child->dec())
                            node_t::delete_deep(child, level - 1u);
                        node_t::insert_child_mut(
                            p,
                            idx,
                            std::move(staged),
                            r.split,
                            size_l,
                            subtree_size(r.split, level - 1u),
                            delta);
                        return true;
                    },
                    [](auto) { return false; });
                if (done)
                    return {p, nullptr, true};
                auto dst = node_t::owned(
                    node_t::copy_inner_insert_split(
                        p, idx, r.node, r.split, sep, size_l, delta),
                    e);
                return {dst, nullptr, false};
            }
            auto size_r = subtree_size(r.split, level - 1u);
            auto lr     = node_t::copy_inner_split_insert(
                p, idx, r.node, r.split, sep, size_l, size_r);
            node_t::owned(lr.first, e);
            node_t::owned(lr.second, e);
            return {lr.first, lr.second, false};
        }
        IMMER_CATCH (...) {
            if (r.node->dec())
                node_t::delete_deep(r.node, level - 1u);
            if (r.split->dec())
                node_t::delete_deep(r.split, level - 1u);
            IMMER_RETHROW;
        }
    }

    struct sub_result
    {
        node_t* node;   // nullptr when the key was not there
        bool underflow; // node fell under the minimum fill
    };

    template <typename Key>
    btree sub(const Key& k) const
    {
        auto r = do_sub(root, depth, k);
        if (!r.node)
            return *this;
        auto new_size = size - 1u;
        if (new_size == 0u) {
            if (r.node->dec())
                node_t::delete_deep(r.node, depth);
            return empty();
        }
        if (depth > 0u && r.node->count() == 1u) {
            auto child = r.node->children()[0]->inc();
            if (r.node->dec())
                node_t::delete_deep(r.node, depth);
            return {child, new_size, depth - 1u};
        }
        return {r.node, new_size, depth};
    }

    template <typename Key>
    sub_result do_sub(node_t* p, count_t level, const Key& k) const
    {
        if (level == 0u) {
            auto n   = p->count();
            auto idx = leaf_index(p, k);
            if (idx >= n || Compare{}(k, KeyFn{}(p->values()[idx])))
                return {nullptr, false};
            return {node_t::copy_leaf_erase(p, idx), n - 1u < min_branches<BL>};
        }
        auto idx = inner_index(p, k);
        auto r   = do_sub(p->children()[idx], level - 1u, k);
        if (!r.node)
            return {nullptr, false};
        auto child_level = level - 1u;
        auto dispose     = [&](node_t* q) {
            if (q->dec())
                node_t::delete_deep(q, child_level);
        };
        if (!r.underflow) {
            IMMER_TRY {
                return {node_t::copy_inner_replace(
                            p, idx, r.node, static_cast<local_size_t>(-1)),
                        false};
            }
            IMMER_CATCH (...) {
                dispose(r.node);
                IMMER_RETHROW;
            }
        }
        return do_sub_fix(p, level, idx, r.node, edit_t{});
    }

    // rebuilds `p` after an erasure left the fresh child meant for
    // position `idx` under the minimum fill, by merging it with a
    // neighbor or redistributing between them; consumes `fresh`
    sub_result do_sub_fix(
        node_t* p, count_t level, count_t idx, node_t* fresh, edit_t e) const
    {
        auto child_level = level - 1u;
        auto dispose     = [&](node_t* q) {
            if (q->dec())
                node_t::delete_deep(q, child_level);
        };
        auto left_idx = idx > 0u ? idx - 1u : idx;
        auto lhs      = idx > 0u ? p->children()[idx - 1u] : fresh;
        auto rhs      = idx > 0u ? fresh : p->children()[1u];
        auto combined = lhs->count() + rhs->count();
        auto cap      = child_level == 0u ? branches<BL> : branches<B>;
        if (combined <= cap) {
            auto merged = static_cast<node_t*>(nullptr);
            IMMER_TRY {
                merged = child_level == 0u
                             ? node_t::merge_leaves(lhs, rhs)
                             : node_t::merge_inners(
                                   lhs, rhs, first_key(rhs, child_level));
            }
            IMMER_CATCH (...) {
                dispose(fresh);
                IMMER_RETHROW;
            }
            node_t::owned(merged, e);
            IMMER_TRY {
                auto dst = node_t::owned(
                    node_t::copy_inner_merge(p, left_idx, merged), e);
                dispose(fresh);
                return {dst, p->count() - 1u < min_branches<B>};
            }
            IMMER_CATCH (...) {
                dispose(merged);
                dispose(fresh);
                IMMER_RETHROW;
            }
        } else {
            auto lr = std::pair<node_t*, node_t*>{nullptr, nullptr};
            IMMER_TRY {
                lr = child_level == 0u
                         ? node_t::balance_leaves(lhs, rhs)
                         : node_t::balance_inners(
                               lhs, rhs, first_key(rhs, child_level));
            }
            IMMER_CATCH (...) {
                dispose(fresh);
                IMMER_RETHROW;
            }
            node_t::owned(lr.first, e);
            node_t::owned(lr.second, e);
            IMMER_TRY {
                auto dst = node_t::copy_inner_replace_2(
                    p,
                    left_idx,
                    lr.first,
                    lr.second,
                    first_key(lr.second, child_level),
                    subtree_size(lr.first, child_level));
                node_t::owned(dst, e);
                dispose(fresh);
                return {dst, false};
            }
            IMMER_CATCH (...) {
                dispose(lr.first);
                dispose(lr.second);
                dispose(fresh);
                IMMER_RETHROW;
            }
        }
    }

    struct sub_mut_result
    {
        node_t* node;   // nullptr when the key was not there
        bool underflow; // node fell under the minimum fill
        bool mutated;   // `node` is the input node, edited in place
    };

    template <typename Key>
    void sub_mut(edit_t e, const Key& k)
    {
        auto r = do_sub_mut(e, root, depth, k);
        if (!r.node)
            return;
        if (!r.mutated) {
            auto old = root;
            root     = r.node;
            if (old->dec())
                node_t::delete_deep(old, depth);
        }
        --size;
        if (depth > 0u && root->count() == 1u) {
            auto old   = root;
            auto child = old->children()[0]->inc();
            root       = child;
            --depth;
            if (old->dec())
                node_t::delete_deep(old, depth + 1u);
        }
    }

    template <typename Key>
    sub_mut_result do_sub_mut(edit_t e, node_t* p, count_t level, const Key& k)
    {
        if (level == 0u) {
            auto n   = p->count();
            auto idx = leaf_index(p, k);
            if (idx >= n || Compare{}(k, KeyFn{}(p->values()[idx])))
                return {nullptr, false, false};
            auto underflow = n - 1u < min_branches<BL>;
            if (!underflow && p->can_mutate(e)) {
                auto done = detail::static_if<inplace_values, bool>(
                    [&](auto) {
                        node_t::erase_value_mut(p, idx);
                        return true;
                    },
                    [&](auto) { return false; });
                if (done)
                    return {p, false, true};
            }
            return {node_t::owned(node_t::copy_leaf_erase(p, idx), e),
                    underflow,
                    false};
        }
        if (!p->can_mutate(e)) {
            // in-place manipulation must stop for the whole subtree:
            // even a unique descendant may be shared transitively
            // through this shared node
            auto r = do_sub(p, level, k);
            if (!r.node)
                return {nullptr, false, false};
            node_t::owned(r.node, e);
            return {r.node, r.underflow, false};
        }
        auto idx   = inner_index(p, k);
        auto child = p->children()[idx];
        auto r     = do_sub_mut(e, child, level - 1u, k);
        if (!r.node)
            return {nullptr, false, false};
        if (!r.underflow) {
            if (!r.mutated) {
                p->children()[idx] = r.node;
                if (child->dec())
                    node_t::delete_deep(child, level - 1u);
            }
            auto sizes = p->sizes();
            for (auto j = idx; j < p->count(); ++j)
                sizes[j] -= 1u;
            return {p, false, true};
        }
        // an underflowing child is never one that was edited in
        // place, so `p` can be rebuilt as in the persistent case
        assert(!r.mutated);
        auto rr = do_sub_fix(p, level, idx, r.node, e);
        return {rr.node, rr.underflow, false};
    }

    // copy of the tree with the value under `k` replaced by the
    // combination of the key with `fn` applied to the projection of
    // the current value, or nullptr when the key is not there
    template <typename Project, typename Combine, typename Key, typename Fn>
    node_t*
    do_update_if_exists(node_t* p, count_t level, const Key& k, Fn&& fn) const
    {
        if (level == 0u) {
            auto n   = p->count();
            auto idx = leaf_index(p, k);
            if (idx >= n || Compare{}(k, KeyFn{}(p->values()[idx])))
                return nullptr;
            return node_t::copy_leaf_replace(
                p,
                idx,
                Combine{}(k,
                          std::forward<Fn>(fn)(Project{}(p->values()[idx]))));
        }
        auto idx = inner_index(p, k);
        auto res = do_update_if_exists<Project, Combine>(
            p->children()[idx], level - 1u, k, std::forward<Fn>(fn));
        if (!res)
            return nullptr;
        IMMER_TRY {
            return node_t::copy_inner_replace(p, idx, res, 0u);
        }
        IMMER_CATCH (...) {
            if (res->dec())
                node_t::delete_deep(res, level - 1u);
            IMMER_RETHROW;
        }
    }

    template <typename Project,
              typename Default,
              typename Combine,
              typename Key,
              typename Fn>
    btree update(const Key& k, Fn&& fn) const
    {
        auto res = do_update_if_exists<Project, Combine>(root, depth, k, fn);
        if (res)
            return {res, size, depth};
        return add(Combine{}(k, std::forward<Fn>(fn)(Default{}())));
    }

    template <typename Project, typename Combine, typename Key, typename Fn>
    btree update_if_exists(const Key& k, Fn&& fn) const
    {
        auto res = do_update_if_exists<Project, Combine>(
            root, depth, k, std::forward<Fn>(fn));
        return res ? btree{res, size, depth} : *this;
    }

    // as do_update_if_exists, but edits owned nodes in place; a
    // returned node equal to `p` means it was edited in place
    template <typename Project, typename Combine, typename Key, typename Fn>
    node_t* do_update_if_exists_mut(
        edit_t e, node_t* p, count_t level, const Key& k, Fn&& fn)
    {
        if (level == 0u) {
            auto n   = p->count();
            auto idx = leaf_index(p, k);
            if (idx >= n || Compare{}(k, KeyFn{}(p->values()[idx])))
                return nullptr;
            if (p->can_mutate(e)) {
                auto done = detail::static_if<inplace_values, bool>(
                    [&](auto) {
                        node_t::replace_value_mut(
                            p,
                            idx,
                            Combine{}(k,
                                      std::forward<Fn>(fn)(
                                          Project{}(p->values()[idx]))));
                        return true;
                    },
                    [&](auto) { return false; });
                if (done)
                    return p;
            }
            return node_t::owned(
                node_t::copy_leaf_replace(
                    p,
                    idx,
                    Combine{}(
                        k, std::forward<Fn>(fn)(Project{}(p->values()[idx])))),
                e);
        }
        if (!p->can_mutate(e)) {
            auto res = do_update_if_exists<Project, Combine>(
                p, level, k, std::forward<Fn>(fn));
            return res ? node_t::owned(res, e) : nullptr;
        }
        auto idx   = inner_index(p, k);
        auto child = p->children()[idx];
        auto res   = do_update_if_exists_mut<Project, Combine>(
            e, child, level - 1u, k, std::forward<Fn>(fn));
        if (!res)
            return nullptr;
        if (res != child) {
            p->children()[idx] = res;
            if (child->dec())
                node_t::delete_deep(child, level - 1u);
        }
        return p;
    }

    template <typename Project,
              typename Default,
              typename Combine,
              typename Key,
              typename Fn>
    void update_mut(edit_t e, const Key& k, Fn&& fn)
    {
        auto res =
            do_update_if_exists_mut<Project, Combine>(e, root, depth, k, fn);
        if (res) {
            if (res != root) {
                auto old = root;
                root     = res;
                if (old->dec())
                    node_t::delete_deep(old, depth);
            }
            return;
        }
        add_mut(e, Combine{}(k, std::forward<Fn>(fn)(Default{}())));
    }

    template <typename Project, typename Combine, typename Key, typename Fn>
    void update_if_exists_mut(edit_t e, const Key& k, Fn&& fn)
    {
        auto res = do_update_if_exists_mut<Project, Combine>(
            e, root, depth, k, std::forward<Fn>(fn));
        if (res && res != root) {
            auto old = root;
            root     = res;
            if (old->dec())
                node_t::delete_deep(old, depth);
        }
    }

    // a possibly empty tree under construction
    struct tree_part
    {
        node_t* node; // nullptr when empty
        count_t depth;
        size_t size;
    };

    static void dispose_part(tree_part p)
    {
        if (p.node && p.node->dec())
            node_t::delete_deep(p.node, p.depth);
    }

    static btree part_tree(tree_part p)
    {
        return p.node ? btree{p.node, p.size, p.depth} : empty();
    }

    struct join_result
    {
        node_t* node;
        count_t depth;
    };

    static join_result grow_root(add_result res, count_t d)
    {
        if (!res.split)
            return {res.node, d};
        IMMER_TRY {
            auto root_ = node_t::make_inner_2(res.node,
                                              res.split,
                                              first_key(res.split, d),
                                              subtree_size(res.node, d),
                                              subtree_size(res.split, d));
            return {root_, d + 1u};
        }
        IMMER_CATCH (...) {
            if (res.node->dec())
                node_t::delete_deep(res.node, d);
            if (res.split->dec())
                node_t::delete_deep(res.split, d);
            IMMER_RETHROW;
        }
    }

    // concatenates two trees such that all the keys of `l` come
    // before all the keys of `r`; consumes both, also when an
    // exception escapes
    static join_result join(node_t* l, count_t dl, node_t* r, count_t dr)
    {
        auto dispose = [](node_t* q, count_t d) {
            if (q->dec())
                node_t::delete_deep(q, d);
        };
        if (dl == dr) {
            auto cap = dl == 0u ? branches<BL> : branches<B>;
            auto mn  = dl == 0u ? min_branches<BL> : min_branches<B>;
            if (l->count() + r->count() <= cap) {
                auto merged = static_cast<node_t*>(nullptr);
                IMMER_TRY {
                    merged = dl == 0u
                                 ? node_t::merge_leaves(l, r)
                                 : node_t::merge_inners(l, r, first_key(r, dl));
                }
                IMMER_CATCH (...) {
                    dispose(l, dl);
                    dispose(r, dl);
                    IMMER_RETHROW;
                }
                dispose(l, dl);
                dispose(r, dl);
                return {merged, dl};
            }
            if (l->count() < mn || r->count() < mn) {
                auto lr = std::pair<node_t*, node_t*>{nullptr, nullptr};
                IMMER_TRY {
                    lr = dl == 0u
                             ? node_t::balance_leaves(l, r)
                             : node_t::balance_inners(l, r, first_key(r, dl));
                }
                IMMER_CATCH (...) {
                    dispose(l, dl);
                    dispose(r, dl);
                    IMMER_RETHROW;
                }
                dispose(l, dl);
                dispose(r, dl);
                l = lr.first;
                r = lr.second;
            }
            return grow_root({l, r}, dl);
        }
        if (dl > dr) {
            auto added = subtree_size(r, dr);
            auto res   = add_result{};
            IMMER_TRY {
                res = do_join_right(l, dl, r, dr, added);
            }
            IMMER_CATCH (...) {
                dispose(l, dl); // `r` is consumed by do_join_right
                IMMER_RETHROW;
            }
            dispose(l, dl);
            return grow_root(res, dl);
        }
        {
            auto added = subtree_size(l, dl);
            auto res   = add_result{};
            IMMER_TRY {
                res = do_join_left(r, dr, l, dl, added);
            }
            IMMER_CATCH (...) {
                dispose(r, dr); // `l` is consumed by do_join_left
                IMMER_RETHROW;
            }
            dispose(r, dr);
            return grow_root(res, dr);
        }
    }

    // inserts the tree `r`, `dr` levels tall, as the rightmost
    // descendant of `p`; path copies the right spine of `p` and
    // consumes `r`, also when an exception escapes
    static add_result do_join_right(
        node_t* p, count_t level, node_t* r, count_t dr, local_size_t added)
    {
        auto idx = p->count() - 1u;
        if (level == dr + 1u)
            return join_attach(p, level, idx, nullptr, r, added);
        auto res = do_join_right(p->children()[idx], level - 1u, r, dr, added);
        return integrate(p, level, idx, res, added);
    }

    static add_result do_join_left(
        node_t* p, count_t level, node_t* l, count_t dl, local_size_t added)
    {
        if (level == dl + 1u)
            return join_attach(p, level, 0u, l, nullptr, added);
        auto res = do_join_left(p->children()[0], level - 1u, l, dl, added);
        return integrate(p, level, 0u, res, added);
    }

    // attaches the tree `l` (or `r`) as a new leftmost (or rightmost)
    // child of `p`, repairing its fill against the adjacent child at
    // `idx` when needed; consumes the attached tree, also when an
    // exception escapes
    static add_result join_attach(node_t* p,
                                  count_t level,
                                  count_t idx,
                                  node_t* l,
                                  node_t* r,
                                  local_size_t added)
    {
        auto la      = level - 1u;
        auto other   = p->children()[idx];
        auto fresh   = l ? l : r;
        auto mn      = la == 0u ? min_branches<BL> : min_branches<B>;
        auto cap     = la == 0u ? branches<BL> : branches<B>;
        auto dispose = [&](node_t* q) {
            if (q->dec())
                node_t::delete_deep(q, la);
        };
        if (fresh->count() < mn) {
            auto lhs = l ? l : other;
            auto rhs = l ? other : r;
            if (other->count() + fresh->count() <= cap) {
                auto merged = static_cast<node_t*>(nullptr);
                IMMER_TRY {
                    merged = la == 0u ? node_t::merge_leaves(lhs, rhs)
                                      : node_t::merge_inners(
                                            lhs, rhs, first_key(rhs, la));
                }
                IMMER_CATCH (...) {
                    dispose(fresh);
                    IMMER_RETHROW;
                }
                dispose(fresh);
                IMMER_TRY {
                    return {node_t::copy_inner_replace(p, idx, merged, added),
                            nullptr};
                }
                IMMER_CATCH (...) {
                    dispose(merged);
                    IMMER_RETHROW;
                }
            }
            auto lr = std::pair<node_t*, node_t*>{nullptr, nullptr};
            IMMER_TRY {
                lr = la == 0u
                         ? node_t::balance_leaves(lhs, rhs)
                         : node_t::balance_inners(lhs, rhs, first_key(rhs, la));
            }
            IMMER_CATCH (...) {
                dispose(fresh);
                IMMER_RETHROW;
            }
            dispose(fresh);
            return integrate_pair(p, level, idx, lr, added);
        }
        other->inc();
        auto lr = l ? std::pair<node_t*, node_t*>{l, other}
                    : std::pair<node_t*, node_t*>{other, r};
        return integrate_pair(p, level, idx, lr, added);
    }

    // rebuilds `p` replacing the child at `idx` with the two nodes of
    // `lr`, after an operation below changed the element count by
    // `added`; consumes them, also when an exception escapes
    static add_result integrate_pair(node_t* p,
                                     count_t level,
                                     count_t idx,
                                     std::pair<node_t*, node_t*> lr,
                                     local_size_t added)
    {
        IMMER_TRY {
            decltype(auto) sep = first_key(lr.second, level - 1u);
            auto size_l        = subtree_size(lr.first, level - 1u);
            if (p->count() < branches<B>)
                return {node_t::copy_inner_insert_split(
                            p, idx, lr.first, lr.second, sep, size_l, added),
                        nullptr};
            auto size_r = subtree_size(lr.second, level - 1u);
            auto pr     = node_t::copy_inner_split_insert(
                p, idx, lr.first, lr.second, sep, size_l, size_r);
            return {pr.first, pr.second};
        }
        IMMER_CATCH (...) {
            if (lr.first->dec())
                node_t::delete_deep(lr.first, level - 1u);
            if (lr.second->dec())
                node_t::delete_deep(lr.second, level - 1u);
            IMMER_RETHROW;
        }
    }

    // prefix of `p` covering the children in positions [0, m)
    static tree_part make_prefix(node_t* p, count_t m, count_t level)
    {
        if (m == 0u)
            return {nullptr, 0u, 0u};
        if (m == 1u) {
            auto c = p->children()[0]->inc();
            return {c, level - 1u, subtree_size(c, level - 1u)};
        }
        auto q = node_t::copy_inner_range(p, 0u, m);
        return {q, level, subtree_size(q, level)};
    }

    // suffix of `p` covering the children in positions [from, count)
    static tree_part make_suffix(node_t* p, count_t from, count_t level)
    {
        auto n = p->count();
        if (from == n)
            return {nullptr, 0u, 0u};
        if (from + 1u == n) {
            auto c = p->children()[from]->inc();
            return {c, level - 1u, subtree_size(c, level - 1u)};
        }
        auto q = node_t::copy_inner_range(p, from, n);
        return {q, level, subtree_size(q, level)};
    }

    // consumes both parts, also when an exception escapes
    static tree_part join_parts(tree_part a, tree_part b)
    {
        if (!a.node)
            return b;
        if (!b.node)
            return a;
        auto r = join(a.node, a.depth, b.node, b.depth);
        return {r.node, r.depth, a.size + b.size};
    }

    static std::pair<tree_part, tree_part> split_leaf(node_t* p, count_t idx)
    {
        auto n    = p->count();
        auto left = tree_part{nullptr, 0u, 0u};
        if (idx > 0u)
            left = {node_t::copy_leaf_range(p, 0u, idx, idx), 0u, idx};
        auto right = tree_part{nullptr, 0u, 0u};
        if (idx < n) {
            IMMER_TRY {
                right = {node_t::copy_leaf_range(p, idx, n, n - idx),
                         0u,
                         static_cast<size_t>(n - idx)};
            }
            IMMER_CATCH (...) {
                dispose_part(left);
                IMMER_RETHROW;
            }
        }
        return {left, right};
    }

    // joins the prefix and suffix of `p` around the child at `idx`
    // with the two halves that the child was split into
    static std::pair<tree_part, tree_part>
    combine_split(node_t* p,
                  count_t level,
                  count_t idx,
                  std::pair<tree_part, tree_part> sub)
    {
        auto pre = tree_part{};
        IMMER_TRY {
            pre = make_prefix(p, idx, level);
        }
        IMMER_CATCH (...) {
            dispose_part(sub.first);
            dispose_part(sub.second);
            IMMER_RETHROW;
        }
        auto left = tree_part{};
        IMMER_TRY {
            left = join_parts(pre, sub.first);
        }
        IMMER_CATCH (...) {
            dispose_part(sub.second);
            IMMER_RETHROW;
        }
        auto suf = tree_part{};
        IMMER_TRY {
            suf = make_suffix(p, idx + 1u, level);
        }
        IMMER_CATCH (...) {
            dispose_part(left);
            dispose_part(sub.second);
            IMMER_RETHROW;
        }
        IMMER_TRY {
            auto right = join_parts(sub.second, suf);
            return {left, right};
        }
        IMMER_CATCH (...) {
            dispose_part(left);
            IMMER_RETHROW;
        }
    }

    template <typename Key>
    static std::pair<tree_part, tree_part>
    do_split(node_t* p, count_t level, const Key& k)
    {
        if (level == 0u)
            return split_leaf(p, leaf_index(p, k));
        auto idx = inner_index_lower(p, k);
        auto sub = do_split(p->children()[idx], level - 1u, k);
        return combine_split(p, level, idx, sub);
    }

    static std::pair<tree_part, tree_part>
    do_split_rank(node_t* p, count_t level, size_t pos)
    {
        if (level == 0u)
            return split_leaf(p, static_cast<count_t>(pos));
        auto sizes = p->sizes();
        auto idx   = count_t{0};
        while (sizes[idx] <= pos)
            ++idx;
        auto base = idx > 0u ? sizes[idx - 1u] : 0u;
        auto sub  = do_split_rank(p->children()[idx], level - 1u, pos - base);
        return combine_split(p, level, idx, sub);
    }

    // splits the tree into the entries with keys before `k` and the
    // entries with keys equivalent or after `k`
    template <typename Key>
    std::pair<btree, btree> split(const Key& k) const
    {
        auto parts = do_split(root, depth, k);
        return {part_tree(parts.first), part_tree(parts.second)};
    }

    // splits the tree into the `pos` smallest entries and the rest
    std::pair<btree, btree> split_rank(size_t pos) const
    {
        if (pos == 0u)
            return {empty(), *this};
        if (pos >= size)
            return {*this, empty()};
        auto parts = do_split_rank(root, depth, pos);
        return {part_tree(parts.first), part_tree(parts.second)};
    }

    btree take(size_t n) const
    {
        if (n >= size)
            return *this;
        if (n == 0u)
            return empty();
        auto parts = do_split_rank(root, depth, n);
        auto r     = part_tree(parts.first);
        dispose_part(parts.second);
        return r;
    }

    btree drop(size_t n) const
    {
        if (n == 0u)
            return *this;
        if (n >= size)
            return empty();
        auto parts = do_split_rank(root, depth, n);
        auto r     = part_tree(parts.second);
        dispose_part(parts.first);
        return r;
    }

    // number of entries whose key is less than `k`
    template <typename Key>
    size_t rank(const Key& k) const
    {
        auto p     = root;
        auto level = depth;
        auto acc   = size_t{0};
        while (level > 0u) {
            auto idx = inner_index_lower(p, k);
            if (idx > 0u)
                acc += p->sizes()[idx - 1u];
            p = p->children()[idx];
            --level;
        }
        return acc + leaf_index(p, k);
    }

    struct project_ptr_fn
    {
        const T* operator()(const T& v) const noexcept { return &v; }
    };

    template <typename Key>
    const T* find_ptr(const Key& k) const
    {
        return get<project_ptr_fn, detail::constantly<const T*, nullptr>>(k);
    }

    // key of the entry with `pos` entries before it; requires
    // `pos < size`
    decltype(auto) key_at(size_t pos) const
    {
        auto p     = root;
        auto level = depth;
        while (level > 0u) {
            auto sizes = p->sizes();
            auto idx   = count_t{0};
            while (sizes[idx] <= pos)
                ++idx;
            pos -= idx > 0u ? sizes[idx - 1u] : 0u;
            p = p->children()[idx];
            --level;
        }
        return KeyFn{}(p->values()[pos]);
    }

    const T& back() const
    {
        auto p     = root;
        auto level = depth;
        while (level > 0u) {
            p = p->children()[p->count() - 1u];
            --level;
        }
        return p->values()[p->count() - 1u];
    }

    // all the keys of `a` come before all the keys of `b`
    static bool before(const btree& a, const btree& b)
    {
        return Compare{}(KeyFn{}(a.back()), first_key(b.root, b.depth));
    }

    static btree join_disjoint(const btree& l, const btree& r)
    {
        if (l.size == 0u)
            return r;
        if (r.size == 0u)
            return l;
        l.root->inc();
        r.root->inc();
        auto res = join(l.root, l.depth, r.root, r.depth);
        return btree{res.node, l.size + r.size, res.depth};
    }

    // when trees get small, set operations degrade to elementwise
    // manipulation
    constexpr static size_t algebra_threshold = branches<BL>;

    // union of both trees, where `resolve` combines the elements of
    // equivalent keys, receiving this tree's one as its first
    // argument; the identity shortcut may only be enabled when
    // `resolve` returns its second argument
    template <bool UseIdentity, typename Resolve>
    static btree do_union(btree a, btree b, Resolve& resolve)
    {
        if (a.size == 0u)
            return b;
        if (b.size == 0u)
            return a;
        if (UseIdentity && a.root == b.root)
            return b;
        if (before(a, b))
            return join_disjoint(a, b);
        if (before(b, a))
            return join_disjoint(b, a);
        if (a.size <= algebra_threshold) {
            auto r = b;
            a.for_each_chunk([&](const T* fst, const T* lst) {
                for (; fst != lst; ++fst) {
                    auto p = r.find_ptr(KeyFn{}(*fst));
                    r      = r.add(p ? resolve(*fst, *p) : *fst);
                }
            });
            return r;
        }
        if (b.size <= algebra_threshold) {
            auto r = a;
            b.for_each_chunk([&](const T* fst, const T* lst) {
                for (; fst != lst; ++fst) {
                    auto p = r.find_ptr(KeyFn{}(*fst));
                    r      = r.add(p ? resolve(*p, *fst) : *fst);
                }
            });
            return r;
        }
        auto& larger = a.size >= b.size ? a : b;
        auto k       = key_t(larger.key_at(larger.size / 2u));
        auto as      = a.split(k);
        auto bs      = b.split(k);
        auto l       = do_union<UseIdentity>(as.first, bs.first, resolve);
        auto r       = do_union<UseIdentity>(as.second, bs.second, resolve);
        return join_disjoint(l, r);
    }

    // intersection of both trees, keeping the elements of this tree
    static btree do_intersect(btree a, btree b)
    {
        if (a.size == 0u || b.size == 0u)
            return empty();
        if (a.root == b.root)
            return a;
        if (before(a, b) || before(b, a))
            return empty();
        if (a.size <= algebra_threshold || b.size <= algebra_threshold) {
            auto small_is_a = a.size <= algebra_threshold;
            auto& small_    = small_is_a ? a : b;
            auto& large_    = small_is_a ? b : a;
            auto e          = owner_t{};
            auto r          = btree{empty()};
            small_.for_each_chunk([&](const T* fst, const T* lst) {
                for (; fst != lst; ++fst) {
                    auto p = large_.find_ptr(KeyFn{}(*fst));
                    if (p)
                        r.add_mut(e, small_is_a ? *fst : *p);
                }
            });
            return r;
        }
        auto& larger = a.size >= b.size ? a : b;
        auto k       = key_t(larger.key_at(larger.size / 2u));
        auto as      = a.split(k);
        auto bs      = b.split(k);
        auto l       = do_intersect(as.first, bs.first);
        auto r       = do_intersect(as.second, bs.second);
        return join_disjoint(l, r);
    }

    // elements of `a` whose key is not in `b`
    static btree do_difference(btree a, btree b)
    {
        if (a.size == 0u)
            return empty();
        if (b.size == 0u)
            return a;
        if (a.root == b.root)
            return empty();
        if (before(a, b) || before(b, a))
            return a;
        if (b.size <= algebra_threshold) {
            auto r = a;
            b.for_each_chunk([&](const T* fst, const T* lst) {
                for (; fst != lst; ++fst)
                    r = r.sub(KeyFn{}(*fst));
            });
            return r;
        }
        if (a.size <= algebra_threshold) {
            auto e = owner_t{};
            auto r = btree{empty()};
            a.for_each_chunk([&](const T* fst, const T* lst) {
                for (; fst != lst; ++fst)
                    if (!b.find_ptr(KeyFn{}(*fst)))
                        r.add_mut(e, *fst);
            });
            return r;
        }
        auto& larger = a.size >= b.size ? a : b;
        auto k       = key_t(larger.key_at(larger.size / 2u));
        auto as      = a.split(k);
        auto bs      = b.split(k);
        auto l       = do_difference(as.first, bs.first);
        auto r       = do_difference(as.second, bs.second);
        return join_disjoint(l, r);
    }

    template <typename Resolve>
    btree union_resolve(const btree& other, Resolve&& resolve) const
    {
        return do_union<false>(*this, other, resolve);
    }

    btree union_keep_other(const btree& other) const
    {
        auto resolve = [](const T&, const T& b) -> const T& { return b; };
        return do_union<true>(*this, other, resolve);
    }

    btree intersect(const btree& other) const
    {
        return do_intersect(*this, other);
    }

    btree difference(const btree& other) const
    {
        return do_difference(*this, other);
    }

    // a lightweight walker used by the dual traversals of `diff` and
    // `equals`
    struct cursor
    {
        const node_t* path[max_depth<B> + 1u];
        count_t off[max_depth<B> + 1u];
        count_t pos;
        count_t depth;
        bool done_;

        cursor(const btree& t)
            : pos{0}
            , depth{t.depth}
            , done_{t.size == 0u}
        {
            path[0] = t.root;
            for (auto l = count_t{0}; l < depth; ++l) {
                off[l]       = 0u;
                path[l + 1u] = path[l]->children()[0];
            }
        }

        const T& current() const { return path[depth]->values()[pos]; }

        void advance()
        {
            ++pos;
            if (pos == path[depth]->count())
                skip_from(depth);
        }

        // moves past the whole subtree at `level`
        void skip_from(count_t level)
        {
            pos = 0u;
            while (level > 0u) {
                auto parent = path[level - 1u];
                if (off[level - 1u] + 1u < parent->count()) {
                    ++off[level - 1u];
                    path[level] = parent->children()[off[level - 1u]];
                    for (auto l = level; l < depth; ++l) {
                        off[l]       = 0u;
                        path[l + 1u] = path[l]->children()[0];
                    }
                    return;
                }
                --level;
            }
            done_ = true;
        }

        // height of the subtree that starts exactly at the current
        // position
        count_t aligned_height() const
        {
            auto h = count_t{0};
            while (h < depth && off[depth - h - 1u] == 0u)
                ++h;
            return h;
        }
    };

    // skips the tallest subtree shared by both cursors, if any
    static bool skip_shared(cursor& a, cursor& b)
    {
        if (a.pos != 0u || b.pos != 0u)
            return false;
        auto ha = a.aligned_height();
        auto hb = b.aligned_height();
        auto h  = ha < hb ? ha : hb;
        for (auto i = h + 1u; i-- > 0u;) {
            if (a.path[a.depth - i] == b.path[b.depth - i]) {
                a.skip_from(a.depth - i);
                b.skip_from(b.depth - i);
                return true;
            }
        }
        return false;
    }

    template <typename EqualValue>
    bool equals(const btree& other) const
    {
        if (root == other.root)
            return true;
        if (size != other.size)
            return false;
        auto a = cursor{*this};
        auto b = cursor{other};
        while (!a.done_ && !b.done_) {
            if (skip_shared(a, b))
                continue;
            if (!EqualValue{}(a.current(), b.current()))
                return false;
            a.advance();
            b.advance();
        }
        return true;
    }

    // notifies `differ` of the differences between this tree and
    // `new_`, in ascending key order, skipping shared subtrees
    template <typename Equal, typename Differ>
    void diff(const btree& new_, Differ&& differ) const
    {
        auto a = cursor{*this};
        auto b = cursor{new_};
        while (!a.done_ && !b.done_) {
            if (skip_shared(a, b))
                continue;
            auto& va = a.current();
            auto& vb = b.current();
            if (Compare{}(KeyFn{}(va), KeyFn{}(vb))) {
                differ.removed(va);
                a.advance();
            } else if (Compare{}(KeyFn{}(vb), KeyFn{}(va))) {
                differ.added(vb);
                b.advance();
            } else {
                if (!Equal{}(va, vb))
                    differ.changed(va, vb);
                a.advance();
                b.advance();
            }
        }
        while (!a.done_) {
            differ.removed(a.current());
            a.advance();
        }
        while (!b.done_) {
            differ.added(b.current());
            b.advance();
        }
    }

    bool check_tree() const
    {
        auto ok = true;
        auto n  = do_check(root, depth, nullptr, nullptr, ok);
        return ok && n == size;
    }

    size_t do_check(const node_t* p,
                    count_t level,
                    const key_t* lo,
                    const key_t* hi,
                    bool& ok) const
    {
        auto in_bounds = [&](const key_t& k) {
            return (!lo || !Compare{}(k, *lo)) && (!hi || Compare{}(k, *hi));
        };
        if (level == 0u) {
            IMMER_ASSERT_TAGGED(p->kind() == node_t::kind_t::leaf);
            auto n = p->count();
            ok     = ok && n <= branches<BL>;
            ok     = ok && (p == root || n >= min_branches<BL>);
            auto v = p->values();
            for (auto i = count_t{0}; i < n; ++i) {
                ok = ok && in_bounds(KeyFn{}(v[i]));
                ok = ok && (i + 1u == n ||
                            Compare{}(KeyFn{}(v[i]), KeyFn{}(v[i + 1u])));
            }
            return n;
        } else {
            IMMER_ASSERT_TAGGED(p->kind() == node_t::kind_t::inner);
            auto n        = p->count();
            ok            = ok && n <= branches<B>;
            ok            = ok && (p == root ? n >= 2u : n >= min_branches<B>);
            auto keys     = p->keys();
            auto children = p->children();
            auto sizes    = p->sizes();
            for (auto i = count_t{0}; i + 1u < n; ++i) {
                ok = ok && in_bounds(keys[i]);
                ok = ok && (i + 2u == n || Compare{}(keys[i], keys[i + 1u]));
            }
            auto total = size_t{0};
            // a tree found to be broken is not explored any further:
            // one assembled from untrusted data may reach the same
            // nodes through so many paths that walking them all never
            // ends, yet no node is entered twice while the order holds
            for (auto i = count_t{0}; ok && i < n; ++i) {
                auto sub_lo = i == 0u ? lo : &keys[i - 1u];
                auto sub_hi = i + 1u == n ? hi : &keys[i];
                total += do_check(children[i], level - 1u, sub_lo, sub_hi, ok);
                ok = ok && sizes[i] == total;
            }
            return total;
        }
    }

#if IMMER_DEBUG_STATS
    void do_get_debug_stats(btree_debug_stats& stats,
                            const node_t* p,
                            count_t level) const
    {
        if (level == 0u) {
            ++stats.leaf_count;
            stats.value_count += p->count();
        } else {
            ++stats.inner_count;
            stats.child_count += p->count();
            auto fst = p->children();
            auto lst = fst + p->count();
            for (; fst != lst; ++fst)
                do_get_debug_stats(stats, *fst, level - 1u);
        }
    }

    btree_debug_stats get_debug_stats() const
    {
        auto stats       = btree_debug_stats{};
        stats.bits       = B;
        stats.bits_leaf  = BL;
        stats.value_size = sizeof(T);
        stats.key_size   = sizeof(key_t);
        do_get_debug_stats(stats, root, depth);
        return stats;
    }
#endif
};

} // namespace bts
} // namespace detail
} // namespace immer
