//
// immer: immutable data structures for C++
// Copyright (C) 2016, 2017, 2018 Juan Pedro Bolivar Puente
//
// This software is distributed under the Boost Software License, Version 1.0.
// See accompanying file LICENSE or copy at http://boost.org/LICENSE_1_0.txt
//

#ifndef SORTED_SET_T
#error "define the set template to use in SORTED_SET_T"
#include <immer/sorted_set.hpp>
#define SORTED_SET_T ::immer::sorted_set
#endif

#include <immer/algorithm.hpp>
#include <immer/sorted_set_transient.hpp>

#include "test/util.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <functional>
#include <initializer_list>
#include <random>
#include <set>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

IMMER_RANGES_CHECK(std::ranges::bidirectional_range<SORTED_SET_T<std::string>>);

// sets of arithmetic keys must qualify for the structural in-place
// fast paths of the transients
static_assert(std::decay_t<decltype(std::declval<SORTED_SET_T<int>>()
                                        .impl())>::inplace_split,
              "in-place splits should be enabled for int sets");

namespace {

template <typename Set, typename Oracle>
void check_equals_oracle(const Set& s, const Oracle& oracle)
{
    REQUIRE(s.impl().check_tree());
    REQUIRE(s.size() == oracle.size());
    REQUIRE(std::equal(s.begin(), s.end(), oracle.begin(), oracle.end()));
}

} // namespace

TEST_CASE("sorted_set: instantiation and basic queries")
{
    auto v = SORTED_SET_T<int>{};
    CHECK(v.size() == 0u);
    CHECK(v.empty());
    CHECK(v.begin() == v.end());
    CHECK(v.count(42) == 0u);
    CHECK(v.find(42) == nullptr);
}

TEST_CASE("sorted_set: constructors")
{
    auto v = SORTED_SET_T<int>{5, 3, 8, 3, 1};
    CHECK(v.size() == 4u);
    CHECK(v.count(3) == 1u);

    auto values = std::vector<int>{4, 2, 9};
    auto u      = SORTED_SET_T<int>{values.begin(), values.end()};
    CHECK(u.size() == 3u);
    CHECK(u.count(9) == 1u);

    // values are converted as in any other container, sorted or not
    for (auto longs : {std::vector<long>{2, 4, 9}, std::vector<long>{4, 2, 9}}) {
        auto w = SORTED_SET_T<int>(longs.begin(), longs.end());
        CHECK(w == u);
    }
}

TEST_CASE("sorted_set: insert, erase and find")
{
    auto v = SORTED_SET_T<int>{};
    for (auto i = 0; i < 200; ++i)
        v = v.insert(i * 2);
    CHECK(v.size() == 200u);
    CHECK(v.count(100) == 1u);
    CHECK(v.count(101) == 0u);
    REQUIRE(v.find(100) != nullptr);
    CHECK(*v.find(100) == 100);

    auto u = v.erase(100);
    CHECK(u.size() == 199u);
    CHECK(u.find(100) == nullptr);
    CHECK(v.find(100) != nullptr);
    CHECK(v.erase(101).identity() == v.identity());

    CHECK(v.insert(100).size() == v.size()); // replaces the equivalent value
}

TEST_CASE("sorted_set: iteration is sorted")
{
    auto keys = std::vector<int>{};
    for (auto i = 0; i < 500; ++i)
        keys.push_back(i * 3);
    auto shuffled = keys;
    std::shuffle(
        shuffled.begin(), shuffled.end(), std::default_random_engine{42});

    auto v    = SORTED_SET_T<int>{shuffled.begin(), shuffled.end()};
    auto seen = std::vector<int>{v.begin(), v.end()};
    CHECK(seen == keys);

    auto rseen = std::vector<int>{v.rbegin(), v.rend()};
    std::reverse(rseen.begin(), rseen.end());
    CHECK(rseen == keys);

    CHECK(v.front() == 0);
    CHECK(v.back() == 499 * 3);
}

