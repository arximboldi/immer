//
// immer: immutable data structures for C++
// Copyright (C) 2016, 2017, 2018 Juan Pedro Bolivar Puente
//
// This software is distributed under the Boost Software License, Version 1.0.
// See accompanying file LICENSE or copy at http://boost.org/LICENSE_1_0.txt
//

#include <immer/detail/bts/btree.hpp>
#include <immer/heap/cpp_heap.hpp>
#include <immer/heap/heap_policy.hpp>
#include <immer/memory_policy.hpp>

#include "test/detail/bts/util.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <functional>
#include <new>
#include <random>
#include <utility>
#include <vector>

namespace {

// negative means never fail
int allocs_until_fail = -1;

// allocations that were not given back yet
long live_allocs = 0;

} // namespace

// This program replaces the global allocation functions, to make any
// allocation fail on demand and to notice the ones that are never
// given back.  That covers the nodes as much as anything else that
// the tree algorithms may allocate on the side.
//
// A compiler may leave out an allocation together with the matching
// deallocation.  The functions are kept from being inlined so that it
// can not do so after merging only one of the two into its caller,
// which would leave the count unbalanced.

#if defined(_MSC_VER)
#define IMMER_TEST_NOINLINE __declspec(noinline)
#else
#define IMMER_TEST_NOINLINE __attribute__((noinline))
#endif

IMMER_TEST_NOINLINE void* operator new(std::size_t size)
{
#ifndef IMMER_NO_EXCEPTIONS
    if (allocs_until_fail == 0)
        throw std::bad_alloc{};
#endif
    if (allocs_until_fail > 0)
        --allocs_until_fail;
    auto p = std::malloc(size ? size : 1u);
    if (!p)
        std::abort();
    ++live_allocs;
    return p;
}

void* operator new[](std::size_t size) { return operator new(size); }

IMMER_TEST_NOINLINE void operator delete(void* p) noexcept
{
    if (p) {
        --live_allocs;
        std::free(p);
    }
}

void operator delete(void* p, std::size_t) noexcept { operator delete(p); }
void operator delete[](void* p) noexcept { operator delete(p); }
void operator delete[](void* p, std::size_t) noexcept { operator delete(p); }

using namespace immer::detail::bts;
using namespace btstest;

namespace {

// without a free list, so every node goes through the functions above
using plain_memory = immer::memory_policy<immer::heap_policy<immer::cpp_heap>,
                                          immer::default_refcount_policy,
                                          immer::default_lock_policy>;

using value_t = std::pair<int, tracked>;

using tree_t = btree<value_t, first_fn, std::less<int>, plain_memory, 2u, 2u>;

std::vector<value_t> make_values(int count, int stride, int first = 0)
{
    auto values = std::vector<value_t>{};
    for (auto i = 0; i < count; ++i)
        values.push_back({first + i * stride, tracked{i}});
    return values;
}

// what `op` allocates and does not give back
template <typename Fn>
long allocs_left_by(Fn&& op)
{
    auto live = live_allocs;
    op();
    return live_allocs - live;
}

#ifdef IMMER_NO_EXCEPTIONS

// allocations can not be made to fail when they can not report it
template <typename Fn>
void check_alloc_failures(Fn&& op)
{
    op();
}

#else

// runs `op` once for every allocation it makes, having that
// allocation fail, until it finally gets through; a failed run must
// give back everything it took
template <typename Fn>
void check_alloc_failures(Fn&& op)
{
    auto instances = tracked::instances();
    for (auto countdown = 0;; ++countdown) {
        REQUIRE(countdown < 100000);
        auto done         = false;
        auto live         = live_allocs;
        allocs_until_fail = countdown;
        try {
            op();
            allocs_until_fail = -1;
            done              = true;
        } catch (const std::bad_alloc&) {
            allocs_until_fail = -1;
            auto leaked       = live_allocs - live;
            REQUIRE(leaked == 0);
            REQUIRE(tracked::instances() == instances);
        }
        if (done)
            break;
    }
}

#endif // IMMER_NO_EXCEPTIONS

} // namespace

