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

#include <boost/container/flat_set.hpp>
#include <immer/algorithm.hpp>
#include <immer/set.hpp>
#include <immer/set_transient.hpp>
#include <immer/sorted_set.hpp>
#include <immer/sorted_set_transient.hpp>
#include <numeric>
#include <set>

namespace {

template <typename T>
struct iter_step
{
    unsigned operator()(unsigned x, const T& y) const { return x + y; }
};

template <>
struct iter_step<std::string>
{
    unsigned operator()(unsigned x, const std::string& y) const
    {
        return x + (unsigned) y.size();
    }
};

template <typename Generator, typename Set>
auto benchmark_iter_std()
{
    return [](nonius::chronometer meter) {
        auto n  = meter.param<N>();
        auto g1 = Generator{}(n);

        auto v = Set{};
        for (auto i = 0u; i < n; ++i)
            v.insert(g1[i]);

        using step_t = iter_step<typename decltype(g1)::value_type>;
        measure(meter, [&] {
            volatile auto c = std::accumulate(v.begin(), v.end(), 0u, step_t{});
            return c;
        });
    };
}

template <typename Generator, typename Set>
auto benchmark_iter_immutable()
{
    return [](nonius::chronometer meter) {
        auto n  = meter.param<N>();
        auto g1 = Generator{}(n);

        auto t = typename Set::transient_type{};
        for (auto i = 0u; i < n; ++i)
            t.insert(g1[i]);
        auto v = std::move(t).persistent();

        using step_t = iter_step<typename decltype(g1)::value_type>;
        measure(meter, [&] {
            volatile auto c = immer::accumulate(v, 0u, step_t{});
            return c;
        });
    };
}

template <typename Generator, typename Set>
auto benchmark_iter_iterator()
{
    return [](nonius::chronometer meter) {
        auto n  = meter.param<N>();
        auto g1 = Generator{}(n);

        auto t = typename Set::transient_type{};
        for (auto i = 0u; i < n; ++i)
            t.insert(g1[i]);
        auto v = std::move(t).persistent();

        using step_t = iter_step<typename decltype(g1)::value_type>;
        measure(meter, [&] {
            volatile auto c = std::accumulate(v.begin(), v.end(), 0u, step_t{});
            return c;
        });
    };
}

} // namespace
