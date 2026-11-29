//
// immer: immutable data structures for C++
// Copyright (C) 2016, 2017, 2018 Juan Pedro Bolivar Puente
//
// This software is distributed under the Boost Software License, Version 1.0.
// See accompanying file LICENSE or copy at http://boost.org/LICENSE_1_0.txt
//

#include <immer/detail/bts/btree.hpp>
#include <immer/memory_policy.hpp>

#include "test/detail/bts/util.hpp"

#include <catch2/catch_test_macros.hpp>

#include <functional>
#include <map>
#include <random>
#include <stdexcept>
#include <utility>
#include <vector>

using namespace immer::detail::bts;
using namespace btstest;

namespace {

struct tracked_key_fn
{
    int operator()(const tracked& x) const noexcept { return x.value; }
};

using pair_small = btree<std::pair<int, int>,
                         first_fn,
                         std::less<int>,
                         immer::default_memory_policy,
                         2u,
                         2u>;

using pair_set = btree<std::pair<int, int>,
                       first_fn,
                       std::less<int>,
                       immer::default_memory_policy,
                       5u,
                       5u>;

using tracked_small = btree<tracked,
                            tracked_key_fn,
                            std::less<int>,
                            immer::default_memory_policy,
                            2u,
                            2u>;

struct throwing_assign
{
    int key;
    int value;

    throwing_assign(int key_ = 0, int value_ = 0)
        : key{key_}
        , value{value_}
    {
    }

    throwing_assign(const throwing_assign&)            = default;
    throwing_assign(throwing_assign&&) noexcept        = default;
    throwing_assign& operator=(const throwing_assign&) = default;
    throwing_assign& operator=(throwing_assign&&)
    {
        key = 1000;
        throw std::runtime_error{"move assignment"};
    }
};

struct throwing_assign_key_fn
{
    int operator()(const throwing_assign& x) const noexcept { return x.key; }
};

using throwing_assign_tree = btree<throwing_assign,
                                   throwing_assign_key_fn,
                                   std::less<int>,
                                   immer::default_memory_policy,
                                   2u,
                                   2u>;

struct project_throwing_assign_value
{
    int operator()(const throwing_assign& x) const noexcept { return x.value; }
};

struct combine_throwing_assign
{
    throwing_assign operator()(int key, int value) const
    {
        return {key, value};
    }
};

// a key that is cheap to move but whose copies may throw
struct counted_key
{
    // negative means never throw
    static int& copies_until_throw()
    {
        static int v = -1;
        return v;
    }

    int value;

    explicit counted_key(int v) noexcept
        : value{v}
    {
    }

    counted_key(const counted_key& other)
        : value{other.value}
    {
#ifndef IMMER_NO_EXCEPTIONS
        if (copies_until_throw() == 0)
            throw std::runtime_error{"dada!"};
#endif
        if (copies_until_throw() > 0)
            --copies_until_throw();
    }

    counted_key(counted_key&&) noexcept            = default;
    counted_key& operator=(counted_key&&) noexcept = default;

    bool operator<(const counted_key& other) const
    {
        return value < other.value;
    }
};

// derives the key by value: deriving it never throws, even though
// copying the result may
struct derived_key_fn
{
    counted_key operator()(const std::pair<int, int>& x) const noexcept
    {
        return counted_key{x.first};
    }
};

using derived_key_tree = btree<std::pair<int, int>,
                               derived_key_fn,
                               std::less<counted_key>,
                               immer::default_memory_policy,
                               2u,
                               2u>;

// stores the key, which is handed out by reference: deriving it
// never throws, but taking a copy of it may
struct stored_key_fn
{
    const counted_key&
    operator()(const std::pair<counted_key, int>& x) const noexcept
    {
        return x.first;
    }
};

using stored_key_tree = btree<std::pair<counted_key, int>,
                              stored_key_fn,
                              std::less<counted_key>,
                              immer::default_memory_policy,
                              2u,
                              2u>;

// copyable, but not assignable
struct fixed
{
    const int key;
    const int value;

    fixed(int k, int v = 0)
        : key{k}
        , value{v}
    {
    }

    // user provided, to keep the type from being trivially copyable
    fixed(const fixed& other)
        : key{other.key}
        , value{other.value}
    {
    }