TEST_CASE("bts alloc: everything is given back")
{
    REQUIRE(tracked::instances() == 0);
    {
        auto values = make_values(85, 2);
        auto others = make_values(60, 3, 1);

        CHECK(allocs_left_by([&] {
                  auto t = tree_t::from_sorted(values.begin(), values.end());
                  auto u = tree_t::from_range(others.rbegin(), others.rend());
                  auto e = tree_t::owner_t{};
                  for (auto key : {-1, 41, 0, 84, 168, 171})
                      t = t.add({key, tracked{key}})
                              .sub(key + 2)
                              .union_keep_other(u.drop(7))
                              .difference(u.take(3));
                  for (auto key = 0; key < 100; ++key) {
                      u.add_mut(e, {key, tracked{key}});
                      u.sub_mut(e, key + 100);
                  }
              }) == 0);
    }
    CHECK(tracked::instances() == 0);
}

TEST_CASE("bts alloc: building from a range")
{
    REQUIRE(tracked::instances() == 0);
    {
        // enough values for three levels of inner nodes
        auto sorted   = make_values(85, 2);
        auto shuffled = sorted;
        std::shuffle(
            shuffled.begin(), shuffled.end(), std::default_random_engine{42});

        // nothing is checked while allocations may fail, as checking
        // allocates too
        auto size = std::size_t{};
        check_alloc_failures([&] {
            auto t = tree_t::from_sorted(sorted.begin(), sorted.end());
            size   = t.size;
        });
        CHECK(size == sorted.size());
        size = 0;
        check_alloc_failures([&] {
            auto t = tree_t::from_range(sorted.begin(), sorted.end());
            size   = t.size;
        });
        CHECK(size == sorted.size());
        size = 0;
        check_alloc_failures([&] {
            auto t = tree_t::from_range(shuffled.begin(), shuffled.end());
            size   = t.size;
        });
        CHECK(size == shuffled.size());
    }
    CHECK(tracked::instances() == 0);
}

TEST_CASE("bts alloc: persistent operations")
{
    REQUIRE(tracked::instances() == 0);
    {
        auto values = make_values(85, 2);
        auto others = make_values(60, 3, 1);
        auto base   = tree_t::from_sorted(values.begin(), values.end());
        auto other  = tree_t::from_sorted(others.begin(), others.end());

        // new keys all over the tree, and keys that are there already
        for (auto key : {-1, 1, 41, 85, 169, 171, 0, 84, 168}) {
            check_alloc_failures(
                [&] { auto t = base.add({key, tracked{key}}); });
            check_alloc_failures([&] { auto t = base.sub(key); });
            check_alloc_failures([&] { auto ts = base.split(key); });
        }
        for (auto n : {1u, 4u, 42u, 84u}) {
            check_alloc_failures([&] { auto t = base.take(n); });
            check_alloc_failures([&] { auto t = base.drop(n); });
        }
        check_alloc_failures([&] { auto t = base.union_keep_other(other); });
        check_alloc_failures([&] { auto t = base.intersect(other); });
        check_alloc_failures([&] { auto t = base.difference(other); });
        check_alloc_failures([&] { auto t = other.difference(base); });

        REQUIRE(base.check_tree());
        REQUIRE(other.check_tree());
        CHECK(base.size == values.size());
        CHECK(other.size == others.size());
    }
    CHECK(tracked::instances() == 0);
}

TEST_CASE("bts alloc: transient operations")
{
    REQUIRE(tracked::instances() == 0);
    {
        auto values = make_values(85, 2);
        auto base   = tree_t::from_sorted(values.begin(), values.end());

        // one tree shares all its nodes, the other one owns them
        for (auto owned : {false, true}) {
            auto e    = tree_t::owner_t{};
            auto t    = base;
            auto size = t.size;
            if (owned) {
                t = tree_t::empty();
                for (auto& v : values)
                    t.add_mut(e, v);
            }
            for (auto key : {-1, 1, 41, 85, 169, 171, 173, 175, 177}) {
                check_alloc_failures(
                    [&] { t.add_mut(e, {key, tracked{key}}); });
                REQUIRE(t.check_tree());
                REQUIRE(t.size == ++size);
            }
            for (auto key : {-1, 1, 41, 0, 2, 4, 6, 84, 168}) {
                check_alloc_failures([&] { t.sub_mut(e, key); });
                REQUIRE(t.check_tree());
                REQUIRE(t.size == --size);
            }
        }
        REQUIRE(base.check_tree());
        CHECK(base.size == values.size());
    }
    CHECK(tracked::instances() == 0);
}
