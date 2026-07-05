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

#include <algorithm>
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
    int operator()(const tracked& x) const { return x.value; }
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

using thr_map = btree<std::pair<throwing_key, int>,
                      first_fn,
                      std::less<throwing_key>,
                      immer::default_memory_policy,
                      2u,
                      2u>;

struct counting_equal
{
    static int& calls()
    {
        static int v = 0;
        return v;
    }
    template <typename A>
    bool operator()(const A& a, const A& b) const
    {
        ++calls();
        return a == b;
    }
};

template <typename Tree>
Tree make_tree(const std::vector<int>& keys, int val_tag)
{
    auto e = typename Tree::owner_t{};
    auto t = Tree::empty();
    for (auto k : keys)
        t.add_mut(e, {k, k * 10 + val_tag});
    return t;
}

template <typename Tree>
std::vector<std::pair<int, int>> collect(const Tree& t)
{
    auto out = std::vector<std::pair<int, int>>{};
    t.for_each_chunk([&](auto fst, auto lst) {
        for (; fst != lst; ++fst)
            out.push_back(*fst);
    });
    return out;
}

template <typename Tree>
void check_content(const Tree& t, const std::map<int, int>& expected)
{
    REQUIRE(t.check_tree());
    REQUIRE(t.size == expected.size());
    auto got = collect(t);
    auto exp =
        std::vector<std::pair<int, int>>{expected.begin(), expected.end()};
    REQUIRE(got == exp);
}

struct collecting_differ
{
    std::vector<int> added_keys;
    std::vector<int> removed_keys;
    std::vector<int> changed_keys;
    std::vector<int> event_keys;

    void added(const std::pair<int, int>& v)
    {
        added_keys.push_back(v.first);
        event_keys.push_back(v.first);
    }
    void removed(const std::pair<int, int>& v)
    {
        removed_keys.push_back(v.first);
        event_keys.push_back(v.first);
    }
    void changed(const std::pair<int, int>& a, const std::pair<int, int>& b)
    {
        CHECK(a.first == b.first);
        changed_keys.push_back(a.first);
        event_keys.push_back(a.first);
    }
};

} // namespace

TEST_CASE("bts algebra: union against an oracle")
{
    auto make_keys = [](int first, int stride, int count) {
        auto out = std::vector<int>{};
        for (auto i = 0; i < count; ++i)
            out.push_back(first + i * stride);
        return out;
    };
    auto cases = std::vector<std::pair<std::vector<int>, std::vector<int>>>{
        {{}, {}},
        {{1}, {}},
        {{}, {1}},
        {make_keys(0, 2, 150), make_keys(100, 3, 130)},  // overlapping
        {make_keys(0, 2, 100), make_keys(1000, 2, 100)}, // disjoint
        {make_keys(0, 1, 300), make_keys(100, 1, 50)},   // contained
        {make_keys(0, 1, 5), make_keys(2, 1, 400)},      // small vs large
    };
    for (auto& c : cases) {
        auto a = make_tree<pair_small>(c.first, 1);
        auto b = make_tree<pair_small>(c.second, 2);
        auto u = a.union_keep_other(b);

        auto expected = std::map<int, int>{};
        for (auto k : c.first)
            expected[k] = k * 10 + 1;
        for (auto k : c.second)
            expected[k] = k * 10 + 2; // the other side wins
        check_content(u, expected);

        // both inputs are preserved
        REQUIRE(a.check_tree());
        REQUIRE(b.check_tree());
        CHECK(a.size == c.first.size());
        CHECK(b.size == c.second.size());
    }
}

TEST_CASE("bts algebra: union with a resolver")
{
    auto a       = make_tree<pair_small>({0, 2, 4, 6, 8}, 1);
    auto b       = make_tree<pair_small>({4, 6, 10}, 2);
    auto resolve = [](const std::pair<int, int>& x,
                      const std::pair<int, int>& y) {
        return std::pair<int, int>{x.first, x.second + y.second};
    };
    auto u = a.union_resolve(b, resolve);

    auto expected = std::map<int, int>{
        {0, 1}, {2, 21}, {4, 41 + 42}, {6, 61 + 62}, {8, 81}, {10, 102}};
    check_content(u, expected);
}

TEST_CASE("bts algebra: union fast paths")
{
    auto keys = spread_keys(1000, 2);
    auto a    = make_tree<pair_set>(keys, 1);

    CHECK(a.union_keep_other(a).root == a.root);

    auto b = make_tree<pair_set>(spread_keys(500, 2, 5000), 2);
    auto u = a.union_keep_other(b);
    REQUIRE(u.check_tree());
    CHECK(u.size == 1500u);
    CHECK(collect(u).front().first == 0);
    CHECK(collect(u).back().first == 5000 + 499 * 2);
}

