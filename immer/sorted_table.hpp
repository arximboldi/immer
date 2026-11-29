//
// immer: immutable data structures for C++
// Copyright (C) 2016, 2017, 2018 Juan Pedro Bolivar Puente
//
// This software is distributed under the Boost Software License, Version 1.0.
// See accompanying file LICENSE or copy at http://boost.org/LICENSE_1_0.txt
//

#pragma once

#include <immer/config.hpp>
#include <immer/detail/bts/btree.hpp>
#include <immer/detail/bts/btree_iterator.hpp>
#include <immer/memory_policy.hpp>
#include <immer/table_key_fn.hpp>

#include <cassert>
#include <functional>
#include <iterator>
#include <stdexcept>
#include <utility>

namespace immer {

template <typename T,
          typename KeyFn,
          typename Compare,
          typename MemoryPolicy,
          detail::bts::bits_t B,
          detail::bts::bits_t BL>
class sorted_table_transient;

/*!
 * Immutable set of values of type `T`, sorted by their key according
 * to `Compare`.  Values are indexed via `operator()(const T&)` from
 * the `KeyFn` template parameter.  By default, the key is `&T::id`.
 *
 * @tparam T     The type of the values to be stored in the container.
 * @tparam KeyFn Type which implements `operator()(const T&)`.
 * @tparam Compare The type of a function object capable of comparing
 *              keys.  It must induce a strict weak ordering and be
 *              stateless and default constructible.
 * @tparam MemoryPolicy Memory management policy. See @ref
 *              memory_policy.
 *
 * @rst
 *
 * This container is based on the same underlying data structure as
 * `immer::sorted_map`, sharing its performance characteristics: data
 * is stored in contiguous chunks of :math:`2^{BL}` elements ordered
 * by key, indexed by inner nodes of :math:`2^{B}` children.  By
 * default, the capacity of the chunks is derived from the size of
 * the elements, such that a chunk never occupies more memory than an
 * inner node.
 *
 * In contrast to `immer::table`, iteration happens in key order and
 * the container supports order based queries like `lower_bound` and
 * `upper_bound`.  In exchange, lookup and update cost
 * :math:`O(\log{}n)` instead of effectively constant time.
 *
 * The container can hold at most :math:`2^{32} - 1` elements.
 *
 * .. warning:: The inner nodes keep copies of some of the keys to
 *    guide the search, and those copies may outlive the element they
 *    were taken from: the key of an element that is erased or
 *    replaced can stay there for as long as the container, or any
 *    other one derived from it, exists.  What `KeyFn` returns is
 *    stored as it is, so it must be a value that stands on its own:
 *    not a tuple of references into the element, like the one that
 *    `std::tie` makes, nor anything else that views memory held
 *    elsewhere, unless that memory outlives all those containers.
 *    `Compare` must also keep giving the same answers for the keys,
 *    which rules out ordering by data kept on the side that changes
 *    over time.
 *
 * **Example**
 *   .. literalinclude:: ../example/sorted-table/intro.cpp
 *      :language: c++
 *      :start-after: intro/start
 *      :end-before:  intro/end
 *
 * @endrst
 *
 */
template <typename T,
          typename KeyFn         = table_key_fn,
          typename Compare       = std::less<table_key_t<KeyFn, T>>,
          typename MemoryPolicy  = default_memory_policy,
          detail::bts::bits_t B  = default_bits,
          detail::bts::bits_t BL = detail::bts::
              derive_bits_leaf<T, table_key_t<KeyFn, T>, MemoryPolicy, B>>
class sorted_table
{
    using K       = table_key_t<KeyFn, T>;
    using value_t = T;

    using move_t =
        std::integral_constant<bool, MemoryPolicy::use_transient_rvalues>;

    struct project_value
    {
        const T& operator()(const value_t& v) const noexcept { return v; }
        T&& operator()(value_t&& v) const noexcept { return std::move(v); }
    };

