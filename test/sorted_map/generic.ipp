//
// immer: immutable data structures for C++
// Copyright (C) 2016, 2017, 2018 Juan Pedro Bolivar Puente
//
// This software is distributed under the Boost Software License, Version 1.0.
// See accompanying file LICENSE or copy at http://boost.org/LICENSE_1_0.txt
//

#ifndef SORTED_MAP_T
#error "define the map template to use in SORTED_MAP_T"
#include <immer/sorted_map.hpp>
#define SORTED_MAP_T ::immer::sorted_map
#endif

#include <immer/algorithm.hpp>
#include <immer/sorted_map_transient.hpp>

#include "test/util.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <map>
#include <random>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

IMMER_RANGES_CHECK(
    std::ranges::bidirectional_range<SORTED_MAP_T<std::string, std::string>>);

// maps with arithmetic keys and nothrow-movable values must qualify
// for the structural in-place fast paths of the transients
static_assert(
    std::decay_t<decltype(std::declval<SORTED_MAP_T<int, std::string>>()
                              .impl())>::inplace_split,
    "in-place splits should be enabled for int-keyed maps");

namespace {

template <typename Map, typename Oracle>
void check_equals_oracle(const Map& m, const Oracle& oracle)
{
    REQUIRE(m.impl().check_tree());
    REQUIRE(m.size() == oracle.size());
    REQUIRE(std::equal(m.begin(),
                       m.end(),
                       oracle.begin(),
                       oracle.end(),
                       [](auto&& a, auto&& b) {
                           return a.first == b.first && a.second == b.second;
                       }));
}

} // namespace

TEST_CASE("sorted_map: instantiation and basic queries")
{
    auto v = SORTED_MAP_T<int, int>{};
    CHECK(v.size() == 0u);
    CHECK(v.empty());
    CHECK(v.begin() == v.end());
    CHECK(v.count(42) == 0u);
    CHECK(v.find(42) == nullptr);
    CHECK(v.identity() == SORTED_MAP_T<int, int>{}.identity());
}

TEST_CASE("sorted_map: constructors")
{
    auto v = SORTED_MAP_T<int, int>{{1, 10}, {3, 30}, {2, 20}, {1, 11}};
    CHECK(v.size() == 3u);
    CHECK(v.at(1) == 11); // the last repeated key wins
    CHECK(v.at(2) == 20);
    CHECK(v.at(3) == 30);

    auto values = std::vector<std::pair<int, int>>{{5, 50}, {4, 40}};
    auto u      = SORTED_MAP_T<int, int>{values.begin(), values.end()};
    CHECK(u.size() == 2u);
    CHECK(u.at(4) == 40);
    CHECK(u.at(5) == 50);
}

// a collector frees the nodes without destroying the texts in them
#if !IMMER_IS_GC_TEST
TEST_CASE("sorted_map: building from move iterators")
{
    auto long_text = [](int i) {
        return "a text long enough to live on the heap #" + std::to_string(i);
    };

    // the elements of a standard map are not the ones stored here, so
    // they are converted; sorted as they come, they are also packed
    // into the tree directly
    auto source = std::map<int, std::string>{};
    for (auto i = 0; i < 100; ++i)
        source[i] = long_text(i);
    auto v = SORTED_MAP_T<int, std::string>(
        std::make_move_iterator(source.begin()),
        std::make_move_iterator(source.end()));
    REQUIRE(v.impl().check_tree());
    REQUIRE(v.size() == 100u);
    for (auto i = 0; i < 100; ++i)
        REQUIRE(v.at(i) == long_text(i));

    // and so are these, which need no conversion
    for (auto sorted : {true, false}) {
        auto values = std::vector<std::pair<int, std::string>>{};
        for (auto i = 0; i < 100; ++i)
            values.push_back({sorted ? i : 99 - i, long_text(i)});
        auto u = SORTED_MAP_T<int, std::string>(
            std::make_move_iterator(values.begin()),
            std::make_move_iterator(values.end()));
        REQUIRE(u.impl().check_tree());
        REQUIRE(u.size() == 100u);
        for (auto i = 0; i < 100; ++i)
            REQUIRE(u.at(sorted ? i : 99 - i) == long_text(i));
        // the texts were moved, not copied
        CHECK(values[50].second.empty());
    }
}

