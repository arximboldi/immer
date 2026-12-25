//
// immer: immutable data structures for C++
// Copyright (C) 2016, 2017, 2018 Juan Pedro Bolivar Puente
//
// This software is distributed under the Boost Software License, Version 1.0.
// See accompanying file LICENSE or copy at http://boost.org/LICENSE_1_0.txt
//

#include <immer/flex_vector.hpp>
#include <immer/flex_vector_transient.hpp>

#include <catch2/catch_test_macros.hpp>

#include <string>

namespace {

template <immer::detail::rbts::bits_t B, immer::detail::rbts::bits_t BL>
void check_prepend_move()
{
    using vector_t =
        immer::flex_vector<std::string, immer::default_memory_policy, B, BL>;
    constexpr auto m = std::size_t{1} << BL;

    // Long strings own heap memory, so a sanitizer sees an element that is
    // destroyed twice or never.
    auto value = [](std::size_t i) {
        return std::string(32, 'x') + std::to_string(i);
    };
    auto make = [&](std::size_t first, std::size_t last) {
        auto v = vector_t{};
        for (auto i = first; i < last; ++i)
            v = std::move(v).push_back(value(i));
        return v;
    };
    auto check = [&](const vector_t& v, std::size_t first, std::size_t last) {
        REQUIRE(v.size() == last - first);
        for (auto i = first; i < last; ++i)
            CHECK(v[i - first] == value(i));
    };

    // The sizes include the case where the left side is a full tail and the
    // right side is only a tail.
    for (auto ln = std::size_t{1}; ln <= 2 * m; ++ln)
        for (auto rn = std::size_t{1}; rn <= m; ++rn) {
            auto l = make(0, ln);
            auto r = make(ln, ln + rn);
            // l and r still hold the nodes that the transients take.
            auto t = r.transient();
            t.prepend(l.transient());
            check(t.persistent(), 0, ln + rn);
            check(l, 0, ln);
            check(r, ln, ln + rn);
        }
}

} // namespace

TEST_CASE("prepend a transient whose vector is still alive")
{
    check_prepend_move<3u, 2u>();
    check_prepend_move<5u, 4u>();
}
