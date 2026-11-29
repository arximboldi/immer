//
// immer: immutable data structures for C++
// Copyright (C) 2016, 2017, 2018 Juan Pedro Bolivar Puente
//
// This software is distributed under the Boost Software License, Version 1.0.
// See accompanying file LICENSE or copy at http://boost.org/LICENSE_1_0.txt
//

#define IMMER_DEBUG_STATS 1

#include <immer/detail/bts/btree_iterator.hpp>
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

template <typename Tree>
struct iter_for;

template <typename T, typename KF, typename C, typename MP, bits_t B, bits_t BL>
struct iter_for<btree<T, KF, C, MP, B, BL>>
{
    using type = btree_iterator<T, KF, C, MP, B, BL>;
};

template <typename Tree>
std::vector<int> collect_keys(const Tree& t)
{
    auto out = std::vector<int>{};
    t.for_each_chunk([&](auto fst, auto lst) {
        for (; fst != lst; ++fst)
            out.push_back(typename Tree::key_fn_t{}(*fst));
    });
    return out;
}

template <typename Tree>
void check_keys(const Tree& t, const std::vector<int>& keys)
{
    REQUIRE(t.check_tree());
    REQUIRE(t.size == keys.size());
    REQUIRE(collect_keys(t) == keys);
}

template <typename Vector>
Vector slice(const Vector& v, std::size_t from, std::size_t to)
{
    from = std::min(from, v.size());
    to   = std::min(to, v.size());
    return Vector{v.begin() + from, v.begin() + to};
}

pair_small make_pairs(const std::vector<int>& keys)
{
    auto t = pair_small::empty();
    for (auto k : keys)
        t = t.add({k, k});
    return t;
}

} // namespace

TEST_CASE("bts slice: take and drop")
{
    for (auto n : {0, 1, 5, 16, 17, 100, 257}) {
        auto keys = spread_keys(n, 3);
        auto t    = make_pairs(keys);
        auto cuts = std::vector<std::size_t>{
            0u,
            1u,
            static_cast<std::size_t>(n) / 3u,
            static_cast<std::size_t>(n) / 2u,
            n > 0 ? static_cast<std::size_t>(n) - 1u : 0u,
            static_cast<std::size_t>(n),
            static_cast<std::size_t>(n) + 7u};
        for (auto cut : cuts) {
            auto l = t.take(cut);
            auto r = t.drop(cut);
            check_keys(l, slice(keys, 0u, cut));
            check_keys(r, slice(keys, cut, keys.size()));
        }
        CHECK(t.take(n).root == t.root);
        CHECK(t.take(n + 100).root == t.root);
        CHECK(t.drop(0).root == t.root);
    }

    auto big_values = std::vector<std::pair<int, int>>{};
    for (auto i = 0; i < 20000; ++i)
        big_values.push_back({i * 2, i});
    auto big = pair_set::from_sorted(big_values.begin(), big_values.end());
    for (auto cut : {1u, 3000u, 10000u, 19999u}) {
        auto l = big.take(cut);
        auto r = big.drop(cut);
        REQUIRE(l.check_tree());
        REQUIRE(r.check_tree());
        CHECK(l.size == cut);
        CHECK(r.size == 20000u - cut);
        CHECK(collect_keys(l).back() == static_cast<int>(cut - 1u) * 2);
        CHECK(collect_keys(r).front() == static_cast<int>(cut) * 2);
    }
}

TEST_CASE("bts slice: split by key")
{
    auto n    = 300;
    auto keys = spread_keys(n, 3);
    auto t    = make_pairs(keys);
    for (auto probe = -2; probe <= 3 * n + 2; ++probe) {
        auto parts = t.split(probe);
        auto idx   = static_cast<std::size_t>(
            std::lower_bound(keys.begin(), keys.end(), probe) - keys.begin());
        check_keys(parts.first, slice(keys, 0u, idx));
        check_keys(parts.second, slice(keys, idx, keys.size()));
    }
}