#endif // !IMMER_IS_GC_TEST

TEST_CASE("sorted_map: insert, set, find, count, at and operator[]")
{
    auto v = SORTED_MAP_T<int, int>{};
    for (auto i = 0; i < 100; ++i)
        v = v.insert({i * 2, i});
    CHECK(v.size() == 100u);
    CHECK(v.count(50) == 1u);
    CHECK(v.count(51) == 0u);
    REQUIRE(v.find(50) != nullptr);
    CHECK(*v.find(50) == 25);
    CHECK(v.find(51) == nullptr);
    CHECK(v.at(50) == 25);
    CHECK(v[50] == 25);
    CHECK(v[51] == 0); // default value for missing keys

    auto u = v.set(50, 1000);
    CHECK(u.at(50) == 1000);
    CHECK(v.at(50) == 25);
    CHECK(u.size() == v.size());

#ifndef IMMER_NO_EXCEPTIONS
    CHECK_THROWS_AS(v.at(51), std::out_of_range);
#endif
}

TEST_CASE("sorted_map: iteration is sorted by key")
{
    auto keys = std::vector<int>{};
    for (auto i = 0; i < 500; ++i)
        keys.push_back(i * 3);
    auto shuffled = keys;
    std::shuffle(
        shuffled.begin(), shuffled.end(), std::default_random_engine{42});

    auto v = SORTED_MAP_T<int, int>{};
    for (auto k : shuffled)
        v = v.set(k, k + 1);

    auto seen = std::vector<int>{};
    for (auto&& kv : v) {
        CHECK(kv.second == kv.first + 1);
        seen.push_back(kv.first);
    }
    CHECK(seen == keys);

    auto rseen = std::vector<int>{};
    for (auto it = v.rbegin(); it != v.rend(); ++it)
        rseen.push_back(it->first);
    std::reverse(rseen.begin(), rseen.end());
    CHECK(rseen == keys);
}

TEST_CASE("sorted_map: front and back")
{
    auto v = SORTED_MAP_T<int, int>{{5, 50}, {1, 10}, {3, 30}};
    CHECK(v.front().first == 1);
    CHECK(v.front().second == 10);
    CHECK(v.back().first == 5);
    CHECK(v.back().second == 50);
}

TEST_CASE("sorted_map: lower_bound and upper_bound")
{
    auto v = SORTED_MAP_T<int, int>{};
    for (auto i = 0; i < 100; ++i)
        v = v.set(i * 10, i);

    CHECK(v.lower_bound(50)->first == 50);
    CHECK(v.lower_bound(51)->first == 60);
    CHECK(v.upper_bound(50)->first == 60);
    CHECK(v.lower_bound(-1)->first == 0);
    CHECK(v.upper_bound(990) == v.end());
    CHECK(v.lower_bound(991) == v.end());

    auto sum = 0;
    for (auto it = v.lower_bound(100), e = v.upper_bound(150); it != e; ++it)
        sum += it->first;
    CHECK(sum == 100 + 110 + 120 + 130 + 140 + 150);
}

TEST_CASE("sorted_map: erase")
{
    auto v = SORTED_MAP_T<int, int>{};
    for (auto i = 0; i < 200; ++i)
        v = v.set(i, i);

    auto u = v.erase(100);
    CHECK(u.size() == 199u);
    CHECK(u.find(100) == nullptr);
    CHECK(v.find(100) != nullptr);

    CHECK(v.erase(1000).identity() == v.identity());

    auto w = v;
    for (auto i = 0; i < 200; ++i)
        w = w.erase(i);
    CHECK(w.empty());
    CHECK(w.begin() == w.end());
}

