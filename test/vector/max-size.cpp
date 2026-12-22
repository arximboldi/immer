//
// immer: immutable data structures for C++
// Copyright (C) 2016, 2017, 2018 Juan Pedro Bolivar Puente
//
// This software is distributed under the Boost Software License, Version 1.0.
// See accompanying file LICENSE or copy at http://boost.org/LICENSE_1_0.txt
//

#include <immer/vector.hpp>

#include <catch2/catch_test_macros.hpp>

#include <limits>

namespace {

template <immer::detail::rbts::bits_t B, immer::detail::rbts::bits_t BL>
bool max_size_is_big()
{
    using vector_t = immer::vector<int, immer::default_memory_policy, B, BL>;
    // The tree with the most levels holds more than SIZE_MAX >> B elements.
    return vector_t::max_size() > std::numeric_limits<std::size_t>::max() >> B;
}

} // namespace

TEST_CASE("max_size")
{
    CHECK(max_size_is_big<5, 4>());
    CHECK(max_size_is_big<3, 4>());
    CHECK(max_size_is_big<5, 5>());
    CHECK(max_size_is_big<3, 3>());
}