TEST_CASE("sorted_set: lower_bound and upper_bound")
{
    auto v = SORTED_SET_T<int>{};
    for (auto i = 0; i < 100; ++i)
        v = v.insert(i * 10);

    CHECK(*v.lower_bound(50) == 50);
    CHECK(*v.lower_bound(51) == 60);
    CHECK(*v.upper_bound(50) == 60);
    CHECK(*v.lower_bound(-1) == 0);
    CHECK(v.upper_bound(990) == v.end());

    auto count = 0;
    for (auto it = v.lower_bound(100), e = v.upper_bound(200); it != e; ++it)
        ++count;
    CHECK(count == 11);
}

TEST_CASE("sorted_set: equality")
{
    auto a = SORTED_SET_T<int>{1, 2, 3};
    auto b = SORTED_SET_T<int>{}.insert(3).insert(1).insert(2);
    CHECK(a == b);
    CHECK(!(a != b));
    CHECK(a != b.insert(4));
    CHECK(a != b.erase(2));
    CHECK(a == a.erase(42));
}

TEST_CASE("sorted_set: random operations against std::set")
{
    auto engine  = std::default_random_engine{2026};
    auto key_gen = std::uniform_int_distribution<int>{0, 254};
    auto op_gen  = std::uniform_int_distribution<int>{0, 99};

    auto v      = SORTED_SET_T<int>{};
    auto oracle = std::set<int>{};
    for (auto op = 0; op < 2000; ++op) {
        auto k = key_gen(engine);
        if (op_gen(engine) < 60) {
            v = v.insert(k);
            oracle.insert(k);
        } else {
            v = v.erase(k);
            oracle.erase(k);
        }
        REQUIRE(v.size() == oracle.size());
        if (op % 100 == 0)
            check_equals_oracle(v, oracle);
    }
    check_equals_oracle(v, oracle);
}

TEST_CASE("sorted_set: transparent comparator lookups")
{
    auto v = SORTED_SET_T<std::string, std::less<>>{};
    for (auto i = 0; i < 100; ++i)
        v = v.insert("key" + std::to_string(i));

    CHECK(v.count("key42") == 1u);
    CHECK(v.count("nope") == 0u);
    REQUIRE(v.find("key42") != nullptr);
    CHECK(*v.find("key42") == "key42");
    CHECK(*v.lower_bound("key42") == "key42");
}

namespace {

// orders pairs, and tells them apart from a number by their first
// component only: a number is equivalent to a whole run of pairs
struct partial_less
{
    using is_transparent = void;

    using pair_t = std::pair<int, int>;

    bool operator()(const pair_t& a, const pair_t& b) const { return a < b; }
    bool operator()(const pair_t& a, int b) const { return a.first < b; }
    bool operator()(int a, const pair_t& b) const { return a < b.first; }
};

} // namespace