TEST_CASE("sorted_map: update and update_if_exists")
{
    auto v = SORTED_MAP_T<int, int>{{1, 10}, {2, 20}};

    auto u = v.update(1, [](int x) { return x + 1; });
    CHECK(u.at(1) == 11);
    CHECK(v.at(1) == 10);

    auto w = v.update(3, [](int x) { return x + 1; });
    CHECK(w.size() == 3u);
    CHECK(w.at(3) == 1);

    auto s = v.update_if_exists(3, [](int x) { return x + 1; });
    CHECK(s.identity() == v.identity());

    auto z = v.update_if_exists(2, [](int x) { return x * 2; });
    CHECK(z.at(2) == 40);
    CHECK(z.size() == 2u);
}

TEST_CASE("sorted_map: equality")
{
    auto a = SORTED_MAP_T<int, int>{{1, 10}, {2, 20}, {3, 30}};
    auto b = SORTED_MAP_T<int, int>{};
    b      = b.set(3, 30).set(1, 10).set(2, 20);
    CHECK(a == b);
    CHECK(!(a != b));
    CHECK(a != b.set(2, 21));
    CHECK(a != b.erase(2));
    CHECK(a == a.erase(42));

    auto c = a;
    CHECK(c == a);
    CHECK(c.identity() == a.identity());
}

TEST_CASE("sorted_map: random operations against std::map")
{
    auto engine  = std::default_random_engine{2026};
    auto key_gen = std::uniform_int_distribution<int>{0, 254};
    auto op_gen  = std::uniform_int_distribution<int>{0, 99};

    auto v      = SORTED_MAP_T<int, int>{};
    auto oracle = std::map<int, int>{};
    for (auto op = 0; op < 2000; ++op) {
        auto k  = key_gen(engine);
        auto oc = op_gen(engine);
        if (oc < 40) {
            v         = v.set(k, op);
            oracle[k] = op;
        } else if (oc < 65) {
            v = v.erase(k);
            oracle.erase(k);
        } else if (oc < 80) {
            auto old  = oracle.count(k) ? oracle[k] : 0;
            v         = v.update(k, [](int x) { return x + 7; });
            oracle[k] = old + 7;
        } else {
            v = v.update_if_exists(k, [](int x) { return x - 3; });
            if (oracle.count(k))
                oracle[k] -= 3;
        }
        REQUIRE(v.size() == oracle.size());
        if (op % 100 == 0)
            check_equals_oracle(v, oracle);
    }
    check_equals_oracle(v, oracle);
}

TEST_CASE("sorted_map: string keys")
{
    auto v = SORTED_MAP_T<std::string, std::string>{};
    v      = v.set("hello", "world").set("alpha", "beta").set("zeta", "eta");
    CHECK(v.size() == 3u);
    CHECK(v.at("hello") == "world");
    CHECK(v.front().first == "alpha");
    CHECK(v.back().first == "zeta");
    CHECK(v.begin()->first == "alpha");
}

TEST_CASE("sorted_map: transparent comparator lookups")
{
    auto v = SORTED_MAP_T<std::string, int, std::less<>>{};
    for (auto i = 0; i < 100; ++i)
        v = v.set("key" + std::to_string(i), i);

    CHECK(v.count("key42") == 1u);
    CHECK(v.count("nope") == 0u);
    REQUIRE(v.find("key42") != nullptr);
    CHECK(*v.find("key42") == 42);
    CHECK(v.at("key42") == 42);
    CHECK(v["key42"] == 42);
    CHECK(v.lower_bound("key42")->second == 42);
    CHECK(v.upper_bound("key99") == v.end());
}

TEST_CASE("sorted_map: nth and rank")
{
    auto v = SORTED_MAP_T<int, int>{};
    for (auto i = 0; i < 200; ++i)
        v = v.set(i * 3, i);

    CHECK(v.nth(0)->first == 0);
    CHECK(v.nth(10)->first == 30);
    CHECK(v.nth(199)->first == 597);
    CHECK(v.nth(200) == v.end());
    CHECK(v.nth(4200) == v.end());

    CHECK(v.rank(-1) == 0u);
    CHECK(v.rank(0) == 0u);
    CHECK(v.rank(1) == 1u);
    CHECK(v.rank(30) == 10u);
    CHECK(v.rank(31) == 11u);
    CHECK(v.rank(9999) == 200u);

    auto it = v.nth(100);
    auto n  = std::size_t{};
    for (auto e = v.end(); it != e; ++it)
        ++n;
    CHECK(n == 100u);
}

