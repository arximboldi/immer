//
// immer: immutable data structures for C++
// Copyright (C) 2016, 2017, 2018 Juan Pedro Bolivar Puente
//
// This software is distributed under the Boost Software License, Version 1.0.
// See accompanying file LICENSE or copy at http://boost.org/LICENSE_1_0.txt
//

#include <immer/detail/bts/btree.hpp>
#include <immer/heap/gc_heap.hpp>
#include <immer/memory_policy.hpp>
#include <immer/refcount/no_refcount_policy.hpp>

#include "test/detail/bts/util.hpp"

#include <catch2/catch_test_macros.hpp>

#include <cstring>
#include <functional>
#include <iterator>
#include <map>
#include <random>
#include <utility>
#include <vector>

using namespace immer::detail::bts;
using namespace btstest;

namespace {

using gc_memory = immer::memory_policy<immer::heap_policy<immer::gc_heap>,
                                       immer::no_refcount_policy,
                                       immer::default_lock_policy,
                                       immer::gc_transience_policy,
                                       false>;

using pair_gc =
    btree<std::pair<int, int>, first_fn, std::less<int>, gc_memory, 2u, 2u>;

struct project_second
{
    template <typename P>
    const typename P::second_type& operator()(const P& p) const
    {
        return p.second;
    }
};

struct default_int
{
    int operator()() const { return 0; }
};

template <typename V>
struct combine_kv
{
    template <typename K, typename U>
    V operator()(K&& k, U&& v) const
    {
        return V{std::forward<K>(k), std::forward<U>(v)};
    }
};

template <typename Tree, typename Oracle>
void check_matches(const Tree& t, const Oracle& expected)
{
    REQUIRE(t.check_tree());
    REQUIRE(t.size == expected.size());
    for (auto& kv : expected) {
        auto p = find_ptr(t, kv.first);
        REQUIRE(p != nullptr);
        REQUIRE(p->second == kv.second);
    }
}

} // namespace

TEST_CASE("bts gc: edit tokens enable in-place mutation")
{
    // without reference counts, in-place mutation can only be
    // justified by the ownee marks
    auto e = pair_gc::owner_t{};
    auto t = pair_gc::empty();
    t.add_mut(e, {0, 0});
    auto r1 = t.root;
    t.add_mut(e, {2, 0});
    CHECK(t.root == r1);
    t.add_mut(e, {4, 0});
    t.add_mut(e, {6, 0});
    CHECK(t.root == r1);
    REQUIRE(t.check_tree());
    CHECK(t.size == 4u);
}

TEST_CASE("bts gc: donation works through edit marks")
{
    // ownee marks alone must justify donating between siblings
    auto e = pair_gc::owner_t{};
    auto t = pair_gc::empty();
    for (auto k : {0, 2, 4, 6, 8, 10, 12})
        t.add_mut(e, {k, k});
    REQUIRE(t.check_tree());
    REQUIRE(t.depth == 1u);

    auto leaves = [](const pair_gc& t) {
        auto n = std::size_t{0};
        t.for_each_chunk([&](auto, auto) { ++n; });
        return n;
    };
    REQUIRE(leaves(t) == 2u);

    auto r = t.root;
    t.add_mut(e, {14, 14}); // full target leaf: donates, no split
    REQUIRE(t.check_tree());
    CHECK(t.root == r);
    CHECK(leaves(t) == 2u);
    CHECK(t.size == 8u);

    // a refreshed owner forbids donating into now-foreign leaves
    auto before = std::map<int, int>{};
    for (auto k : {0, 2, 4, 6, 8, 10, 12, 14})
        before[k] = k;
    auto t2 = t;
    auto e2 = pair_gc::owner_t{};
    t2.add_mut(e2, {16, 16});
    REQUIRE(t2.check_tree());
    check_matches(t, before);
}

TEST_CASE("bts gc: leaves split in place through edit marks")
{
    auto e = pair_gc::owner_t{};
    auto t = pair_gc::empty();
    for (auto k : {0, 2, 4, 6, 8, 10, 12, 14})
        t.add_mut(e, {k, k});
    REQUIRE(t.check_tree());
    REQUIRE(t.depth == 1u);

    auto r = t.root;
    t.add_mut(e, {16, 16}); // both leaves full: the split is in place
    REQUIRE(t.check_tree());
    CHECK(t.root == r);
    CHECK(t.size == 9u);
    for (auto k : {0, 2, 4, 6, 8, 10, 12, 14, 16})
        REQUIRE(find_ptr(t, k) != nullptr);
}

TEST_CASE("bts gc: erase rebalancing results stay owned")
{
    auto e = pair_gc::owner_t{};
    auto t = pair_gc::empty();
    for (auto k : {0, 2, 4, 6, 8})
        t.add_mut(e, {k, k});
    REQUIRE(t.depth == 1u);

    // erasing into an underflow merges the leaves and collapses the
    // root; the merged leaf must remain owned by the edit
    t.sub_mut(e, 8);
    REQUIRE(t.depth == 0u);
    REQUIRE(t.check_tree());
    CHECK(t.size == 4u);

    auto r = t.root;
    t.sub_mut(e, 6); // no underflow: edited in place
    CHECK(t.root == r);
    REQUIRE(t.check_tree());
    CHECK(t.size == 3u);
}