    struct project_value_ptr
    {
        const T* operator()(const value_t& v) const noexcept
        {
            return std::addressof(v);
        }
    };

    struct combine_value
    {
        template <typename Kf, typename Tf>
        auto operator()(Kf&& k, Tf&& v) const
        {
            return KeyFn{}(std::forward<Tf>(v), std::forward<Kf>(k));
        }
    };

    struct default_value
    {
        const T& operator()() const
        {
            static T v{};
            return v;
        }
    };

    struct error_value
    {
        const T& operator()() const
        {
            IMMER_THROW(std::out_of_range{"key not found"});
        }
    };

    struct constantly_nullptr
    {
        const T* operator()() const { return nullptr; }
    };

    using impl_t =
        detail::bts::btree<value_t, KeyFn, Compare, MemoryPolicy, B, BL>;

public:
    static constexpr auto bits      = B;
    static constexpr auto bits_leaf = BL;

    using key_type        = K;
    using mapped_type     = T;
    using value_type      = T;
    using size_type       = detail::bts::size_t;
    using difference_type = std::ptrdiff_t;
    using key_compare     = Compare;
    using reference       = const value_type&;
    using const_reference = const value_type&;

    using iterator = detail::bts::
        btree_iterator<value_t, KeyFn, Compare, MemoryPolicy, B, BL>;
    using const_iterator   = iterator;
    using reverse_iterator = std::reverse_iterator<iterator>;

    using transient_type =
        sorted_table_transient<T, KeyFn, Compare, MemoryPolicy, B, BL>;

    using memory_policy_type = MemoryPolicy;

    /*!
     * Constructs a table containing the elements in `values`.  If a
     * key is repeated, the last one wins.
     */
    sorted_table(std::initializer_list<value_type> values)
        : impl_{impl_t::from_initializer_list(values)}
    {
    }

    /*!
     * Constructs a table containing the elements in the range defined
     * by the input iterator `first` and range sentinel `last`.  If a
     * key is repeated, the last one wins.
     */
    template <typename Iter,
              typename Sent,
              std::enable_if_t<detail::compatible_sentinel_v<Iter, Sent>,
                               bool> = true>
    sorted_table(Iter first, Sent last)
        : impl_{impl_t::from_range(first, last)}
    {
    }

    /*!
     * Default constructor.  It creates a table of `size() == 0`.  It
     * does not allocate memory and its complexity is @f$ O(1) @f$.
     */
    sorted_table() = default;

    /*!
     * Returns an iterator pointing at the element with the smallest
     * key.  It does not allocate memory and its complexity is
     * @f$ O(\log{}n) @f$.
     */
    IMMER_NODISCARD iterator begin() const { return {impl_}; }

    /*!
     * Returns an iterator pointing just after the element with the
     * biggest key.  It does not allocate and its complexity is
     * @f$ O(1) @f$.
     */
    IMMER_NODISCARD iterator end() const
    {
        return {impl_, typename iterator::end_t{}};
    }

    /*!
     * Returns an iterator that traverses the table in reverse order,
     * starting at the element with the biggest key.
     */
    IMMER_NODISCARD reverse_iterator rbegin() const
    {
        return reverse_iterator{end()};
    }

    /*!
     * Returns an iterator just after the end of the reversed
     * collection.
     */
    IMMER_NODISCARD reverse_iterator rend() const
    {
        return reverse_iterator{begin()};
    }

    /*!
     * Returns the number of elements in the container.  It does
     * not allocate memory and its complexity is @f$ O(1) @f$.
     */
    IMMER_NODISCARD size_type size() const { return impl_.size; }

    /*!
     * Returns `true` if there are no elements in the container.  It
     * does not allocate memory and its complexity is @f$ O(1) @f$.
     */
    IMMER_NODISCARD bool empty() const { return impl_.size == 0; }

