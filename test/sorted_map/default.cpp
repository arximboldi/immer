//
// immer: immutable data structures for C++
// Copyright (C) 2016, 2017, 2018 Juan Pedro Bolivar Puente
//
// This software is distributed under the Boost Software License, Version 1.0.
// See accompanying file LICENSE or copy at http://boost.org/LICENSE_1_0.txt
//

#define IMMER_DEBUG_STATS 1

#include <immer/sorted_map.hpp>

#include <array>
#include <string>
#include <type_traits>
#include <utility>

// the default leaf capacity is derived from the entry size so that a
// leaf never outgrows an inner node
template <typename Map>
constexpr auto bits_leaf_of =
    std::decay_t<decltype(std::declval<Map>().impl())>::bits_leaf;

static_assert(bits_leaf_of<immer::sorted_map<int, int>> == 6, "");
static_assert(bits_leaf_of<immer::sorted_map<int, std::array<char, 56>>> == 3,
              "");
static_assert(bits_leaf_of<immer::sorted_map<std::string, std::string>> == 4,
              "");

#define SORTED_MAP_T ::immer::sorted_map
#include "generic.ipp"
