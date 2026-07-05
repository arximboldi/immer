//
// immer: immutable data structures for C++
// Copyright (C) 2016, 2017, 2018 Juan Pedro Bolivar Puente
//
// This software is distributed under the Boost Software License, Version 1.0.
// See accompanying file LICENSE or copy at http://boost.org/LICENSE_1_0.txt
//

#include "insert.hpp"

#ifndef GENERATOR_T
#error "you must define a GENERATOR_T"
#endif

using generator__ = GENERATOR_T;
using t__         = typename decltype(generator__{}(0))::value_type;

// clang-format off
NONIUS_BENCHMARK("std::set", benchmark_insert_mut_std<generator__, std::set<t__>>())
NONIUS_BENCHMARK("boost::flat_set", benchmark_insert_mut_std<generator__, boost::container::flat_set<t__>>())
#if IMMER_BENCHMARK_ABSL
NONIUS_BENCHMARK("absl::btree_set", benchmark_insert_mut_std<generator__, absl::btree_set<t__>>())
#endif
#if IMMER_BENCHMARK_TLX
NONIUS_BENCHMARK("tlx::btree_set", benchmark_insert_mut_std<generator__, tlx::btree_set<t__>>())
#endif
NONIUS_BENCHMARK("immer::set/5B", benchmark_insert<generator__, immer::set<t__, std::hash<t__>,std::equal_to<t__>,def_memory,5>>())

NONIUS_BENCHMARK("immer::sorted_set/4B", benchmark_insert<generator__, immer::sorted_set<t__, std::less<t__>,def_memory,4,4>>())
NONIUS_BENCHMARK("immer::sorted_set/5B", benchmark_insert<generator__, immer::sorted_set<t__, std::less<t__>,def_memory,5,5>>())
NONIUS_BENCHMARK("immer::sorted_set/6B", benchmark_insert<generator__, immer::sorted_set<t__, std::less<t__>,def_memory,6,6>>())
#ifndef DISABLE_GC_BENCHMARKS
NONIUS_BENCHMARK("immer::sorted_set/GC", benchmark_insert<generator__, immer::sorted_set<t__, std::less<t__>,gc_memory,5,5>>())
#endif
NONIUS_BENCHMARK("immer::sorted_set/UN", benchmark_insert<generator__, immer::sorted_set<t__, std::less<t__>,unsafe_memory,5,5>>())

NONIUS_BENCHMARK("immer::sorted_set/move/5B", benchmark_insert_move<generator__, immer::sorted_set<t__, std::less<t__>,def_memory,5,5>>())
NONIUS_BENCHMARK("immer::sorted_set/move/UN", benchmark_insert_move<generator__, immer::sorted_set<t__, std::less<t__>,unsafe_memory,5,5>>())

NONIUS_BENCHMARK("immer::sorted_set/tran/4B", benchmark_insert_mut_std<generator__, immer::sorted_set_transient<t__, std::less<t__>,def_memory,4,4>>())
NONIUS_BENCHMARK("immer::sorted_set/tran/5B", benchmark_insert_mut_std<generator__, immer::sorted_set_transient<t__, std::less<t__>,def_memory,5,5>>())
NONIUS_BENCHMARK("immer::sorted_set/tran/6B", benchmark_insert_mut_std<generator__, immer::sorted_set_transient<t__, std::less<t__>,def_memory,6,6>>())
NONIUS_BENCHMARK("immer::sorted_set/tran/UN", benchmark_insert_mut_std<generator__, immer::sorted_set_transient<t__, std::less<t__>,unsafe_memory,5,5>>())
// clang-format on