    /*!
     * Returns a `const` reference to the element with the smallest
     * key.  Requires `!empty()`.  It does not allocate memory and its
     * complexity is @f$ O(\log{}n) @f$.
     */
    const value_type& front() const
    {
        assert(!empty());
        return *begin();
    }

    /*!
     * Returns a `const` reference to the element with the biggest
     * key.  Requires `!empty()`.  It does not allocate memory and its
     * complexity is @f$ O(\log{}n) @f$.
     */
    const value_type& back() const
    {
        assert(!empty());
        return *--end();
    }

    /*!
     * Returns `1` when the key `k` is contained in the table or `0`
     * otherwise. It won't allocate memory and its complexity is
     * @f$ O(\log{}n) @f$.
     *
     * This overload participates in overload resolution only if
     * `Compare::is_transparent` is valid and denotes a type.
     */
    template <typename Key,
              typename U = Compare,
              typename   = typename U::is_transparent>
    IMMER_NODISCARD size_type count(const Key& k) const
    {
        return impl_.template get<detail::constantly<size_type, 1>,
                                  detail::constantly<size_type, 0>>(k);
    }

    /*!
     * Returns `1` when the key `k` is contained in the table or `0`
     * otherwise. It won't allocate memory and its complexity is
     * @f$ O(\log{}n) @f$.
     */
    IMMER_NODISCARD size_type count(const K& k) const
    {
        return impl_.template get<detail::constantly<size_type, 1>,
                                  detail::constantly<size_type, 0>>(k);
    }

    /*!
     * Returns a `const` reference to the value with key `k`.  If the
     * key is not contained in the table, it returns a default
     * constructed value.  It does not allocate memory and its
     * complexity is @f$ O(\log{}n) @f$.
     *
     * This overload participates in overload resolution only if
     * `Compare::is_transparent` is valid and denotes a type.
     */
    template <typename Key,
              typename U = Compare,
              typename   = typename U::is_transparent>
    IMMER_NODISCARD const T& operator[](const Key& k) const
    {
        return impl_.template get<project_value, default_value>(k);
    }

    /*!
     * Returns a `const` reference to the value with key `k`.  If the
     * key is not contained in the table, it returns a default
     * constructed value.  It does not allocate memory and its
     * complexity is @f$ O(\log{}n) @f$.
     */
    IMMER_NODISCARD const T& operator[](const K& k) const
    {
        return impl_.template get<project_value, default_value>(k);
    }

    /*!
     * Returns a `const` reference to the value with key `k`.  If the
     * key is not contained in the table, throws an
     * `std::out_of_range` error.  It does not allocate memory and its
     * complexity is @f$ O(\log{}n) @f$.
     *
     * This overload participates in overload resolution only if
     * `Compare::is_transparent` is valid and denotes a type.
     */
    template <typename Key,
              typename U = Compare,
              typename   = typename U::is_transparent>
    const T& at(const Key& k) const
    {
        return impl_.template get<project_value, error_value>(k);
    }

    /*!
     * Returns a `const` reference to the value with key `k`.  If the
     * key is not contained in the table, throws an
     * `std::out_of_range` error.  It does not allocate memory and its
     * complexity is @f$ O(\log{}n) @f$.
     */
    const T& at(const K& k) const
    {
        return impl_.template get<project_value, error_value>(k);
    }

    /*!
     * Returns a pointer to the value with key `k`.  If the key is not
     * contained in the table, a `nullptr` is returned.  It does not
     * allocate memory and its complexity is @f$ O(\log{}n) @f$.
     */
    IMMER_NODISCARD const T* find(const K& k) const
    {
        return impl_.template get<project_value_ptr, constantly_nullptr>(k);
    }

    /*!
     * Returns a pointer to the value with key `k`.  If the key is not
     * contained in the table, a `nullptr` is returned.  It does not
     * allocate memory and its complexity is @f$ O(\log{}n) @f$.
     *
     * This overload participates in overload resolution only if
     * `Compare::is_transparent` is valid and denotes a type.
     */
    template <typename Key,
              typename U = Compare,
              typename   = typename U::is_transparent>
    IMMER_NODISCARD const T* find(const Key& k) const
    {
        return impl_.template get<project_value_ptr, constantly_nullptr>(k);
    }

