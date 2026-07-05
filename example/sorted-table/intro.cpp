//
// immer: immutable data structures for C++
// Copyright (C) 2016, 2017, 2018 Juan Pedro Bolivar Puente
//
// This software is distributed under the Boost Software License, Version 1.0.
// See accompanying file LICENSE or copy at http://boost.org/LICENSE_1_0.txt
//

// intro/start
#include <immer/sorted_table.hpp>

#include <cassert>
#include <string>

struct note
{
    double time; // used as the key, via KeyFn below
    std::string text;
};

struct note_key
{
    double operator()(const note& n) const noexcept { return n.time; }
    note operator()(note n, double t) const
    {
        n.time = t;
        return n;
    }
};

int main()
{
    auto v0 = immer::sorted_table<note, note_key>{};
    auto v1 = v0.insert({4.5, "la"}).insert({1.0, "do"}).insert({2.5, "mi"});

    // iteration happens in time order
    assert(v1.begin()->text == "do");
    assert(v1.back().text == "la");

    // neighbor queries: the first note at or after t = 2.0
    assert(v1.lower_bound(2.0)->text == "mi");

    // the old value still exists and is unchanged
    assert(v0.size() == 0 && v1.size() == 3);
    return 0;
}
// intro/end