TEST_CASE("sorted_map: take, drop and split")
{
    auto v = SORTED_MAP_T<int, int>{};
    for (auto i = 0; i < 200; ++i)
        v = v.set(i * 2, i);

    auto t = v.take(50);
    REQUIRE(t.impl().check_tree());
    CHECK(t.size() == 50u);
    CHECK(t.back().first == 98);
    CHECK(t.find(100) == nullptr);
    CHECK(v.take(200).identity() == v.identity());
    CHECK(v.take(1000).identity() == v.identity());
    CHECK(v.take(0).empty());

    auto d = v.drop(50);
    REQUIRE(d.impl().check_tree());
    CHECK(d.size() == 150u);
    CHECK(d.front().first == 100);
    CHECK(v.drop(0).identity() == v.identity());
    CHECK(v.drop(1000).empty());

    auto parts = v.split(100);
    REQUIRE(parts.first.impl().check_tree());
    REQUIRE(parts.second.impl().check_tree());
    CHECK(parts.first.size() == 50u);
    CHECK(parts.second.size() == 150u);
    CHECK(parts.first.back().first == 98);
    CHECK(parts.second.front().first == 100);

    auto odd = v.split(101);
    CHECK(odd.first.size() == 51u);
    CHECK(odd.second.front().first == 102);

    // slicing preserves the original
    CHECK(v.size() == 200u);
    REQUIRE(v.impl().check_tree());
}

TEST_CASE("sorted_map: merge")
{
    auto a = SORTED_MAP_T<int, int>{{1, 10}, {2, 20}, {3, 30}};
    auto b = SORTED_MAP_T<int, int>{{2, 200}, {4, 400}};

    auto m = a.merge(b);
    REQUIRE(m.impl().check_tree());
    CHECK(m.size() == 4u);
    CHECK(m.at(1) == 10);
    CHECK(m.at(2) == 200); // the other map wins
    CHECK(m.at(3) == 30);
    CHECK(m.at(4) == 400);

    auto s = a.merge(b, [](int va, int vb) { return va + vb; });
    CHECK(s.size() == 4u);
    CHECK(s.at(1) == 10);
    CHECK(s.at(2) == 220); // combined
    CHECK(s.at(4) == 400);

    CHECK(a.merge(a).identity() == a.identity());
    CHECK(a.merge(SORTED_MAP_T<int, int>{}).identity() == a.identity());

    auto big_a  = SORTED_MAP_T<int, int>{};
    auto big_b  = SORTED_MAP_T<int, int>{};
    auto oracle = std::map<int, int>{};
    for (auto i = 0; i < 500; ++i) {
        big_a         = big_a.set(i * 2, i);
        oracle[i * 2] = i;
    }
    for (auto i = 0; i < 300; ++i) {
        big_b               = big_b.set(300 + i * 3, -i);
        oracle[300 + i * 3] = -i;
    }
    check_equals_oracle(big_a.merge(big_b), oracle);
}

TEST_CASE("sorted_map: diff")
{
    auto a = SORTED_MAP_T<int, int>{};
    for (auto i = 0; i < 100; ++i)
        a = a.set(i, i);
    auto b = a.set(10, 1000).erase(20).set(200, 42);

    auto added   = std::vector<int>{};
    auto removed = std::vector<int>{};
    auto changed = std::vector<int>{};
    immer::diff(
        a,
        b,
        immer::make_differ(
            [&](const std::pair<int, int>& v) { added.push_back(v.first); },
            [&](const std::pair<int, int>& v) { removed.push_back(v.first); },
            [&](const std::pair<int, int>& x, const std::pair<int, int>& y) {
                CHECK(x.first == y.first);
                CHECK(x.second == 10);
                CHECK(y.second == 1000);
                changed.push_back(x.first);
            }));
    CHECK(added == std::vector<int>{200});
    CHECK(removed == std::vector<int>{20});
    CHECK(changed == std::vector<int>{10});
}