    /*!
     * Returns an iterator pointing at the first element whose key is
     * not less than `k`, or `end()` when there is none.  It does not
     * allocate memory and its complexity is @f$ O(\log{}n) @f$.
     */
    IMMER_NODISCARD iterator lower_bound(const K& k) const
    {
        return {impl_, k, typename iterator::lower_bound_t{}};
    }

    /*!
     * Returns an iterator pointing at the first element whose key is
     * not less than `k`, or `end()` when there is none.  It does not
     * allocate memory and its complexity is @f$ O(\log{}n) @f$.
     *
     * This overload participates in overload resolution only if
     * `Compare::is_transparent` is valid and denotes a type.
     */
    template <typename Key,
              typename U = Compare,
              typename   = typename U::is_transparent>
    IMMER_NODISCARD iterator lower_bound(const Key& k) const
    {
        return {impl_, k, typename iterator::lower_bound_t{}};
    }

    /*!
     * Returns an iterator pointing at the first element whose key is
     * greater than `k`, or `end()` when there is none.  It does not
     * allocate memory and its complexity is @f$ O(\log{}n) @f$.
     */
    IMMER_NODISCARD iterator upper_bound(const K& k) const
    {
        return {impl_, k, typename iterator::upper_bound_t{}};
    }

    /*!
     * Returns an iterator pointing at the first element whose key is
     * greater than `k`, or `end()` when there is none.  It does not
     * allocate memory and its complexity is @f$ O(\log{}n) @f$.
     *
     * This overload participates in overload resolution only if
     * `Compare::is_transparent` is valid and denotes a type.
     */
    template <typename Key,
              typename U = Compare,
              typename   = typename U::is_transparent>
    IMMER_NODISCARD iterator upper_bound(const Key& k) const
    {
        return {impl_, k, typename iterator::upper_bound_t{}};
    }

    /*!
     * Returns an iterator pointing at the element with the `i`-th
     * smallest key, or `end()` when `i >= size()`.  It does not
     * allocate memory and its complexity is @f$ O(\log{}n) @f$.
     */
    IMMER_NODISCARD iterator nth(size_type i) const
    {
        return {impl_, i, typename iterator::nth_t{}};
    }

    /*!
     * Returns the number of elements whose key is less than `k`.  It
     * does not allocate memory and its complexity is
     * @f$ O(\log{}n) @f$.
     */
    IMMER_NODISCARD size_type rank(const K& k) const { return impl_.rank(k); }

    /*!
     * Returns the number of elements whose key is less than `k`.  It
     * does not allocate memory and its complexity is
     * @f$ O(\log{}n) @f$.
     *
     * This overload participates in overload resolution only if
     * `Compare::is_transparent` is valid and denotes a type.
     */
    template <typename Key,
              typename U = Compare,
              typename   = typename U::is_transparent>
    IMMER_NODISCARD size_type rank(const Key& k) const
    {
        return impl_.rank(k);
    }

    /*!
     * Returns a table containing only the `n` elements with the
     * smallest keys, sharing as much structure as possible with this
     * one.  When `n >= size()` it returns this same table.  It may
     * allocate memory and its complexity is @f$ O(\log{}n) @f$.
     */
    IMMER_NODISCARD sorted_table take(size_type n) const
    {
        return impl_.take(n);
    }

    /*!
     * Returns a table without the `n` elements with the smallest
     * keys, sharing as much structure as possible with this one.
     * When `n >= size()` it returns an empty table.  It may allocate
     * memory and its complexity is @f$ O(\log{}n) @f$.
     */
    IMMER_NODISCARD sorted_table drop(size_type n) const
    {
        return impl_.drop(n);
    }

