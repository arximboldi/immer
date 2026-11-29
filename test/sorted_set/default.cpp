//
// immer: immutable data structures for C++
// Copyright (C) 2016, 2017, 2018 Juan Pedro Bolivar Puente
//
// This software is distributed under the Boost Software License, Version 1.0.
// See accompanying file LICENSE or copy at http://boost.org/LICENSE_1_0.txt
//

#define IMMER_DEBUG_STATS 1

#include <immer/sorted_set.hpp>

#include <array>
#include <cstdint>
#include <string>
#include <type_traits>
#include <utility>

// the default leaf capacity is derived from the value size so that a
// leaf never outgrows an inner node
template <typename Set>
constexpr auto bits_leaf_of =
    std::decay_t<decltype(std::declval<Set>().impl())>::bits_leaf;

// leaf width is capped at twice the inner fanout: unlike a vector, a
// sorted tree searches its leaves
static_assert(bits_leaf_of<immer::sorted_set<std::uint32_t>> == 6, "");
static_assert(bits_leaf_of<immer::sorted_set<std::uint64_t>> == 6, "");
static_assert(bits_leaf_of<immer::sorted_set<std::string>> == 5, "");
// in a set the separator keys are values, so the inner-node budget
// grows alongside the element and leaves stay around 2^5; wrap big
// values in an `immer::box` to narrow them
static_assert(
    bits_leaf_of<immer::sorted_set<std::array<char, 250>, std::less<>>> == 5,
    "");

// nor does the leaf width ever exceed that of the widest node there
// is, which the widest inner nodes would otherwise allow
using widest_set_t =
    immer::sorted_set<char, std::less<char>, immer::default_memory_policy, 16>;
static_assert(bits_leaf_of<widest_set_t> == 16, "");

#define SORTED_SET_T ::immer::sorted_set
#include "generic.ipp"

TEST_CASE("sorted_set: widest nodes")
{
    auto s = widest_set_t{};
    for (auto c : {'i', 'm', 'm', 'e', 'r'})
        s = std::move(s).insert(c);
    REQUIRE(s.impl().check_tree());
    CHECK(s.size() == 4u);
    CHECK(s.count('e') == 1u);
    CHECK(s.count('x') == 0u);
}
