//
// immer: immutable data structures for C++
// Copyright (C) 2016, 2017, 2018 Juan Pedro Bolivar Puente
//
// This software is distributed under the Boost Software License, Version 1.0.
// See accompanying file LICENSE or copy at http://boost.org/LICENSE_1_0.txt
//

#pragma once

#include <type_traits>
#include <utility>

namespace immer {

/*!
 * Function template to get the key in `immer::table_key_fn`.
 * It assumes the key is `id` class member.
 */
template <typename T>
auto get_table_key(T const& x) noexcept(
    std::is_nothrow_copy_constructible<decltype(x.id)>::value) -> decltype(x.id)
{
    return x.id;
}

/*!
 * Function template to set the key in `immer::table_key_fn`.
 * It assumes the key is `id` class member.
 */
template <typename T, typename K>
auto set_table_key(T x, K&& k) -> T
{
    x.id = std::forward<K>(k);
    return x;
}

/*!
 * Default value for `KeyFn` in `immer::table` and
 * `immer::sorted_table`.  It assumes the key is `id` class member.
 */
struct table_key_fn
{
    template <typename T>
    decltype(auto) operator()(T&& x) const
        noexcept(noexcept(get_table_key(std::forward<T>(x))))
    {
        return get_table_key(std::forward<T>(x));
    }

    template <typename T, typename K>
    auto operator()(T&& x, K&& k) const
    {
        return set_table_key(std::forward<T>(x), std::forward<K>(k));
    }
};

template <typename KeyFn, typename T>
using table_key_t = std::decay_t<decltype(KeyFn{}(std::declval<T>()))>;

} // namespace immer