    /*!
     * Returns a pair of tables containing, respectively, the elements
     * with keys before `k` and the elements with keys equivalent to
     * or after `k`, sharing as much structure as possible with this
     * one.  It may allocate memory and its complexity is
     * @f$ O(\log{}n) @f$.
     */
    IMMER_NODISCARD std::pair<sorted_table, sorted_table>
    split(const K& k) const
    {
        auto parts = impl_.split(k);
        return {std::move(parts.first), std::move(parts.second)};
    }

    /*!
     * Returns a pair of tables containing, respectively, the elements
     * with keys before `k` and the elements with keys equivalent to
     * or after `k`, sharing as much structure as possible with this
     * one.  It may allocate memory and its complexity is
     * @f$ O(\log{}n) @f$.
     *
     * This overload participates in overload resolution only if
     * `Compare::is_transparent` is valid and denotes a type.
     */
    template <typename Key,
              typename U = Compare,
              typename   = typename U::is_transparent>
    IMMER_NODISCARD std::pair<sorted_table, sorted_table>
    split(const Key& k) const
    {
        auto parts = impl_.split(k);
        return {std::move(parts.first), std::move(parts.second)};
    }

    /*!
     * Returns whether the tables are equal.  Two tables are equal
     * when they contain equal elements in the same order, compared
     * with their `operator==`.
     */
    IMMER_NODISCARD bool operator==(const sorted_table& other) const
    {
        return impl_.template equals<std::equal_to<value_type>>(other.impl_);
    }
    IMMER_NODISCARD bool operator!=(const sorted_table& other) const
    {
        return !(*this == other);
    }

    /*!
     * Returns a table containing `value`.  If there is already an
     * element with the same key, it is replaced.  It may allocate
     * memory and its complexity is @f$ O(\log{}n) @f$.
     */
    IMMER_NODISCARD sorted_table insert(value_type value) const&
    {
        return impl_.add(std::move(value));
    }
    IMMER_NODISCARD decltype(auto) insert(value_type value) &&
    {
        return insert_move(move_t{}, std::move(value));
    }

    /*!
     * Returns `this->insert(fn((*this)[k]))`.  In particular, `fn`
     * maps `T` to `T`.  The key of the resulting value is set to `k`
     * when the key was not present.  It may allocate memory and its
     * complexity is @f$ O(\log{}n) @f$.
     */
    template <typename Fn>
    IMMER_NODISCARD sorted_table update(key_type k, Fn&& fn) const&
    {
        return impl_
            .template update<project_value, default_value, combine_value>(
                k, std::forward<Fn>(fn));
    }
    template <typename Fn>
    IMMER_NODISCARD decltype(auto) update(key_type k, Fn&& fn) &&
    {
        return update_move(move_t{}, std::move(k), std::forward<Fn>(fn));
    }

    /*!
     * Returns `this->insert(fn((*this)[k]))` when `this->count(k) >
     * 0`, and `*this` otherwise.  In particular, `fn` maps `T` to
     * `T`.  It may allocate memory and its complexity is
     * @f$ O(\log{}n) @f$.
     */
    template <typename Fn>
    IMMER_NODISCARD sorted_table update_if_exists(key_type k, Fn&& fn) const&
    {
        return impl_.template update_if_exists<project_value, combine_value>(
            k, std::forward<Fn>(fn));
    }
    template <typename Fn>
    IMMER_NODISCARD decltype(auto) update_if_exists(key_type k, Fn&& fn) &&
    {
        return update_if_exists_move(
            move_t{}, std::move(k), std::forward<Fn>(fn));
    }

