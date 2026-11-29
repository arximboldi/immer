//
// immer: immutable data structures for C++
// Copyright (C) 2016, 2017, 2018 Juan Pedro Bolivar Puente
//
// This software is distributed under the Boost Software License, Version 1.0.
// See accompanying file LICENSE or copy at http://boost.org/LICENSE_1_0.txt
//

#ifndef SORTED_TABLE_T
#error "define the table template to use in SORTED_TABLE_T"
#include <immer/sorted_table.hpp>
#define SORTED_TABLE_T ::immer::sorted_table
#endif

#include <immer/algorithm.hpp>

#include "test/util.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <map>
#include <random>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

struct item
{
    int id;
    int value;

    item(int id_ = 0, int value_ = 0)
        : id{id_}
        , value{value_}
    {
    }

    bool operator==(const item& other) const
    {
        return id == other.id && value == other.value;
    }
};

template <typename Table, typename Oracle>
void check_equals_oracle(const Table& t, const Oracle& oracle)
{
    REQUIRE(t.impl().check_tree());
    REQUIRE(t.size() == oracle.size());
    auto it = t.begin();
    for (auto& kv : oracle) {
        REQUIRE(it != t.end());
        REQUIRE(it->id == kv.first);
        REQUIRE(it->value == kv.second);
        ++it;
    }
    REQUIRE(it == t.end());
}

} // namespace

TEST_CASE("sorted_table: instantiation and basic queries")
{
    auto t = SORTED_TABLE_T<item>{};
    CHECK(t.size() == 0);
    CHECK(t.empty());
    CHECK(t.count(42) == 0);
    CHECK(t.find(42) == nullptr);
    CHECK(t.begin() == t.end());
}

TEST_CASE("sorted_table: constructors")
{
    auto t0 = SORTED_TABLE_T<item>{{3, 30}, {1, 10}, {2, 20}, {1, 11}};
    CHECK(t0.size() == 3);
    CHECK(t0.at(1).value == 11); // last one wins

    auto values = std::vector<item>{{5, 50}, {4, 40}, {5, 51}};
    auto t1     = SORTED_TABLE_T<item>{values.begin(), values.end()};
    CHECK(t1.size() == 2);
    CHECK(t1.at(5).value == 51);
    REQUIRE(t1.impl().check_tree());
}

TEST_CASE("sorted_table: insert, update and erase")
{
    auto t = SORTED_TABLE_T<item>{};
    t      = t.insert({2, 20});
    t      = t.insert({1, 10});
    t      = t.insert({3, 30});
    CHECK(t.size() == 3);
    CHECK(t.find(2)->value == 20);
    CHECK(t[3].value == 30);
    CHECK(t[42].value == 0); // default constructed

    t = t.insert({2, 21}); // same key replaces
    CHECK(t.size() == 3);
    CHECK(t.at(2).value == 21);

    t = t.update(3, [](item x) {
        x.value += 5;
        return x;
    });
    CHECK(t.at(3).value == 35);

    // update on a missing key gets a default value with the key set
    t = t.update(9, [](item x) {
        x.value = 90;
        return x;
    });
    CHECK(t.at(9).id == 9);
    CHECK(t.at(9).value == 90);

    // update_if_exists does nothing on a missing key
    auto t2 = t.update_if_exists(100, [](item x) {
        x.value = -1;
        return x;
    });
    CHECK(t2 == t);
    t2 = t2.update_if_exists(9, [](item x) {
        x.value = 91;
        return x;
    });
    CHECK(t2.at(9).value == 91);

    t = t.erase(2);
    CHECK(t.size() == 3);
    CHECK(t.find(2) == nullptr);
    CHECK(t.erase(42).size() == 3); // missing key is identity
    REQUIRE(t.impl().check_tree());
}

TEST_CASE("sorted_table: iteration is sorted by key")
{
    auto t = SORTED_TABLE_T<item>{};
    for (auto id : {5, 1, 4, 2, 3})
        t = t.insert({id, id * 10});
    auto ids = std::vector<int>{};
    for (auto&& v : t)
        ids.push_back(v.id);
    CHECK(ids == std::vector<int>{1, 2, 3, 4, 5});
    CHECK(t.front().id == 1);
    CHECK(t.back().id == 5);

    auto rids = std::vector<int>{};
    for (auto it = t.rbegin(); it != t.rend(); ++it)
        rids.push_back(it->id);
    CHECK(rids == std::vector<int>{5, 4, 3, 2, 1});
}