TEST_CASE("sorted_set: lookups with keys equivalent to many values")
{
    IMMER_GC_TEST_GUARD;

    using pair_t = std::pair<int, int>;
    using set_t  = SORTED_SET_T<pair_t, partial_less>;

    auto v      = set_t{};
    auto oracle = std::set<pair_t, partial_less>{};

    auto check = [&] {
        REQUIRE(v.impl().check_tree());
        REQUIRE(v.size() == oracle.size());
        for (auto k = -1; k <= 21; ++k) {
            auto lower = oracle.lower_bound(k);
            auto upper = oracle.upper_bound(k);
            auto rank  = static_cast<std::size_t>(
                std::distance(oracle.begin(), lower));
            auto run = static_cast<std::size_t>(std::distance(lower, upper));

            REQUIRE(v.rank(k) == rank);
            REQUIRE(v.lower_bound(k) == v.nth(rank));
            REQUIRE(v.upper_bound(k) == v.nth(rank + run));
            REQUIRE(v.count(k) == (run > 0u ? 1u : 0u));
            if (run > 0u) {
                REQUIRE(v.find(k) != nullptr);
                REQUIRE(v.find(k)->first == k);
            } else {
                REQUIRE(v.find(k) == nullptr);
            }
            auto parts = v.split(k);
            REQUIRE(parts.first.size() == rank);
            REQUIRE(parts.second.size() == v.size() - rank);
            REQUIRE(parts.first.impl().check_tree());
            REQUIRE(parts.second.impl().check_tree());
        }
    };

    for (auto major = 0; major < 20; ++major) {
        for (auto minor = 0; minor < 60; ++minor) {
            v = std::move(v).insert({major, minor});
            oracle.insert({major, minor});
        }
    }
    check();

    // erasing leaves separators behind that are in no node anymore,
    // some inside of what remains of a run, some where one has gone
    for (auto major = 1; major < 20; major += 2) {
        for (auto minor = 1; minor < 60; ++minor) {
            v = std::move(v).erase({major, minor});
            oracle.erase({major, minor});
        }
    }
    check();
    for (auto major = 0; major < 20; major += 4) {
        for (auto minor = 0; minor < 60; ++minor) {
            v = std::move(v).erase({major, minor});
            oracle.erase({major, minor});
        }
    }
    check();
    for (auto major = 1; major < 20; major += 2) {
        for (auto minor = 0; minor < 59; ++minor) {
            v = v.insert({major, minor}).erase({major, 59});
            oracle.insert({major, minor});
            oracle.erase({major, 59});
        }
    }
    check();
}

TEST_CASE("sorted_set: nth and rank")
{
    auto v = SORTED_SET_T<int>{};
    for (auto i = 0; i < 200; ++i)
        v = v.insert(i * 3);

    CHECK(*v.nth(0) == 0);
    CHECK(*v.nth(10) == 30);
    CHECK(*v.nth(199) == 597);
    CHECK(v.nth(200) == v.end());

    CHECK(v.rank(-1) == 0u);
    CHECK(v.rank(0) == 0u);
    CHECK(v.rank(30) == 10u);
    CHECK(v.rank(31) == 11u);
    CHECK(v.rank(9999) == 200u);
}

TEST_CASE("sorted_set: take, drop and split")
{
    auto v = SORTED_SET_T<int>{};
    for (auto i = 0; i < 200; ++i)
        v = v.insert(i * 2);

    auto t = v.take(50);
    REQUIRE(t.impl().check_tree());
    CHECK(t.size() == 50u);
    CHECK(t.back() == 98);
    CHECK(v.take(1000).identity() == v.identity());
    CHECK(v.take(0).empty());

    auto d = v.drop(50);
    REQUIRE(d.impl().check_tree());
    CHECK(d.size() == 150u);
    CHECK(d.front() == 100);

    auto parts = v.split(100);
    REQUIRE(parts.first.impl().check_tree());
    REQUIRE(parts.second.impl().check_tree());
    CHECK(parts.first.size() == 50u);
    CHECK(parts.second.size() == 150u);
    CHECK(parts.first.back() == 98);
    CHECK(parts.second.front() == 100);
    CHECK(v.size() == 200u);
}