TEST_CASE("sorted_map: chunked algorithms")
{
    auto v = SORTED_MAP_T<int, int>{};
    for (auto i = 0; i < 500; ++i)
        v = v.set(i, 2);
    auto total =
        immer::accumulate(v, 0, [](int acc, const std::pair<int, int>& kv) {
            return acc + kv.second;
        });
    CHECK(total == 1000);
    CHECK(immer::all_of(
        v, [](const std::pair<int, int>& kv) { return kv.second == 2; }));
    CHECK(!immer::all_of(
        v, [](const std::pair<int, int>& kv) { return kv.first < 499; }));
}

TEST_CASE("sorted_map: transient round trip")
{
    auto v = SORTED_MAP_T<int, int>{};
    auto t = v.transient();
    for (auto i = 0; i < 500; ++i)
        t.set(i, i * 2);
    CHECK(t.size() == 500u);
    CHECK(t.at(300) == 600);
    CHECK(t.find(501) == nullptr);
    CHECK(t.count(499) == 1u);

    auto frozen = t.persistent();
    for (auto i = 500; i < 600; ++i)
        t.set(i, i * 2);
    t.erase(0);
    t.update(1, [](int x) { return x + 1; });
    t.update_if_exists(2, [](int x) { return x + 1; });
    t.update_if_exists(9999, [](int x) { return x + 1; });
    auto v2 = std::move(t).persistent();

    REQUIRE(frozen.impl().check_tree());
    REQUIRE(v2.impl().check_tree());
    CHECK(frozen.size() == 500u);
    CHECK(v2.size() == 599u);
    CHECK(frozen.find(599) == nullptr);
    CHECK(*v2.find(599) == 1198);
    CHECK(frozen.at(0) == 0);
    CHECK(v2.find(0) == nullptr);
    CHECK(frozen.at(1) == 2);
    CHECK(v2.at(1) == 3);
    CHECK(v2.at(2) == 5);
    for (auto i = 0; i < 500; ++i)
        REQUIRE(frozen.at(i) == i * 2);

    auto seen = 0;
    auto last = -1;
    for (auto&& kv : v2) {
        REQUIRE(kv.first > last);
        last = kv.first;
        ++seen;
    }
    CHECK(seen == 599);
}

TEST_CASE("sorted_map: move optimized operations")
{
    auto v = SORTED_MAP_T<int, int>{};
    for (auto i = 0; i < 100; ++i)
        v = std::move(v).set(i, i);
    CHECK(v.size() == 100u);
    REQUIRE(v.impl().check_tree());

    v = std::move(v).erase(50);
    CHECK(v.size() == 99u);
    CHECK(v.find(50) == nullptr);

    v = std::move(v).update(51, [](int x) { return x * 2; });
    CHECK(v.at(51) == 102);

    v = std::move(v).update_if_exists(52, [](int x) { return x * 2; });
    CHECK(v.at(52) == 104);

    v = std::move(v).insert({50, 1});
    CHECK(v.at(50) == 1);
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
};

} // namespace