TEST_CASE("sorted_table: lower_bound, upper_bound, nth and rank")
{
    auto t = SORTED_TABLE_T<item>{};
    for (auto id : {10, 20, 30, 40})
        t = t.insert({id, id});
    CHECK(t.lower_bound(20)->id == 20);
    CHECK(t.lower_bound(21)->id == 30);
    CHECK(t.upper_bound(20)->id == 30);
    CHECK(t.upper_bound(40) == t.end());
    CHECK(t.lower_bound(41) == t.end());
    CHECK(t.nth(0)->id == 10);
    CHECK(t.nth(3)->id == 40);
    CHECK(t.nth(4) == t.end());
    CHECK(t.rank(10) == 0);
    CHECK(t.rank(35) == 3);
    CHECK(t.rank(100) == 4);
}

TEST_CASE("sorted_table: take, drop, split and merge")
{
    auto t = SORTED_TABLE_T<item>{};
    for (auto i = 0; i < 100; ++i)
        t = t.insert({i, i});

    auto front = t.take(40);
    auto back  = t.drop(40);
    REQUIRE(front.impl().check_tree());
    REQUIRE(back.impl().check_tree());
    CHECK(front.size() == 40);
    CHECK(back.size() == 60);
    CHECK(front.back().id == 39);
    CHECK(back.front().id == 40);

    auto parts = t.split(40);
    CHECK(parts.first == front);
    CHECK(parts.second == back);

    CHECK(front.merge(back) == t);

    // overlapping merge: other wins
    auto a = SORTED_TABLE_T<item>{{1, 1}, {2, 2}, {3, 3}};
    auto b = SORTED_TABLE_T<item>{{2, 20}, {4, 40}};
    auto m = a.merge(b);
    CHECK(m.size() == 4);
    CHECK(m.at(2).value == 20);

    // combining merge: the key must be preserved
    auto c = a.merge(
        b, [](item x, item y) { return item{y.id, x.value + y.value}; });
    CHECK(c.at(2).value == 22);
    CHECK(c.at(1).value == 1);
    CHECK(c.at(4).value == 40);
    REQUIRE(c.impl().check_tree());
}

TEST_CASE("sorted_table: equality")
{
    auto a = SORTED_TABLE_T<item>{{1, 1}, {2, 2}};
    auto b = SORTED_TABLE_T<item>{{2, 2}, {1, 1}};
    CHECK(a == b);
    CHECK(a != b.insert({3, 3}));
    CHECK(a != b.insert({2, 20}));
    auto c = a;
    c      = c.insert({9, 9});
    c      = c.erase(9);
    CHECK(a == c); // derived-equal, differing structure history
}

TEST_CASE("sorted_table: random operations against an oracle")
{
    auto t       = SORTED_TABLE_T<item>{};
    auto oracle  = std::map<int, int>{};
    auto engine  = std::default_random_engine{42};
    auto key_gen = std::uniform_int_distribution<int>{0, 999};
    auto op_gen  = std::uniform_int_distribution<int>{0, 99};
    for (auto op = 0; op < 3000; ++op) {
        auto k  = key_gen(engine);
        auto oc = op_gen(engine);
        if (oc < 50) {
            t         = t.insert({k, op});
            oracle[k] = op;
        } else if (oc < 75) {
            t = t.erase(k);
            oracle.erase(k);
        } else {
            t       = t.update(k, [&](item x) {
                x.value += 7;
                return x;
            });
            auto it = oracle.find(k);
            if (it == oracle.end())
                oracle[k] = 7;
            else
                it->second += 7;
        }
        REQUIRE(t.impl().check_tree());
        REQUIRE(t.size() == oracle.size());
    }
    check_equals_oracle(t, oracle);
}