    /*!
     * Returns a table containing the elements of both tables.  For
     * keys present in both, the elements of `other` win.  Structure
     * is shared with the inputs where their ranges of keys do not
     * interleave, which makes this operation very fast when the
     * tables cover disjoint ranges or one of them is small, and it is
     * immediate for two copies of the same table.  Tables that are
     * otherwise derived from one another get no special treatment:
     * merging two big tables that only differ in a few elements
     * visits them all and shares none of their structure.  It may
     * allocate memory and, for tables of sizes @f$ p \le q @f$, its
     * complexity is @f$ O(p \log(q/p)) @f$.
     */
    IMMER_NODISCARD sorted_table merge(const sorted_table& other) const
    {
        return impl_.union_keep_other(other.impl_);
    }

    /*!
     * Returns a table containing the elements of both tables.  For
     * keys present in both, the resulting element is `fn(v, other_v)`,
     * where `v` and `other_v` are the elements in this and the other
     * table respectively.  The result of `fn` must preserve the key.
     * It may allocate memory and, for tables of sizes
     * @f$ p \le q @f$, its complexity is @f$ O(p \log(q/p)) @f$.
     */
    template <typename Fn>
    IMMER_NODISCARD sorted_table merge(const sorted_table& other, Fn&& fn) const
    {
        return impl_.union_resolve(
            other.impl_,
            [&](const value_type& a, const value_type& b) { return fn(a, b); });
    }

    /*!
     * Returns a table without the key `k`.  If the key is not in the
     * table it returns the same table.  It may allocate memory and
     * its complexity is @f$ O(\log{}n) @f$.
     */
    IMMER_NODISCARD sorted_table erase(const K& k) const&
    {
        return impl_.sub(k);
    }
    IMMER_NODISCARD decltype(auto) erase(const K& k) &&
    {
        return erase_move(move_t{}, k);
    }

    /*!
     * Returns a @a transient form of this container, an
     * `immer::sorted_table_transient`.
     */
    IMMER_NODISCARD transient_type transient() const&
    {
        return transient_type{impl_};
    }
    IMMER_NODISCARD transient_type transient() &&
    {
        return transient_type{std::move(impl_)};
    }

    /*!
     * Returns a value that can be used as identity for the container.
     * If two values have the same identity, they are guaranteed to be
     * equal and to contain the same objects.  However, two equal
     * containers are not guaranteed to have the same identity.
     */
    void* identity() const { return impl_.root; }

    // Semi-private
    const impl_t& impl() const { return impl_; }

private:
    friend transient_type;

    sorted_table&& insert_move(std::true_type, value_type value)
    {
        impl_.add_mut({}, std::move(value));
        return std::move(*this);
    }
    sorted_table insert_move(std::false_type, value_type value)
    {
        return impl_.add(std::move(value));
    }

    template <typename Fn>
    sorted_table&& update_move(std::true_type, key_type k, Fn&& fn)
    {
        impl_.template update_mut<project_value, default_value, combine_value>(
            {}, k, std::forward<Fn>(fn));
        return std::move(*this);
    }
    template <typename Fn>
    sorted_table update_move(std::false_type, key_type k, Fn&& fn)
    {
        return impl_
            .template update<project_value, default_value, combine_value>(
                k, std::forward<Fn>(fn));
    }

    template <typename Fn>
    sorted_table&& update_if_exists_move(std::true_type, key_type k, Fn&& fn)
    {
        impl_.template update_if_exists_mut<project_value, combine_value>(
            {}, k, std::forward<Fn>(fn));
        return std::move(*this);
    }
    template <typename Fn>
    sorted_table update_if_exists_move(std::false_type, key_type k, Fn&& fn)
    {
        return impl_.template update_if_exists<project_value, combine_value>(
            k, std::forward<Fn>(fn));
    }

    sorted_table&& erase_move(std::true_type, const key_type& k)
    {
        impl_.sub_mut({}, k);
        return std::move(*this);
    }
    sorted_table erase_move(std::false_type, const key_type& k)
    {
        return impl_.sub(k);
    }

    // for immer::persist
public:
    sorted_table(impl_t impl)
        : impl_(std::move(impl))
    {
    }

private:
    impl_t impl_ = impl_t::empty();
};

} // namespace immer
