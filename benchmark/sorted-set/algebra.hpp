//
// immer: immutable data structures for C++
// Copyright (C) 2016, 2017, 2018 Juan Pedro Bolivar Puente
//
// This software is distributed under the Boost Software License, Version 1.0.
// See accompanying file LICENSE or copy at http://boost.org/LICENSE_1_0.txt
//

#pragma once

#include "benchmark/config.hpp"

#if IMMER_BENCHMARK_ABSL
#include <absl/container/btree_set.h>
#endif
#if IMMER_BENCHMARK_TLX
#include <tlx/container/btree_set.hpp>
#endif

#include <algorithm>
#include <immer/sorted_set.hpp>
#include <immer/sorted_set_transient.hpp>
#include <set>
#include <vector>

namespace {

template <typename Generator>
auto make_sorted_values(std::size_t runs)
{
    auto g = Generator{}(runs);
    std::sort(g.begin(), g.end());
    g.erase(std::unique(g.begin(), g.end()), g.end());
    return g;
}

template <typename Generator, typename Set>
auto benchmark_from_sorted()
{
    return [](nonius::chronometer meter) {
        auto n = meter.param<N>();
        auto g = make_sorted_values<Generator>(n);

        measure(meter, [&] { return Set{g.begin(), g.end()}; });
    };
}

template <typename Generator, typename Set>
auto benchmark_merge_disjoint()
{
    return [](nonius::chronometer meter) {
        auto n = meter.param<N>();
        auto g = make_sorted_values<Generator>(n);

        auto half = g.begin() + g.size() / 2;
        auto a    = Set{g.begin(), half};
        auto b    = Set{half, g.end()};
        measure(meter, [&] { return a.merge(b); });
    };
}

template <typename Generator, typename Set>
auto benchmark_merge_overlapping()
{
    return [](nonius::chronometer meter) {
        auto n = meter.param<N>();
        auto g = make_sorted_values<Generator>(n);

        auto a_end   = g.begin() + (2 * g.size()) / 3;
        auto b_begin = g.begin() + g.size() / 3;
        auto a       = Set{g.begin(), a_end};
        auto b       = Set{b_begin, g.end()};
        measure(meter, [&] { return a.merge(b); });
    };
}

template <typename Generator, typename Set>
auto benchmark_merge_std()
{
    return [](nonius::chronometer meter) {
        auto n = meter.param<N>();
        auto g = make_sorted_values<Generator>(n);

        auto a_end   = g.begin() + (2 * g.size()) / 3;
        auto b_begin = g.begin() + g.size() / 3;
        auto a       = Set{g.begin(), a_end};
        auto b       = Set{b_begin, g.end()};
        measure(meter, [&] {
            auto r = a;
            r.insert(b.begin(), b.end());
            return r;
        });
    };
}

template <typename Generator, typename Set>
auto benchmark_take_drop()
{
    return [](nonius::chronometer meter) {
        auto n = meter.param<N>();
        auto g = make_sorted_values<Generator>(n);

        auto v = Set{g.begin(), g.end()};
        measure(meter, [&] {
            auto l          = v.take(v.size() / 2);
            auto r          = v.drop(v.size() / 2);
            volatile auto c = l.size() + r.size();
            return c;
        });
    };
}

} // namespace