TEST_CASE("bts algebra: intersect against an oracle")
{
    auto a = make_tree<pair_small>(spread_keys(200, 2), 1);     // 0, 2, ...
    auto b = make_tree<pair_small>(spread_keys(150, 3, 30), 2); // 30, 33, ...

    auto i        = a.intersect(b);
    auto expected = std::map<int, int>{};
    for (auto k : spread_keys(200, 2))
        if (k >= 30 && k <= 30 + 149 * 3 && (k - 30) % 3 == 0)
            expected[k] = k * 10 + 1; // this tree's elements are kept
    check_content(i, expected);

    CHECK(a.intersect(a).root == a.root);
    auto d = make_tree<pair_small>(spread_keys(10, 2, 10000), 2);
    CHECK(a.intersect(d).size == 0u);
    CHECK(d.intersect(a).size == 0u);

    // small versus large in both directions
    auto s  = make_tree<pair_small>({40, 42, 41}, 3);
    auto i2 = a.intersect(s);
    check_content(i2, {{40, 401}, {42, 421}});
    auto i3 = s.intersect(a);
    check_content(i3, {{40, 403}, {42, 423}});
}

TEST_CASE("bts algebra: difference against an oracle")
{
    auto a = make_tree<pair_small>(spread_keys(200, 2), 1);
    auto b = make_tree<pair_small>(spread_keys(150, 3, 30), 2);

    auto d        = a.difference(b);
    auto expected = std::map<int, int>{};
    for (auto k : spread_keys(200, 2)) {
        auto in_b = k >= 30 && k <= 30 + 149 * 3 && (k - 30) % 3 == 0;
        if (!in_b)
            expected[k] = k * 10 + 1;
    }
    check_content(d, expected);

    CHECK(a.difference(a).size == 0u);
    auto far = make_tree<pair_small>(spread_keys(10, 2, 10000), 2);
    CHECK(a.difference(far).root == a.root);
    auto everything = make_tree<pair_small>(spread_keys(1000, 1), 2);
    CHECK(a.difference(everything).size == 0u);
}

TEST_CASE("bts algebra: equality skips shared subtrees")
{
    auto keys = spread_keys(20000, 2);
    auto a    = make_tree<pair_set>(keys, 1);

    counting_equal::calls() = 0;
    CHECK(a.template equals<counting_equal>(a));
    CHECK(counting_equal::calls() == 0); // identity

    auto b = a.add({100, 9999}).add({100, 1001});
    REQUIRE(collect(b) == collect(a));
    counting_equal::calls() = 0;
    CHECK(a.template equals<counting_equal>(b));
    CHECK(counting_equal::calls() < 300); // shared subtrees skipped

    auto c = make_tree<pair_set>(keys, 1); // equal, nothing shared
    counting_equal::calls() = 0;
    CHECK(a.template equals<counting_equal>(c));
    CHECK(counting_equal::calls() >= 20000);

    CHECK(!a.template equals<counting_equal>(a.add({-1, 0})));
    CHECK(!a.template equals<counting_equal>(a.sub(100)));
    CHECK(!a.template equals<counting_equal>(a.add({100, 42})));
}

TEST_CASE("bts algebra: diff against an oracle")
{
    auto oracle_diff = [](const std::map<int, int>& old_,
                          const std::map<int, int>& new_) {
        auto added = std::vector<int>{}, removed = std::vector<int>{},
             changed = std::vector<int>{};
        for (auto& kv : old_) {
            auto it = new_.find(kv.first);
            if (it == new_.end())
                removed.push_back(kv.first);
            else if (it->second != kv.second)
                changed.push_back(kv.first);
        }
        for (auto& kv : new_)
            if (!old_.count(kv.first))
                added.push_back(kv.first);
        return std::make_tuple(added, removed, changed);
    };

    auto engine  = std::default_random_engine{42};
    auto key_gen = std::uniform_int_distribution<int>{0, 399};
    auto old_o   = std::map<int, int>{};
    auto new_o   = std::map<int, int>{};
    auto olds    = std::vector<int>{};
    auto news    = std::vector<int>{};
    for (auto i = 0; i < 300; ++i) {
        auto ka   = key_gen(engine);
        auto kb   = key_gen(engine);
        old_o[ka] = ka * 10 + 1;
        new_o[kb] = kb * 10 + (kb % 3 == 0 ? 1 : 2);
        olds.push_back(ka);
        news.push_back(kb);
    }
    // make values agree where we want no change reported
    for (auto& kv : new_o)
        if (old_o.count(kv.first) && kv.first % 2 == 0)
            kv.second = old_o[kv.first];

    auto a = pair_small::empty();
    auto b = pair_small::empty();
    {
        auto e = pair_small::owner_t{};
        for (auto& kv : old_o)
            a.add_mut(e, {kv.first, kv.second});
        for (auto& kv : new_o)
            b.add_mut(e, {kv.first, kv.second});
    }

    auto d = collecting_differ{};
    a.template diff<std::equal_to<std::pair<int, int>>>(b, d);

    auto expected = oracle_diff(old_o, new_o);
    CHECK(d.added_keys == std::get<0>(expected));
    CHECK(d.removed_keys == std::get<1>(expected));
    CHECK(d.changed_keys == std::get<2>(expected));
    CHECK(std::is_sorted(d.event_keys.begin(), d.event_keys.end()));
}