TEST_CASE("bts slice: random slice chains")
{
    auto engine  = std::default_random_engine{42};
    auto op_gen  = std::uniform_int_distribution<int>{0, 99};
    auto key_gen = std::uniform_int_distribution<int>{0, 999};

    auto keys = spread_keys(500, 2, 1);
    auto t    = make_pairs(keys);
    for (auto step = 0; step < 300; ++step) {
        if (keys.size() < 20u) {
            // regrow to keep the tape interesting
            for (auto i = 0; i < 200; ++i) {
                auto k  = key_gen(engine) * 2;
                auto it = std::lower_bound(keys.begin(), keys.end(), k);
                if (it == keys.end() || *it != k)
                    keys.insert(it, k);
                t = t.add({k, k});
            }
        }
        auto oc = op_gen(engine);
        if (oc < 35) {
            auto cut = std::uniform_int_distribution<std::size_t>{
                0u, keys.size()}(engine);
            t    = t.take(cut);
            keys = slice(keys, 0u, cut);
        } else if (oc < 70) {
            auto cut = std::uniform_int_distribution<std::size_t>{
                0u, keys.size()}(engine);
            t    = t.drop(cut);
            keys = slice(keys, cut, keys.size());
        } else {
            auto probe = key_gen(engine) * 2;
            auto parts = t.split(probe);
            auto idx   = static_cast<std::size_t>(
                std::lower_bound(keys.begin(), keys.end(), probe) -
                keys.begin());
            if (oc < 85) {
                t    = parts.first;
                keys = slice(keys, 0u, idx);
            } else {
                t    = parts.second;
                keys = slice(keys, idx, keys.size());
            }
        }
        check_keys(t, keys);
    }
}

TEST_CASE("bts slice: nth and rank")
{
    using it_t = iter_for<pair_small>::type;

    auto n    = 400;
    auto keys = spread_keys(n, 3);
    auto t    = make_pairs(keys);

    for (auto i = std::size_t{0}; i < keys.size(); ++i) {
        auto it = it_t{t, i, it_t::nth_t{}};
        REQUIRE(it->first == keys[i]);
    }
    CHECK(it_t{t, keys.size(), it_t::nth_t{}} ==
          it_t{t, typename it_t::end_t{}});
    CHECK(it_t{t, keys.size() + 42u, it_t::nth_t{}} ==
          it_t{t, typename it_t::end_t{}});

    auto count = 0;
    for (auto it = it_t{t, keys.size() / 2u, it_t::nth_t{}},
              e  = it_t{t, typename it_t::end_t{}};
         it != e;
         ++it)
        ++count;
    CHECK(count == static_cast<int>(keys.size() - keys.size() / 2u));

    for (auto probe = -2; probe <= 3 * n + 2; ++probe) {
        auto idx = static_cast<std::size_t>(
            std::lower_bound(keys.begin(), keys.end(), probe) - keys.begin());
        REQUIRE(t.rank(probe) == idx);
    }
}

TEST_CASE("bts slice: from_sorted and from_range")
{
    for (auto n : {0, 1, 2, 3, 4, 5, 31, 32, 33, 100, 1000}) {
        auto keys   = spread_keys(n, 2);
        auto values = std::vector<std::pair<int, int>>{};
        for (auto k : keys)
            values.push_back({k, k + 1});

        auto t = pair_small::from_sorted(values.begin(), values.end());
        check_keys(t, keys);

        auto u = pair_small::from_range(values.begin(), values.end());
        check_keys(u, keys);
        CHECK(u.get_debug_stats().leaf_count == t.get_debug_stats().leaf_count);
        if (n >= 8) {
            // packed leaves, save for the redistributed last two
            auto stats = t.get_debug_stats();
            CHECK(stats.leaf_count <=
                  static_cast<std::size_t>(n) / branches<2u> + 2u);
        }

        auto shuffled = values;
        std::shuffle(
            shuffled.begin(), shuffled.end(), std::default_random_engine{7});
        auto w = pair_small::from_range(shuffled.begin(), shuffled.end());
        check_keys(w, keys);
    }

    // every size, across the points where the last two nodes of a
    // level share their contents and where the tree grows a level
    for (auto n = 0; n < 300; ++n) {
        auto keys   = spread_keys(n, 3);
        auto values = std::vector<std::pair<int, int>>{};
        for (auto k : keys)
            values.push_back({k, k + 1});
        auto t = pair_small::from_sorted(values.begin(), values.end());
        check_keys(t, keys);
    }

    // repeated keys are not sorted-unique: the last one wins through
    // the fallback path
    auto dups = std::vector<std::pair<int, int>>{{1, 10}, {1, 11}, {2, 20}};
    auto t    = pair_small::from_range(dups.begin(), dups.end());
    REQUIRE(t.check_tree());
    CHECK(t.size == 2u);
    CHECK(find_ptr(t, 1)->second == 11);
}

