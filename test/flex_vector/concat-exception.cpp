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

#include <memory>
#include <vector>

namespace {

struct copy_failed
{};

// The shared pointer makes every copy of an element observable from the
// outside, so the test can tell whether a failed concatenation destroyed
// elements that belong to the right hand side.
struct watched
{
    std::shared_ptr<int> ref;
    bool fails = false;

    watched() = default;
    watched(std::shared_ptr<int> r, bool f)
        : ref{std::move(r)}
        , fails{f}
    {
    }
    watched(const watched& other)
        : ref{other.ref}
        , fails{other.fails}
    {
        if (other.fails)
            throw copy_failed{};
    }
    watched(watched&&)                 = default;
    watched& operator=(const watched&) = default;
    watched& operator=(watched&&)      = default;
};

using vector_t =
    immer::flex_vector<watched, immer::default_memory_policy, 2, 2>;

// branches<BL> is 4 here, so the left vector has a tail of one element and
// the right one is all tail.  Concatenating them has to fill up the left
// tail and then build a new one out of the rest of the right tail, and it
// is that second step that throws.
struct fixture
{
    std::vector<std::shared_ptr<int>> refs;
    vector_t left;
    vector_t right;

    fixture()
    {
        for (auto i = 0; i < 5; ++i)
            left = std::move(left).push_back({std::make_shared<int>(i), false});
        for (auto i = 0; i < 4; ++i) {
            refs.push_back(std::make_shared<int>(i));
            right = std::move(right).push_back({refs.back(), i == 3});
        }
    }

    void check_right_is_intact() const
    {
        for (auto&& r : refs)
            CHECK(r.use_count() == 2);
    }
};

} // namespace

TEST_CASE("the right hand side survives a failed concatenation")
{
    auto f = fixture{};
    f.check_right_is_intact();

    CHECK_THROWS_AS(std::move(f.left) + f.right, copy_failed);

    f.check_right_is_intact();
}

TEST_CASE("the right hand side survives a failed transient append")
{
    auto f  = fixture{};
    auto lt = f.left.transient();
    auto rt = f.right.transient();
    f.check_right_is_intact();

    CHECK_THROWS_AS(lt.append(std::move(rt)), copy_failed);

    f.check_right_is_intact();
}