    bool operator<(const fixed& other) const { return key < other.key; }
};

struct fixed_key_fn
{
    const int& operator()(const fixed& x) const noexcept { return x.key; }
};

// values that can not be assigned, with keys that can
using fixed_map = btree<fixed,
                        fixed_key_fn,
                        std::less<int>,
                        immer::default_memory_policy,
                        2u,
                        2u>;

// neither the values nor the keys can be assigned
using fixed_set = btree<fixed,
                        identity_fn,
                        std::less<fixed>,
                        immer::default_memory_policy,
                        2u,
                        2u>;

struct project_fixed_value
{
    int operator()(const fixed& x) const noexcept { return x.value; }
};

struct combine_fixed
{
    fixed operator()(int key, int value) const { return {key, value}; }
};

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

TEST_CASE("bts transient: add_mut edits owned nodes in place")
{
    auto e = pair_small::owner_t{};
    auto t = pair_small::empty();

    t.add_mut(e, {0, 0});
    auto r1 = t.root;
    {
        auto em = pair_small::empty();
        CHECK(r1 != em.root); // the shared empty leaf is never mutated
    }
    t.add_mut(e, {2, 0});
    CHECK(t.root == r1);
    t.add_mut(e, {4, 0});
    CHECK(t.root == r1);
    t.add_mut(e, {6, 0});
    CHECK(t.root == r1); // in-place inserts while the leaf has room
    REQUIRE(t.check_tree());
    CHECK(t.size == 4u);
    CHECK(t.depth == 0u);

    t.add_mut(e, {8, 0}); // overflows the leaf, the root grows
    CHECK(t.root != r1);
    CHECK(t.depth == 1u);
    REQUIRE(t.check_tree());

    auto r2 = t.root;
    t.add_mut(e, {10, 0});
    CHECK(t.root == r2); // the inner root is edited in place
    REQUIRE(t.check_tree());
    CHECK(t.size == 6u);
}

TEST_CASE("bts transient: replacements avoid throwing move assignment")
{
    auto e = throwing_assign_tree::owner_t{};
    auto t = throwing_assign_tree::empty();
    t.add_mut(e, {1, 10});
    t.add_mut(e, {2, 20});
    t.add_mut(e, {3, 30});

    t.add_mut(e, {2, 200});
    REQUIRE(t.check_tree());
    REQUIRE(find_ptr(t, 2) != nullptr);
    CHECK(find_ptr(t, 2)->value == 200);

    t.template update_if_exists_mut<project_throwing_assign_value,
                                    combine_throwing_assign>(
        e, 2, [](int v) { return v + 1; });
    REQUIRE(t.check_tree());
    REQUIRE(find_ptr(t, 2) != nullptr);
    CHECK(find_ptr(t, 2)->value == 201);
}

TEST_CASE("bts transient: mixed tape against an oracle")
{
    auto run = [](auto tree, int universe, int n_ops, unsigned seed) {
        using tree_t = decltype(tree);
        auto e       = typename tree_t::owner_t{};
        auto engine  = std::default_random_engine{seed};
        auto key_gen = std::uniform_int_distribution<int>{0, universe - 1};
        auto op_gen  = std::uniform_int_distribution<int>{0, 99};
        auto oracle  = std::map<int, int>{};
        for (auto op = 0; op < n_ops; ++op) {
            auto k  = key_gen(engine) * 2;
            auto oc = op_gen(engine);
            if (oc < 50) {
                tree.add_mut(e, {k, op});
                oracle[k] = op;
            } else if (oc < 80) {
                tree.sub_mut(e, k);
                oracle.erase(k);
            } else {
                auto old = oracle.count(k) ? oracle[k] : 0;
                tree.template update_mut<project_second,
                                         default_int,
                                         combine_kv<std::pair<int, int>>>(
                    e, k, [](int x) { return x + 7; });
                oracle[k] = old + 7;
            }
            REQUIRE(tree.check_tree());
            REQUIRE(tree.size == oracle.size());
        }
        check_matches(tree, oracle);
    };
    run(pair_small::empty(), 150, 3000, 42);
    run(pair_set::empty(), 2000, 6000, 1984);
}

TEST_CASE("bts transient: frozen copies are preserved")
{
    auto e      = pair_small::owner_t{};
    auto t      = pair_small::empty();
    auto oracle = std::map<int, int>{};
    auto snaps  = std::vector<std::pair<pair_small, std::map<int, int>>>{};

    auto engine  = std::default_random_engine{7};
    auto key_gen = std::uniform_int_distribution<int>{0, 99};
    auto op_gen  = std::uniform_int_distribution<int>{0, 99};
    for (auto op = 0; op < 2000; ++op) {
        auto k = key_gen(engine) * 2;
        if (op_gen(engine) < 60) {
            t.add_mut(e, {k, op});
            oracle[k] = op;
        } else {
            t.sub_mut(e, k);
            oracle.erase(k);
        }
        REQUIRE(t.check_tree());
        if (op % 200 == 0)
            snaps.emplace_back(t, oracle); // freeze a copy mid-batch
    }
    check_matches(t, oracle);
    for (auto& s : snaps)
        check_matches(s.first, s.second);
}

TEST_CASE("bts transient: owned fast paths never copy values")
{
    REQUIRE(tracked::instances() == 0);
    {
        auto e = tracked_small::owner_t{};
        auto t = tracked_small::empty();

        // while the tree is uniquely owned and no node overflows or
        // underflows, insertion and erasure move values but never
        // copy them
        tracked::copies_until_throw() = 0;
        t.add_mut(e, tracked{0});
        t.add_mut(e, tracked{2});
        t.add_mut(e, tracked{4});
        t.add_mut(e, tracked{6});
        REQUIRE(t.check_tree());
        CHECK(t.size == 4u);

        t.sub_mut(e, 4);
        REQUIRE(t.check_tree());
        CHECK(t.size == 3u);
        tracked::copies_until_throw() = -1;

        t.add_mut(e, tracked{4});
        t.add_mut(e, tracked{8}); // overflow: this one copies
        REQUIRE(t.check_tree());
        CHECK(t.size == 5u);
    }
    CHECK(tracked::instances() == 0);
}

namespace {

template <typename Tree>
std::size_t count_leaves(const Tree& t)
{
    auto n = std::size_t{0};
    t.for_each_chunk([&](auto, auto) { ++n; });
    return n;
}

} // namespace

TEST_CASE("bts transient: full leaves donate to a sibling instead of "
          "splitting")
{
    REQUIRE(tracked::instances() == 0);
    {
        auto e = tracked_small::owner_t{};
        auto t = tracked_small::empty();
        // 0..6 fill the root leaf, 8 splits it into [0 2 4] [6 8],
        // 10 and 12 refill the rightmost leaf
        for (auto k : {0, 2, 4, 6, 8, 10, 12})
            t.add_mut(e, tracked{k});
        REQUIRE(t.check_tree());
        REQUIRE(t.depth == 1u);
        REQUIRE(count_leaves(t) == 2u);

        // the target leaf is full but its left sibling has room: the
        // insert donates in place, without splitting or copying
        auto root_before              = t.root;
        tracked::copies_until_throw() = 0;
        t.add_mut(e, tracked{14});
        tracked::copies_until_throw() = -1;
        REQUIRE(t.check_tree());
        CHECK(t.root == root_before);
        CHECK(count_leaves(t) == 2u);
        CHECK(t.size == 8u);
        for (auto k : {0, 2, 4, 6, 8, 10, 12, 14})
            CHECK(find_ptr(t, k) != nullptr);

        // both leaves are full now: the next insert splits again
        t.add_mut(e, tracked{16});
        REQUIRE(t.check_tree());
        CHECK(count_leaves(t) == 3u);
        CHECK(t.size == 9u);
    }
    CHECK(tracked::instances() == 0);
}

TEST_CASE("bts transient: donation may re-route the insertion")
{
    auto e      = pair_small::owner_t{};
    auto t      = pair_small::empty();
    auto oracle = std::map<int, int>{};
    // shape [0 2 4] [6 8 10 12] as above
    for (auto k : {0, 2, 4, 6, 8, 10, 12}) {
        t.add_mut(e, {k, k});
        oracle[k] = k;
    }
    // 7 descends into the full rightmost leaf; the donation moves 6
    // to the left sibling and 7 must follow it there
    t.add_mut(e, {7, 7});
    oracle[7] = 7;
    REQUIRE(t.check_tree());
    check_matches(t, oracle);
}

TEST_CASE("bts transient: donation packs transient batches tightly")
{
    // sequential fill leaves every abandoned leaf full
    {
        auto e = pair_small::owner_t{};
        auto t = pair_small::empty();
        for (auto i = 0; i < 64; ++i)
            t.add_mut(e, {2 * i, i});
        REQUIRE(t.check_tree());
        CHECK(count_leaves(t) <= 17u); // 16 leaves + trailing slack
    }
    {
        auto e = pair_set::owner_t{};
        auto t = pair_set::empty();
        for (auto i = 0; i < 4000; ++i)
            t.add_mut(e, {2 * i, i});
        REQUIRE(t.check_tree());
        CHECK(count_leaves(t) <= 130u); // ceil(4000/32) + slack
    }
    // random fill converges beyond the classical ln 2
    {
        auto e       = pair_set::owner_t{};
        auto t       = pair_set::empty();
        auto engine  = std::default_random_engine{42};
        auto key_gen = std::uniform_int_distribution<int>{0, 1 << 20};
        auto n       = 0;
        while (n < 4000) {
            auto k = key_gen(engine);
            if (!find_ptr(t, k)) {
                t.add_mut(e, {k, n});
                ++n;
            }
        }
        REQUIRE(t.check_tree());
        CHECK(count_leaves(t) <= 165u); // fill >= 75%, vs ln 2 = 69%
    }
}

TEST_CASE("bts transient: donation respects shared structure")
{
    auto e    = pair_small::owner_t{};
    auto base = pair_small::empty();
    auto all  = std::map<int, int>{};
    for (auto i = 0; i < 128; ++i) {
        base.add_mut(e, {2 * i, i});
        all[2 * i] = i;
    }
    REQUIRE(base.check_tree());

    // `t` shares its leaves with `base` while owning a fresh spine,
    // so donation must skip the shared siblings
    auto t      = base.drop(16);
    auto oracle = std::map<int, int>{all.begin(), all.end()};
    for (auto i = 0; i < 16; ++i)
        oracle.erase(2 * i);

    auto e2      = pair_small::owner_t{};
    auto engine  = std::default_random_engine{21};
    auto key_gen = std::uniform_int_distribution<int>{0, 299};
    auto op_gen  = std::uniform_int_distribution<int>{0, 99};
    for (auto op = 0; op < 500; ++op) {
        auto k = key_gen(engine);
        if (op_gen(engine) < 70) {
            t.add_mut(e2, {k, op});
            oracle[k] = op;
        } else {
            t.sub_mut(e2, k);
            oracle.erase(k);
        }
        REQUIRE(t.check_tree());
        REQUIRE(t.size == oracle.size());
    }
    check_matches(t, oracle);

    // the original never notices
    REQUIRE(base.check_tree());
    check_matches(base, all);
}

TEST_CASE("bts transient: leaves split in place when the parent has room")
{
    static_assert(tracked_small::inplace_split,
                  "nothrow moves and keys should enable in-place splits");
    REQUIRE(tracked::instances() == 0);
    {
        auto e = tracked_small::owner_t{};
        auto t = tracked_small::empty();
        // packs two full leaves under the root, as above
        for (auto k : {0, 2, 4, 6, 8, 10, 12, 14})
            t.add_mut(e, tracked{k});
        REQUIRE(t.check_tree());
        REQUIRE(t.depth == 1u);
        REQUIRE(count_leaves(t) == 2u);

        // both leaves are full and no donation is possible: the
        // target leaf keeps itself as the left half and only the
        // right sibling is allocated; nothing is copied and the
        // parent absorbs the split in place
        auto root_before              = t.root;
        auto child_before             = t.root->children()[1u];
        tracked::copies_until_throw() = 0;
        t.add_mut(e, tracked{16});
        tracked::copies_until_throw() = -1;
        REQUIRE(t.check_tree());
        CHECK(t.root == root_before);
        CHECK(t.root->children()[1u] == child_before);
        CHECK(count_leaves(t) == 3u);
        CHECK(t.size == 9u);
        for (auto k : {0, 2, 4, 6, 8, 10, 12, 14, 16})
            CHECK(find_ptr(t, k) != nullptr);
    }
    CHECK(tracked::instances() == 0);
}

TEST_CASE("bts transient: in-place splits never copy a derived key")
{
    static_assert(derived_key_tree::inplace_split,
                  "deriving the key by value does not need nothrow copies");
    auto e = derived_key_tree::owner_t{};
    auto t = derived_key_tree::empty();
    // packs two full leaves under the root, as above
    for (auto k : {0, 2, 4, 6, 8, 10, 12, 14})
        t.add_mut(e, {k, k});
    REQUIRE(t.check_tree());
    REQUIRE(t.depth == 1u);
    REQUIRE(count_leaves(t) == 2u);

    // the separator of the new sibling is moved into the parent: a
    // copy of it past the point where the leaf was split could tear
    // the tree apart
    auto root_before                  = t.root;
    auto child_before                 = t.root->children()[1u];
    counted_key::copies_until_throw() = 0;
    t.add_mut(e, {16, 16});
    counted_key::copies_until_throw() = -1;
    REQUIRE(t.check_tree());
    CHECK(t.root == root_before);
    CHECK(t.root->children()[1u] == child_before);
    CHECK(count_leaves(t) == 3u);
    CHECK(t.size == 9u);
    for (auto k : {0, 2, 4, 6, 8, 10, 12, 14, 16})
        CHECK(find_ptr(t, counted_key{k}) != nullptr);
}

namespace {

template <typename Tree, typename Value, typename Key>
void check_unassignable(Value make_value(int, int), Key make_key(int))
{
    auto run = [&](int universe, int n_ops, unsigned seed) {
        auto e       = typename Tree::owner_t{};
        auto tree    = Tree::empty();
        auto engine  = std::default_random_engine{seed};
        auto key_gen = std::uniform_int_distribution<int>{0, universe - 1};
        auto op_gen  = std::uniform_int_distribution<int>{0, 99};
        auto oracle  = std::map<int, int>{};
        auto snaps   = std::vector<std::pair<Tree, std::map<int, int>>>{};
        for (auto op = 0; op < n_ops; ++op) {
            auto k = key_gen(engine);
            if (op_gen(engine) < 65) {
                tree.add_mut(e, make_value(k, op));
                oracle[k] = op;
            } else {
                tree.sub_mut(e, make_key(k));
                oracle.erase(k);
            }
            REQUIRE(tree.check_tree());
            REQUIRE(tree.size == oracle.size());
            if (op % 500 == 0)
                snaps.emplace_back(tree, oracle); // freeze a copy mid-batch
        }
        snaps.emplace_back(tree, oracle);
        for (auto& s : snaps) {
            REQUIRE(s.first.check_tree());
            REQUIRE(s.first.size == s.second.size());
            for (auto& kv : s.second) {
                auto p = find_ptr(s.first, make_key(kv.first));
                REQUIRE(p != nullptr);
                REQUIRE(p->value == kv.second);
            }
        }
    };
    run(40, 1000, 42);
    run(1000, 3000, 1984);
}

} // namespace

TEST_CASE("bts transient: values that can not be assigned")
{
    static_assert(!std::is_move_assignable<fixed>::value, "");
    static_assert(!fixed_map::inplace_values, "");
    static_assert(!fixed_set::inplace_values && !fixed_set::inplace_keys, "");

    // the in-place paths are compiled out and every edit falls back
    // to copying the node
    check_unassignable<fixed_map, fixed, int>(
        [](int k, int v) { return fixed{k, v}; }, [](int k) { return k; });
    check_unassignable<fixed_set, fixed, fixed>(
        [](int k, int v) { return fixed{k, v}; },
        [](int k) { return fixed{k}; });

    auto e = fixed_map::owner_t{};
    auto t = fixed_map::empty();
    for (auto i = 0; i < 100; ++i)
        t.add_mut(e, {i, i});
    t.template update_mut<project_fixed_value,
                          immer::detail::constantly<int, 0>,
                          combine_fixed>(e, 50, [](int v) { return v + 1; });
    t.template update_mut<project_fixed_value,
                          immer::detail::constantly<int, 0>,
                          combine_fixed>(e, 500, [](int v) { return v + 1; });
    t.template update_if_exists_mut<project_fixed_value, combine_fixed>(
        e, 51, [](int v) { return v + 2; });
    REQUIRE(t.check_tree());
    CHECK(t.size == 101u);
    CHECK(find_ptr(t, 50)->value == 51);
    CHECK(find_ptr(t, 500)->value == 1);
    CHECK(find_ptr(t, 51)->value == 53);
}

#ifndef IMMER_NO_EXCEPTIONS

namespace {

// tries every point at which copying a key can fail while inserting
// into an uniquely owned tree, which takes all the in-place paths
template <typename Tree, typename Value>
void check_owned_key_exception_safety(Value make_value(int))
{
    for (auto base_n = 1; base_n < 90; ++base_n) {
        for (auto key : {-1, base_n | 1, 2 * base_n + 1, 2 * (base_n / 2)}) {
            // a fresh tree every time, so that it is fully owned and
            // each insertion finds the leaves as full as they get
            auto e    = typename Tree::owner_t{};
            auto base = Tree::empty();
            for (auto i = 0; i < base_n; ++i)
                base.add_mut(e, make_value(2 * i));
            REQUIRE(base.check_tree());
            auto existing = find_ptr(base, counted_key{key}) != nullptr;
            auto size     = base.size;
            for (auto countdown = 0;; ++countdown) {
                REQUIRE(countdown < 10000);
                counted_key::copies_until_throw() = countdown;
                auto done                         = false;
                try {
                    base.add_mut(e, make_value(key));
                    counted_key::copies_until_throw() = -1;
                    REQUIRE(base.check_tree());
                    REQUIRE(base.size == size + (existing ? 0u : 1u));
                    done = true;
                } catch (const std::runtime_error&) {
                    counted_key::copies_until_throw() = -1;
                    REQUIRE(base.check_tree());
                    REQUIRE(base.size == size);
                    REQUIRE((find_ptr(base, counted_key{key}) != nullptr) ==
                            existing);
                }
                if (done)
                    break;
            }
            for (auto i = 0; i < base_n; ++i)
                REQUIRE(find_ptr(base, counted_key{2 * i}) != nullptr);
            REQUIRE(find_ptr(base, counted_key{key}) != nullptr);
        }
    }
}

} // namespace

TEST_CASE("bts transient: exception safety with throwing key copies")
{
    static_assert(stored_key_tree::inplace_donate,
                  "donations stage their separator, so keys may throw");
    static_assert(!stored_key_tree::inplace_split,
                  "a stored key must be copied to become a separator");
    check_owned_key_exception_safety<derived_key_tree, std::pair<int, int>>(
        [](int k) { return std::pair<int, int>{k, k}; });
    check_owned_key_exception_safety<stored_key_tree,
                                     std::pair<counted_key, int>>(
        [](int k) { return std::pair<counted_key, int>{counted_key{k}, k}; });
}

TEST_CASE("bts transient: exception safety with shared structure")
{
    for (auto base_n : {5, 21, 85}) {
        auto e    = tracked_small::owner_t{};
        auto base = tracked_small::empty();
        for (auto i = 0; i < base_n; ++i)
            base.add_mut(e, tracked{2 * i});
        REQUIRE(base.check_tree());

        auto frozen = base; // sharing forbids in-place edits

        for (auto key : {-1, base_n | 1, 2 * base_n + 1, 2 * (base_n / 2)}) {
            auto before   = tracked::instances();
            auto existing = find_ptr(base, key) != nullptr;
            for (auto countdown = 0;; ++countdown) {
                REQUIRE(countdown < 10000);
                tracked::copies_until_throw() = countdown;
                auto done                     = false;
                try {
                    base.add_mut(e, tracked{key});
                    tracked::copies_until_throw() = -1;
                    REQUIRE(base.check_tree());
                    REQUIRE(base.size == frozen.size + (existing ? 0u : 1u));
                    done = true;
                } catch (const std::runtime_error&) {
                    tracked::copies_until_throw() = -1;
                    REQUIRE(tracked::instances() == before);
                    REQUIRE(base.check_tree());
                    REQUIRE(frozen.check_tree());
                    REQUIRE(base.size == frozen.size);
                }
                if (done)
                    break;
            }
            tracked::copies_until_throw() = -1;
            // undo for the next round
            base.sub_mut(e, key);
            if (existing)
                base.add_mut(e, tracked{key});
            REQUIRE(base.size == frozen.size);
        }

        REQUIRE(frozen.check_tree());
        REQUIRE(frozen.size == static_cast<size_t>(base_n));
        for (auto i = 0; i < base_n; ++i)
            REQUIRE(find_ptr(frozen, 2 * i) != nullptr);
    }
    CHECK(tracked::instances() == 0);
}

#endif // IMMER_NO_EXCEPTIONS
