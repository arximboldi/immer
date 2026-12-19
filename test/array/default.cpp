//
// immer: immutable data structures for C++
// Copyright (C) 2016, 2017, 2018 Juan Pedro Bolivar Puente
//
// This software is distributed under the Boost Software License, Version 1.0.
// See accompanying file LICENSE or copy at http://boost.org/LICENSE_1_0.txt
//

#include <immer/array.hpp>

#include <cstddef>
#include <set>
#include <utility>

#define VECTOR_T ::immer::array
#include "../vector/generic.ipp"

namespace {

// Keeps track of the address of every live object.  The destructor only ever
// looks at `this`, never at the object's storage, so running it over a slot
// that was never constructed shows up here instead of being undefined noise.
struct tracked
{
    static std::set<const tracked*>& live()
    {
        static auto instances = std::set<const tracked*>{};
        return instances;
    }

    static std::size_t unconstructed_destroyed;

    unsigned value;

    tracked(unsigned v)
        : value{v}
    {
        live().insert(this);
    }
    tracked(const tracked& other)
        : value{other.value}
    {
        live().insert(this);
    }
    tracked& operator=(const tracked& other)
    {
        value = other.value;
        return *this;
    }
    ~tracked()
    {
        if (live().erase(this) == 0u)
            ++unconstructed_destroyed;
    }
};

std::size_t tracked::unconstructed_destroyed = 0;

} // namespace

TEST_CASE("take in place destroys the dropped elements, and only those")
{
    tracked::unconstructed_destroyed = 0;
    {
        // size and capacity are both 2 here, so destroying from the old size
        // used to run ~tracked() one slot past the end of the node allocation
        // and leave the dropped element alive
        auto a = immer::array<tracked>{tracked{0u}, tracked{1u}};
        auto b = std::move(a).take(1u);
        CHECK(b.size() == 1u);
        CHECK(b[0].value == 0u);
        CHECK(tracked::live().size() == 1u);
    }
    CHECK(tracked::live().empty());
    CHECK(tracked::unconstructed_destroyed == 0u);
}