#ifndef IMMER_NO_EXCEPTIONS

TEST_CASE("bts slice: strong exception safety with throwing values")
{
    for (auto base_n : {5, 21, 85}) {
        auto base = tracked_small::empty();
        for (auto i = 0; i < base_n; ++i)
            base = base.add(tracked{2 * i});
        REQUIRE(base.check_tree());

        for (auto key : {1, base_n, 2 * base_n - 2}) {
            auto before = tracked::instances();
            for (auto countdown = 0;; ++countdown) {
                REQUIRE(countdown < 10000);
                tracked::copies_until_throw() = countdown;
                auto done                     = false;
                try {
                    auto parts                    = base.split(key);
                    tracked::copies_until_throw() = -1;
                    REQUIRE(parts.first.check_tree());
                    REQUIRE(parts.second.check_tree());
                    REQUIRE(parts.first.size + parts.second.size == base.size);
                    done = true;
                } catch (const std::runtime_error&) {
                    tracked::copies_until_throw() = -1;
                    REQUIRE(tracked::instances() == before);
                    REQUIRE(base.check_tree());
                    REQUIRE(base.size == static_cast<size_t>(base_n));
                }
                if (done)
                    break;
            }
            tracked::copies_until_throw() = -1;
            REQUIRE(tracked::instances() == before);
        }
    }
    CHECK(tracked::instances() == 0);
}

TEST_CASE("bts slice: strong exception safety with throwing keys")
{
    for (auto base_n : {5, 21, 85}) {
        auto base = thr_map::empty();
        for (auto i = 0; i < base_n; ++i)
            base = base.add({throwing_key{pad(2 * i)}, i});
        REQUIRE(base.check_tree());

        auto ops = std::vector<std::function<void()>>{
            [&] { base.split(throwing_key{pad(base_n)}); },
            [&] { base.take(static_cast<size_t>(base_n) / 2u); },
            [&] { base.drop(static_cast<size_t>(base_n) / 2u); }};
        for (auto& op : ops) {
            for (auto countdown = 0;; ++countdown) {
                REQUIRE(countdown < 10000);
                throwing_key::copies_until_throw() = countdown;
                auto done                          = false;
                try {
                    op();
                    throwing_key::copies_until_throw() = -1;
                    done                               = true;
                } catch (const std::runtime_error&) {
                    throwing_key::copies_until_throw() = -1;
                    REQUIRE(base.check_tree());
                    REQUIRE(base.size == static_cast<size_t>(base_n));
                }
                if (done)
                    break;
            }
            throwing_key::copies_until_throw() = -1;
        }
    }
}

TEST_CASE("bts slice: from_sorted cleans up on exceptions")
{
    auto values = std::vector<std::pair<int, tracked>>{};
    for (auto i = 0; i < 85; ++i)
        values.push_back({2 * i, tracked{i}});
    auto before = tracked::instances();

    using tree_t = btree<std::pair<int, tracked>,
                         first_fn,
                         std::less<int>,
                         immer::default_memory_policy,
                         2u,
                         2u>;
    for (auto countdown = 0;; ++countdown) {
        REQUIRE(countdown < 10000);
        tracked::copies_until_throw() = countdown;
        auto done                     = false;
        try {
            auto t = tree_t::from_sorted(values.begin(), values.end());
            tracked::copies_until_throw() = -1;
            REQUIRE(t.check_tree());
            REQUIRE(t.size == values.size());
            done = true;
        } catch (const std::runtime_error&) {
            tracked::copies_until_throw() = -1;
            REQUIRE(tracked::instances() == before);
        }
        if (done)
            break;
    }
    tracked::copies_until_throw() = -1;
    REQUIRE(tracked::instances() == before);
}

#endif // IMMER_NO_EXCEPTIONS