TEST_CASE("sorted_map: values that can not be assigned")
{
    IMMER_GC_TEST_GUARD;

    using map_t = SORTED_MAP_T<int, unassignable>;
    static_assert(!std::is_move_assignable<map_t::value_type>::value, "");

    // the operations that edit in place fall back to copying nodes
    auto v = map_t{};
    for (auto i = 0; i < 200; ++i)
        v = std::move(v).set(i, i);
    for (auto i = 200; i < 300; ++i)
        v = std::move(v).insert({i, i});
    v = std::move(v).set(50, -50);
    v = std::move(v).erase(51);
    v = std::move(v).update(52, [](auto x) { return x.value * 2; });
    v = std::move(v).update(1000, [](auto x) { return x.value + 1; });
    v = std::move(v).update_if_exists(53, [](auto x) { return x.value * 2; });
    REQUIRE(v.impl().check_tree());
    CHECK(v.size() == 300u);
    CHECK(v.at(50).value == -50);
    CHECK(v.find(51) == nullptr);
    CHECK(v.at(52).value == 104);
    CHECK(v.at(1000).value == 1);
    CHECK(v.at(53).value == 106);

    auto t = v.transient();
    for (auto i = 300; i < 500; ++i)
        t.set(i, i);
    t.insert({51, 51});
    t.set(50, 50);
    t.erase(52);
    t.update(53, [](auto x) { return x.value + 1; });
    t.update_if_exists(54, [](auto x) { return x.value + 1; });
    auto v2 = t.persistent();
    REQUIRE(v.impl().check_tree());
    REQUIRE(v2.impl().check_tree());
    CHECK(v.size() == 300u);
    CHECK(v2.size() == 500u);
    CHECK(v.at(50).value == -50);
    CHECK(v2.at(50).value == 50);
    CHECK(v2.at(51).value == 51);
    CHECK(v2.find(52) == nullptr);
    CHECK(v2.at(53).value == 107);
    CHECK(v2.at(54).value == 55);
    CHECK(v2.at(499).value == 499);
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

TEST_CASE("sorted_map: keys and values that can be made out of a list of "
          "themselves")
{
    IMMER_GC_TEST_GUARD;

    using map_t = SORTED_MAP_T<listable, listable>;
    auto values = std::vector<std::pair<listable, listable>>{};
    for (auto i = 0; i < 300; ++i)
        values.push_back({i, i * 2});
    auto shuffled = values;
    std::shuffle(
        shuffled.begin(), shuffled.end(), std::default_random_engine{42});

    auto check = [&](const map_t& m) {
        REQUIRE(m.impl().check_tree());
        REQUIRE(m.size() == 300u);
        for (auto i = 0; i < 300; ++i) {
            REQUIRE(m.find(i) != nullptr);
            REQUIRE(m.at(i).value == i * 2);
        }
        REQUIRE(std::equal(m.begin(), m.end(), values.begin(), values.end()));
    };

    check(map_t(values.begin(), values.end()));
    check(map_t(shuffled.begin(), shuffled.end()));

    auto v = map_t{};
    for (auto& x : shuffled)
        v = v.set(x.first, x.second);
    check(v);

    auto u = map_t{};
    for (auto& x : shuffled)
        u = std::move(u).insert(x);
    check(u);

    auto t = map_t{}.transient();
    for (auto& x : shuffled)
        t.set(x.first, x.second);
    check(t.persistent());

    for (auto i = 0; i < 300; i += 2) {
        v = v.erase(i);
        u = std::move(u).erase(i);
        t.erase(i);
    }
    for (auto i = 0; i < 300; i += 2) {
        v = v.set(i, i);
        u = std::move(u).set(i, i);
        t.set(i, i);
        v = v.update(i, [](auto x) { return listable(x.value * 2); });
        u = std::move(u).update(i,
                                [](auto x) { return listable(x.value * 2); });
        t.update_if_exists(i, [](auto x) { return listable(x.value * 2); });
    }
    check(v);
    check(u);
    check(t.persistent());
    check(v.take(100).merge(v.drop(100)));
}

TEST_CASE("sorted_map: bigger map")
{
    auto values = std::vector<std::pair<int, int>>{};
    for (auto i = 0; i < 10000; ++i)
        values.push_back({i, i * 2});
    auto shuffled = values;
    std::shuffle(
        shuffled.begin(), shuffled.end(), std::default_random_engine{7});

    auto v = SORTED_MAP_T<int, int>{shuffled.begin(), shuffled.end()};
    CHECK(v.size() == 10000u);
    REQUIRE(v.impl().check_tree());
    CHECK(v.at(5000) == 10000);
    CHECK(v.front().first == 0);
    CHECK(v.back().first == 9999);

    auto n    = std::size_t{};
    auto last = -1;
    for (auto&& kv : v) {
        CHECK(kv.first > last);
        last = kv.first;
        ++n;
    }
    CHECK(n == v.size());
}
