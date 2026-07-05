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
#include <immer/set.hpp>
#include <immer/set_transient.hpp>
#include <immer/sorted_set.hpp>
#include <immer/sorted_set_transient.hpp>
#include <set>

namespace {

template <typename T = unsigned>
auto make_generator_ranged(std::size_t runs)
{
    assert(runs > 0);
    auto engine = std::default_random_engine{13};
    auto dist   = std::uniform_int_distribution<T>{0, (T) runs - 1};
    auto r      = std::vector<T>(runs);
    std::generate_n(r.begin(), runs, std::bind(dist, engine));
    return r;
}

template <typename Generator, typename Set>
auto benchmark_access()
{
    return [](nonius::chronometer meter) {
        auto n  = meter.param<N>();
        auto g1 = Generator{}(n);
        auto g2 = make_generator_ranged(n);

        auto v = Set{};
        for (auto i = 0u; i < n; ++i)
            v.insert(g1[i]);

        measure(meter, [&] {
            auto c = 0u;
            for (auto i = 0u; i < n; ++i)
                c += v.count(g1[g2[i]]);
            volatile auto r = c;
            return r;
        });
    };
}

template <typename Generator, typename Set>
auto benchmark_access_immutable()
{
    return [](nonius::chronometer meter) {
        auto n  = meter.param<N>();
        auto g1 = Generator{}(n);
        auto g2 = make_generator_ranged(n);

        auto t = typename Set::transient_type{};
        for (auto i = 0u; i < n; ++i)
            t.insert(g1[i]);
        auto v = std::move(t).persistent();

        measure(meter, [&] {
            auto c = 0u;
            for (auto i = 0u; i < n; ++i)
                c += v.count(g1[g2[i]]);
            volatile auto r = c;
            return r;
        });
    };
}

template <typename Generator, typename Set>
auto benchmark_lower_bound()
{
    return [](nonius::chronometer meter) {
        auto n  = meter.param<N>();
        auto g1 = Generator{}(n);
        auto g2 = make_generator_ranged(n);

        auto t = typename Set::transient_type{};
        for (auto i = 0u; i < n; ++i)
            t.insert(g1[i]);
        auto v = std::move(t).persistent();

        measure(meter, [&] {
            auto c = 0u;
            for (auto i = 0u; i < n; ++i)
                c += v.lower_bound(g1[g2[i]]) != v.end();
            volatile auto r = c;
            return r;
        });
    };
}

template <typename Generator, typename Set>
auto benchmark_lower_bound_std()
{
    return [](nonius::chronometer meter) {
        auto n  = meter.param<N>();
        auto g1 = Generator{}(n);
        auto g2 = make_generator_ranged(n);

        auto v = Set{};
        for (auto i = 0u; i < n; ++i)
            v.insert(g1[i]);

        measure(meter, [&] {
            auto c = 0u;
            for (auto i = 0u; i < n; ++i)
                c += v.lower_bound(g1[g2[i]]) != v.end();
            volatile auto r = c;
            return r;
        });
    };
}

} // namespace