TEST_CASE("sorted_set: merge, intersect and difference")
{
    auto a = SORTED_SET_T<int>{1, 2, 3, 4};
    auto b = SORTED_SET_T<int>{3, 4, 5, 6};

    auto m = a.merge(b);
    REQUIRE(m.impl().check_tree());
    CHECK(m == SORTED_SET_T<int>{1, 2, 3, 4, 5, 6});

    auto i = a.intersect(b);
    CHECK(i == SORTED_SET_T<int>{3, 4});

    auto d = a.difference(b);
    CHECK(d == SORTED_SET_T<int>{1, 2});

    CHECK(a.merge(a).identity() == a.identity());
    CHECK(a.intersect(a).identity() == a.identity());
    CHECK(a.difference(a).empty());
    CHECK(a.merge(SORTED_SET_T<int>{}).identity() == a.identity());

    auto big_a = SORTED_SET_T<int>{};
    auto big_b = SORTED_SET_T<int>{};
    for (auto j = 0; j < 500; ++j)
        big_a = big_a.insert(j * 2);
    for (auto j = 0; j < 500; ++j)
        big_b = big_b.insert(j * 3);
    auto bm = big_a.merge(big_b);
    auto bi = big_a.intersect(big_b);
    auto bd = big_a.difference(big_b);
    REQUIRE(bm.impl().check_tree());
    REQUIRE(bi.impl().check_tree());
    REQUIRE(bd.impl().check_tree());
    for (auto j = 0; j < 1500; ++j) {
        auto in_a = j % 2 == 0 && j < 1000;
        auto in_b = j % 3 == 0 && j < 1500;
        REQUIRE(bm.count(j) == (in_a || in_b ? 1u : 0u));
        REQUIRE(bi.count(j) == (in_a && in_b ? 1u : 0u));
        REQUIRE(bd.count(j) == (in_a && !in_b ? 1u : 0u));
    }
}

TEST_CASE("sorted_set: diff")
{
    auto a = SORTED_SET_T<int>{};
    for (auto i = 0; i < 100; ++i)
        a = a.insert(i);
    auto b = a.erase(20).insert(200);

    auto added   = std::vector<int>{};
    auto removed = std::vector<int>{};
    immer::diff(a,
                b,
                immer::make_differ([&](int v) { added.push_back(v); },
                                   [&](int v) { removed.push_back(v); }));
    CHECK(added == std::vector<int>{200});
    CHECK(removed == std::vector<int>{20});
}

TEST_CASE("sorted_set: chunked algorithms")
{
    auto v = SORTED_SET_T<int>{};
    for (auto i = 0; i < 500; ++i)
        v = v.insert(i);
    CHECK(immer::accumulate(v, 0) == 499 * 500 / 2);
    CHECK(immer::all_of(v, [](int x) { return x >= 0; }));
    CHECK(!immer::all_of(v, [](int x) { return x < 499; }));
}

TEST_CASE("sorted_set: transient round trip")
{
    auto v = SORTED_SET_T<int>{};
    auto t = v.transient();
    for (auto i = 0; i < 500; ++i)
        t.insert(i);
    CHECK(t.size() == 500u);
    CHECK(t.count(300) == 1u);
    REQUIRE(t.find(499) != nullptr);
    CHECK(*t.lower_bound(100) == 100);

    auto frozen = t.persistent();
    for (auto i = 500; i < 600; ++i)
        t.insert(i);
    t.erase(0);
    auto v2 = std::move(t).persistent();

    REQUIRE(frozen.impl().check_tree());
    REQUIRE(v2.impl().check_tree());
    CHECK(frozen.size() == 500u);
    CHECK(v2.size() == 599u);
    CHECK(frozen.count(599) == 0u);
    CHECK(v2.count(599) == 1u);
    CHECK(frozen.count(0) == 1u);
    CHECK(v2.count(0) == 0u);
    for (auto i = 0; i < 500; ++i)
        REQUIRE(frozen.count(i) == 1u);
}

TEST_CASE("sorted_set: move optimized operations")
{
    auto v = SORTED_SET_T<int>{};
    for (auto i = 0; i < 100; ++i)
        v = std::move(v).insert(i);
    CHECK(v.size() == 100u);
    REQUIRE(v.impl().check_tree());

    v = std::move(v).erase(50);
    CHECK(v.size() == 99u);
    CHECK(v.count(50) == 0u);
    REQUIRE(v.impl().check_tree());
}

namespace {

// copyable, but not assignable
struct unassignable
{
    const int value;

    unassignable(int v = 0)
        : value{v}
    {
    }

    // user provided, to keep the type from being trivially copyable
    unassignable(const unassignable& other)
        : value{other.value}
    {
    }

    bool operator<(const unassignable& other) const
    {
        return value < other.value;
    }
};

} // namespace