TEST_CASE("sorted_table: transient round trip")
{
    auto t = SORTED_TABLE_T<item>{};
    for (auto i = 0; i < 100; ++i)
        t = t.insert({i, i});

    auto tr = t.transient();
    for (auto i = 100; i < 200; ++i)
        tr.insert({i, i});
    tr.erase(0);
    tr.update(1, [](item x) {
        x.value = -1;
        return x;
    });
    tr.update_if_exists(2, [](item x) {
        x.value = -2;
        return x;
    });
    CHECK(tr.size() == 199);
    CHECK(tr.find(150)->value == 150);
    CHECK(tr.count(0) == 0);
    CHECK(tr[1].value == -1);
    CHECK(tr.lower_bound(150)->id == 150);

    // the chunked algorithms work over transients too
    auto ids = 0;
    immer::for_each(tr, [&](const item& x) { ids += x.id; });
    CHECK(ids == 199 * 200 / 2);
    REQUIRE(tr.impl().check_tree());

    auto p = std::move(tr).persistent();
    REQUIRE(p.impl().check_tree());
    CHECK(p.size() == 199);
    CHECK(p.at(1).value == -1);
    CHECK(p.at(2).value == -2);

    // the original is untouched
    REQUIRE(t.impl().check_tree());
    CHECK(t.size() == 100);
    CHECK(t.at(0).value == 0);
    CHECK(t.at(1).value == 1);
}

TEST_CASE("sorted_table: move optimized operations")
{
    auto t = SORTED_TABLE_T<item>{};
    for (auto i = 0; i < 100; ++i)
        t = std::move(t).insert({i, i});
    CHECK(t.size() == 100);
    t = std::move(t).update(50, [](item x) {
        x.value = -50;
        return x;
    });
    CHECK(t.at(50).value == -50);
    t = std::move(t).update_if_exists(51, [](item x) {
        x.value = -51;
        return x;
    });
    CHECK(t.at(51).value == -51);
    t = std::move(t).erase(0);
    CHECK(t.size() == 99);
    REQUIRE(t.impl().check_tree());
}

namespace {

// copyable, but not assignable
struct unassignable_item
{
    int id; // updates rewrite the key of the result, as in any table
    const int value;

    unassignable_item(int id_ = 0, int value_ = 0)
        : id{id_}
        , value{value_}
    {
    }

    // user provided, to keep the type from being trivially copyable
    unassignable_item(const unassignable_item& other)
        : id{other.id}
        , value{other.value}
    {
    }
};

} // namespace

TEST_CASE("sorted_table: values that can not be assigned")
{
    IMMER_GC_TEST_GUARD;

    using table_t = SORTED_TABLE_T<unassignable_item>;
    static_assert(!std::is_move_assignable<table_t::value_type>::value, "");

    // the operations that edit in place fall back to copying nodes
    auto v = table_t{};
    for (auto i = 0; i < 300; ++i)
        v = std::move(v).insert({i, i});
    v = std::move(v).insert({50, -50});
    v = std::move(v).erase(51);
    v = std::move(v).update_if_exists(52, [](auto x) {
        return unassignable_item{x.id, x.value * 2};
    });
    REQUIRE(v.impl().check_tree());
    CHECK(v.size() == 299);
    CHECK(v.at(50).value == -50);
    CHECK(v.find(51) == nullptr);
    CHECK(v.at(52).value == 104);

    auto t = v.transient();
    for (auto i = 300; i < 500; ++i)
        t.insert({i, i});
    t.insert({51, 51});
    t.erase(52);
    t.update_if_exists(53, [](auto x) {
        return unassignable_item{x.id, x.value + 1};
    });
    auto v2 = t.persistent();
    REQUIRE(v.impl().check_tree());
    REQUIRE(v2.impl().check_tree());
    CHECK(v.size() == 299);
    CHECK(v2.size() == 499);
    CHECK(v2.at(51).value == 51);
    CHECK(v2.find(52) == nullptr);
    CHECK(v.at(52).value == 104);
    CHECK(v2.at(53).value == 54);
    CHECK(v2.at(499).value == 499);
}

TEST_CASE("sorted_table: bigger table")
{
    auto t      = SORTED_TABLE_T<item>{};
    auto oracle = std::map<int, int>{};
    auto tr     = t.transient();
    auto engine = std::default_random_engine{7};
    auto gen    = std::uniform_int_distribution<int>{0, 1 << 20};
    for (auto i = 0; i < 10000; ++i) {
        auto k = gen(engine);
        tr.insert({k, i});
        oracle[k] = i;
    }
    t = std::move(tr).persistent();
    check_equals_oracle(t, oracle);
    CHECK(immer::accumulate(t, std::size_t{}, [](std::size_t a, const item& v) {
              return a + 1u;
          }) == t.size());
}