TEST_CASE("bts gc: refreshing the owner protects shared structure")
{
    auto e      = pair_gc::owner_t{};
    auto t      = pair_gc::empty();
    auto oracle = std::map<int, int>{};
    for (auto i = 0; i < 20; ++i) {
        t.add_mut(e, {i * 2, i});
        oracle[i * 2] = i;
    }
    auto frozen = t; // no refcounts: sharing is invisible to the nodes

    // this is what persistent() does on the transient owner
    e = pair_gc::owner_t{};

    for (auto i = 0; i < 20; ++i)
        t.add_mut(e, {i * 2 + 1, -i});
    REQUIRE(t.check_tree());
    REQUIRE(frozen.check_tree());
    CHECK(t.size == 40u);
    CHECK(t.root != frozen.root);
    check_matches(frozen, oracle);
}

TEST_CASE("bts gc: copying an owner invalidates both copies")
{
    auto e = pair_gc::owner_t{};
    auto t = pair_gc::empty();
    t.add_mut(e, {0, 0});
    t.add_mut(e, {2, 0});
    auto r1 = t.root;

    auto e2 = e; // both tokens are refreshed by the copy
    t.add_mut(e, {4, 0});
    CHECK(t.root != r1);
    REQUIRE(t.check_tree());
    CHECK(t.size == 3u);

    auto r2 = t.root;
    t.add_mut(e2, {6, 0});
    CHECK(t.root != r2);
    REQUIRE(t.check_tree());
}

TEST_CASE("bts gc: mixed tape against an oracle")
{
    auto e       = pair_gc::owner_t{};
    auto t       = pair_gc::empty();
    auto oracle  = std::map<int, int>{};
    auto engine  = std::default_random_engine{42};
    auto key_gen = std::uniform_int_distribution<int>{0, 119};
    auto op_gen  = std::uniform_int_distribution<int>{0, 99};
    for (auto op = 0; op < 1500; ++op) {
        auto k  = key_gen(engine) * 2;
        auto oc = op_gen(engine);
        if (oc < 50) {
            t.add_mut(e, {k, op});
            oracle[k] = op;
        } else if (oc < 80) {
            t.sub_mut(e, k);
            oracle.erase(k);
        } else {
            auto old = oracle.count(k) ? oracle[k] : 0;
            t.template update_mut<project_second,
                                  default_int,
                                  combine_kv<std::pair<int, int>>>(
                e, k, [](int x) { return x + 7; });
            oracle[k] = old + 7;
        }
        REQUIRE(t.check_tree());
        REQUIRE(t.size == oracle.size());
    }
    check_matches(t, oracle);
}

// With its fake stack, the address sanitizer keeps local variables
// where the collector does not look for them, so nothing that is only
// held by the stack is guaranteed to survive a collection there.
#if !IMMER_ASAN_ENABLED

namespace {

// walks an array, running the collector whenever it stops to read at
// certain positions
struct collecting_iterator
{
    using iterator_category = std::forward_iterator_tag;
    using value_type        = std::pair<int, int>;
    using difference_type   = std::ptrdiff_t;
    using pointer           = const value_type*;
    using reference         = const value_type&;

    const value_type* p;

    reference operator*() const
    {
        if (p->first % 300 == 150)
            GC_gcollect();
        return *p;
    }

    collecting_iterator& operator++()
    {
        ++p;
        return *this;
    }

    collecting_iterator operator++(int)
    {
        auto copy = *this;
        ++p;
        return copy;
    }

    bool operator==(const collecting_iterator& other) const
    {
        return p == other.p;
    }
    bool operator!=(const collecting_iterator& other) const
    {
        return p != other.p;
    }
};

} // namespace

TEST_CASE("bts gc: building from a range survives collections")
{
    auto values = std::vector<std::pair<int, int>>{};
    for (auto i = 0; i < 2000; ++i)
        values.push_back({i, i * 2});
    auto first = collecting_iterator{values.data()};
    auto last  = collecting_iterator{values.data() + values.size()};

    // the collector runs while only part of the tree is built
    auto sorted = pair_gc::from_sorted(first, last);
    auto ranged = pair_gc::from_range(first, last);

    // whatever the collector took for garbage gets reused here
    for (auto round = 0; round < 2000; ++round)
        for (auto size = 16u; size <= 256u; size += 16u)
            std::memset(GC_malloc(size), 0xff, size);

    for (auto* t : {&sorted, &ranged}) {
        REQUIRE(t->check_tree());
        REQUIRE(t->size == values.size());
        auto it = values.begin();
        t->for_each_chunk([&](auto fst, auto lst) {
            for (; fst != lst; ++fst, ++it) {
                REQUIRE(it != values.end());
                REQUIRE(*fst == *it);
            }
        });
        REQUIRE(it == values.end());
    }
}

#endif // !IMMER_ASAN_ENABLED
