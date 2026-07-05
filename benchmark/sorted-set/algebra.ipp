//
// immer: immutable data structures for C++
// Copyright (C) 2016, 2017, 2018 Juan Pedro Bolivar Puente
//
// This software is distributed under the Boost Software License, Version 1.0.
// See accompanying file LICENSE or copy at http://boost.org/LICENSE_1_0.txt
//

#include "algebra.hpp"

#ifndef GENERATOR_T
#error "you must define a GENERATOR_T"
#endif

using generator__ = GENERATOR_T;
using t__         = typename decltype(generator__{}(0))::value_type;

// clang-format off
NONIUS_BENCHMARK("from_sorted/immer::sorted_set", benchmark_from_sorted<generator__, immer::sorted_set<t__>>())
NONIUS_BENCHMARK("from_sorted/std::set", benchmark_from_sorted<generator__, std::set<t__>>())
#if IMMER_BENCHMARK_ABSL
NONIUS_BENCHMARK("from_sorted/absl::btree_set", benchmark_from_sorted<generator__, absl::btree_set<t__>>())
#endif
#if IMMER_BENCHMARK_TLX
NONIUS_BENCHMARK("from_sorted/tlx::btree_set", benchmark_from_sorted<generator__, tlx::btree_set<t__>>())
#endif

NONIUS_BENCHMARK("merge/disjoint/immer::sorted_set", benchmark_merge_disjoint<generator__, immer::sorted_set<t__>>())
NONIUS_BENCHMARK("merge/overlap/immer::sorted_set", benchmark_merge_overlapping<generator__, immer::sorted_set<t__>>())
NONIUS_BENCHMARK("merge/overlap/std::set", benchmark_merge_std<generator__, std::set<t__>>())
#if IMMER_BENCHMARK_ABSL
NONIUS_BENCHMARK("merge/overlap/absl::btree_set", benchmark_merge_std<generator__, absl::btree_set<t__>>())
#endif
#if IMMER_BENCHMARK_TLX
NONIUS_BENCHMARK("merge/overlap/tlx::btree_set", benchmark_merge_std<generator__, tlx::btree_set<t__>>())
#endif

NONIUS_BENCHMARK("take_drop/immer::sorted_set", benchmark_take_drop<generator__, immer::sorted_set<t__>>())
// clang-format on