TEST_CASE("bts algebra: diff skips shared subtrees")
{
    auto a = make_tree<pair_set>(spread_keys(20000, 2), 1);
    auto b = a.add({101, 0}).sub(200).add({300, 42});

    auto d                  = collecting_differ{};
    counting_equal::calls() = 0;
    a.template diff<counting_equal>(b, d);
    CHECK(d.added_keys == std::vector<int>{101});
    CHECK(d.removed_keys == std::vector<int>{200});
    CHECK(d.changed_keys == std::vector<int>{300});
    CHECK(counting_equal::calls() < 300);
    CHECK(std::is_sorted(d.event_keys.begin(), d.event_keys.end()));

    // diffing against the empty tree drains one side
    auto e  = pair_set::empty();
    auto d2 = collecting_differ{};
    a.template diff<counting_equal>(e, d2);
    CHECK(d2.removed_keys.size() == a.size);
    auto d3 = collecting_differ{};
    e.template diff<counting_equal>(a, d3);
    CHECK(d3.added_keys.size() == a.size);
}

#ifndef IMMER_NO_EXCEPTIONS

TEST_CASE("bts algebra: strong exception safety with throwing values")
{
    auto e    = tracked_small::owner_t{};
    auto base = tracked_small::empty();
    for (auto i = 0; i < 85; ++i)
        base.add_mut(e, tracked{2 * i});
    auto other = tracked_small::empty();
    for (auto i = 0; i < 40; ++i)
        other.add_mut(e, tracked{3 * i});
    REQUIRE(base.check_tree());
    REQUIRE(other.check_tree());

    auto resolve = [](const tracked&, const tracked& b) -> const tracked& {
        return b;
    };
    auto ops = std::vector<std::function<void()>>{
        [&] { base.template do_union<true>(base, other, resolve); },
        [&] { base.intersect(other); },
        [&] { base.difference(other); }};
    for (auto& op : ops) {
        auto before = tracked::instances();
        for (auto countdown = 0;; ++countdown) {
            REQUIRE(countdown < 100000);
            tracked::copies_until_throw() = countdown;
            auto done                     = false;
            try {
                op();
                tracked::copies_until_throw() = -1;
                done                          = true;
            } catch (const std::runtime_error&) {
                tracked::copies_until_throw() = -1;
                REQUIRE(tracked::instances() == before);
                REQUIRE(base.check_tree());
                REQUIRE(other.check_tree());
            }
            if (done)
                break;
        }
        tracked::copies_until_throw() = -1;
        REQUIRE(tracked::instances() == before);
    }
}

TEST_CASE("bts algebra: strong exception safety with throwing keys")
{
    auto e    = thr_map::owner_t{};
    auto base = thr_map::empty();
    for (auto i = 0; i < 40; ++i)
        base.add_mut(e, {throwing_key{pad(2 * i)}, i});
    auto other = thr_map::empty();
    for (auto i = 0; i < 30; ++i)
        other.add_mut(e, {throwing_key{pad(3 * i)}, i});

    auto ops = std::vector<std::function<void()>>{
        [&] { base.union_keep_other(other); },
        [&] { base.intersect(other); },
        [&] { base.difference(other); }};
    for (auto& op : ops) {
        for (auto countdown = 0;; ++countdown) {
            REQUIRE(countdown < 100000);
            throwing_key::copies_until_throw() = countdown;
            auto done                          = false;
            try {
                op();
                throwing_key::copies_until_throw() = -1;
                done                               = true;
            } catch (const std::runtime_error&) {
                throwing_key::copies_until_throw() = -1;
                REQUIRE(base.check_tree());
                REQUIRE(other.check_tree());
            }
            if (done)
                break;
        }
        throwing_key::copies_until_throw() = -1;
    }
}

#endif // IMMER_NO_EXCEPTIONS
