//
// immer: immutable data structures for C++
// Copyright (C) 2016, 2017, 2018 Juan Pedro Bolivar Puente
//
// This software is distributed under the Boost Software License, Version 1.0.
// See accompanying file LICENSE or copy at http://boost.org/LICENSE_1_0.txt
//

#include <immer/sorted_table.hpp>
#include <immer/sorted_table_transient.hpp>

template <typename T,
          typename KeyFn   = immer::table_key_fn,
          typename Compare = std::less<immer::table_key_t<KeyFn, T>>>
using test_sorted_table_t = immer::
    sorted_table<T, KeyFn, Compare, immer::default_memory_policy, 3u, 3u>;

#define SORTED_TABLE_T test_sorted_table_t
#include "generic.ipp"