TEST_CASE("sorted_set: values that can not be assigned")
{
    IMMER_GC_TEST_GUARD;

    using set_t = SORTED_SET_T<unassignable>;
    static_assert(!std::is_move_assignable<set_t::value_type>::value, "");

    // the operations that edit in place fall back to copying nodes
    auto v = set_t{};
    for (auto i = 0; i < 300; ++i)
        v = std::move(v).insert(i);
    v = std::move(v).insert(50);
    v = std::move(v).erase(51);
    REQUIRE(v.impl().check_tree());
    CHECK(v.size() == 299u);
    CHECK(v.count(50) == 1u);
    CHECK(v.count(51) == 0u);

    auto t = v.transient();
    for (auto i = 300; i < 500; ++i)
        t.insert(i);
    t.insert(51);
    t.erase(52);
    auto v2 = t.persistent();
    REQUIRE(v.impl().check_tree());
    REQUIRE(v2.impl().check_tree());
    CHECK(v.size() == 299u);
    CHECK(v2.size() == 499u);
    CHECK(v2.count(51) == 1u);
    CHECK(v2.count(52) == 0u);
    CHECK(v.count(52) == 1u);
    CHECK(v2.count(499) == 1u);
}

namespace {

// like some dynamic value types, it can be made out of a list of
// itself, which brace initialization prefers over making a copy
struct listable
{
    int value;

    listable(int v = 0)
        : value{v}
    {
    }

    listable(std::initializer_list<listable> values)
        : value{-static_cast<int>(values.size())}
    {
    }

    bool operator<(const listable& other) const { return value < other.value; }
    bool operator==(const listable& other) const
    {
        return value == other.value;
    }
};

} // namespace

TEST_CASE("sorted_set: values that can be made out of a list of themselves")
{
    IMMER_GC_TEST_GUARD;

    using set_t = SORTED_SET_T<listable>;
    auto values = std::vector<listable>{};
    for (auto i = 0; i < 300; ++i)
        values.push_back(i);
    auto shuffled = values;
    std::shuffle(
        shuffled.begin(), shuffled.end(), std::default_random_engine{42});

    auto check = [&](const set_t& s) {
        REQUIRE(s.impl().check_tree());
        REQUIRE(s.size() == 300u);
        for (auto i = 0; i < 300; ++i)
            REQUIRE(s.count(i) == 1u);
        REQUIRE(std::equal(s.begin(), s.end(), values.begin(), values.end()));
    };

    check(set_t(values.begin(), values.end()));
    check(set_t(shuffled.begin(), shuffled.end()));

    auto v = set_t{};
    for (auto& x : shuffled)
        v = v.insert(x);
    check(v);

    auto u = set_t{};
    for (auto& x : shuffled)
        u = std::move(u).insert(x);
    check(u);

    auto t = set_t{}.transient();
    for (auto& x : shuffled)
        t.insert(x);
    check(t.persistent());

    for (auto i = 0; i < 300; i += 2) {
        v = v.erase(i);
        u = std::move(u).erase(i);
        t.erase(i);
    }
    for (auto i = 0; i < 300; i += 2) {
        v = v.insert(i);
        u = std::move(u).insert(i);
        t.insert(i);
    }
    check(v);
    check(u);
    check(t.persistent());
    check(v.take(100).merge(v.drop(100)));
}

TEST_CASE("sorted_set: bigger set")
{
    auto values = std::vector<int>{};
    for (auto i = 0; i < 10000; ++i)
        values.push_back(i);
    std::shuffle(values.begin(), values.end(), std::default_random_engine{7});

    auto v = SORTED_SET_T<int>{values.begin(), values.end()};
    CHECK(v.size() == 10000u);
    REQUIRE(v.impl().check_tree());
    CHECK(v.front() == 0);
    CHECK(v.back() == 9999);

    auto n    = std::size_t{};
    auto last = -1;
    for (auto&& x : v) {
        CHECK(x > last);
        last = x;
        ++n;
    }
    CHECK(n == v.size());
}
