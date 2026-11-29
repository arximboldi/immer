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

#include <algorithm>
#include <cassert>
#include <functional>
#include <iterator>

namespace immer {

template <typename T,
          typename Compare,
          typename MemoryPolicy,
          detail::bts::bits_t B,
          detail::bts::bits_t BL>
class sorted_set_transient;

/*!
 * Immutable set of values of type `T`, sorted according to `Compare`.
 *
 * @tparam T    The type of the values to be stored in the container.
 * @tparam Compare The type of a function object capable of comparing
 *              values of type `T`.  It must induce a strict weak
 *              ordering and be stateless and default constructible.
 * @tparam MemoryPolicy Memory management policy. See @ref
 *              memory_policy.
 *
 * @rst
 *
 * This container provides a good trade-off between cache locality,
 * search, update performance and structural sharing.  It does so by
 * storing the data in contiguous chunks of :math:`2^{BL}` elements
 * ordered by `Compare`, indexed by inner nodes of :math:`2^{B}`
 * children.  By default, the capacity of the chunks is derived from
 * the size of the elements, such that a chunk never occupies more
 * memory than an inner node: small elements get long chunks,
 * favouring locality.  Note that in a set the separator keys held by
 * the inner nodes are elements themselves, so both node kinds grow
 * alongside `T` --- when storing big objects, updates and structural
 * sharing can be kept cheap by wrapping them in an `immer::box`.
 *
 * In contrast to `immer::set`, iteration happens in the order defined
 * by `Compare`, and the container supports order based queries like
 * `lower_bound` and `upper_bound`.  In exchange, lookup and update
 * cost :math:`O(\log{}n)` instead of effectively constant time.
 *
 * The container can hold at most :math:`2^{32} - 1` elements.
 *
 * .. warning:: The inner nodes keep copies of some of the elements
 *    to guide the search, and those copies may outlive the element
 *    they were taken from: one that is erased or replaced can stay
 *    there for as long as the container, or any other one derived
 *    from it, exists.  Elements must therefore own everything that
 *    they are compared by --- one that views memory held elsewhere,
 *    like a `std::string_view`, is only safe while that memory
 *    outlives all those containers --- and `Compare` must keep
 *    giving the same answers for them, which rules out ordering by
 *    data kept on the side that changes over time.
 *
 * **Example**
 *   .. literalinclude:: ../example/sorted-set/intro.cpp
 *      :language: c++
 *      :start-after: intro/start
 *      :end-before:  intro/end
 *
 * @endrst
 *
 */
template <typename T,
          typename Compare      = std::less<T>,
          typename MemoryPolicy = default_memory_policy,
          detail::bts::bits_t B = default_bits,
          detail::bts::bits_t BL =
              detail::bts::derive_bits_leaf<T, T, MemoryPolicy, B>>
class sorted_set
{
    using move_t =
        std::integral_constant<bool, MemoryPolicy::use_transient_rvalues>;

    struct key_fn
    {
        const T& operator()(const T& v) const noexcept { return v; }
    };

    struct project_value_ptr
    {
        const T* operator()(const T& v) const noexcept { return &v; }
    };

    struct constantly_nullptr
    {
        const T* operator()() const { return nullptr; }
    };

    using impl_t = detail::bts::btree<T, key_fn, Compare, MemoryPolicy, B, BL>;

public:
    static constexpr auto bits      = B;
    static constexpr auto bits_leaf = BL;

    using key_type        = T;
    using value_type      = T;
    using size_type       = detail::bts::size_t;
    using difference_type = std::ptrdiff_t;
    using key_compare     = Compare;
    using reference       = const T&;
    using const_reference = const T&;

    using iterator =
        detail::bts::btree_iterator<T, key_fn, Compare, MemoryPolicy, B, BL>;
    using const_iterator   = iterator;
    using reverse_iterator = std::reverse_iterator<iterator>;

    using transient_type =
        sorted_set_transient<T, Compare, MemoryPolicy, B, BL>;

    using memory_policy_type = MemoryPolicy;

    /*!
     * Constructs a set containing the elements in `values`.
     */
    sorted_set(std::initializer_list<value_type> values)
        : impl_{impl_t::from_initializer_list(values)}
    {
    }

    /*!
     * Constructs a set containing the elements in the range defined
     * by the input iterator `first` and range sentinel `last`.
     */
    template <typename Iter,
              typename Sent,
              std::enable_if_t<detail::compatible_sentinel_v<Iter, Sent>,
                               bool> = true>
    sorted_set(Iter first, Sent last)
        : impl_{impl_t::from_range(first, last)}
    {
    }

    /*!
     * Default constructor.  It creates a set of `size() == 0`.  It
     * does not allocate memory and its complexity is @f$ O(1) @f$.
     */
    sorted_set() = default;

    /*!
     * Returns an iterator pointing at the smallest element.  It does
     * not allocate memory and its complexity is @f$ O(\log{}n) @f$.
     */
    IMMER_NODISCARD iterator begin() const { return {impl_}; }

    /*!
     * Returns an iterator pointing just after the biggest element.
     * It does not allocate and its complexity is @f$ O(1) @f$.
     */
    IMMER_NODISCARD iterator end() const
    {
        return {impl_, typename iterator::end_t{}};
    }

    /*!
     * Returns an iterator that traverses the set in reverse order,
     * starting at the biggest element.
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
     * Returns a `const` reference to the smallest element.  Requires
     * `!empty()`.  It does not allocate memory and its complexity is
     * @f$ O(\log{}n) @f$.
     */
    const T& front() const
    {
        assert(!empty());
        return *begin();
    }

    /*!
     * Returns a `const` reference to the biggest element.  Requires
     * `!empty()`.  It does not allocate memory and its complexity is
     * @f$ O(\log{}n) @f$.
     */
    const T& back() const
    {
        assert(!empty());
        return *--end();
    }

    /*!
     * Returns `1` when `value` is contained in the set or `0`
     * otherwise. It won't allocate memory and its complexity is
     * @f$ O(\log{}n) @f$.
     *
     * This overload participates in overload resolution only if
     * `Compare::is_transparent` is valid and denotes a type.
     */
    template <typename Key,
              typename U = Compare,
              typename   = typename U::is_transparent>
    IMMER_NODISCARD size_type count(const Key& value) const
    {
        return impl_.template get<detail::constantly<size_type, 1>,
                                  detail::constantly<size_type, 0>>(value);
    }

    /*!
     * Returns `1` when `value` is contained in the set or `0`
     * otherwise. It won't allocate memory and its complexity is
     * @f$ O(\log{}n) @f$.
     */
    IMMER_NODISCARD size_type count(const T& value) const
    {
        return impl_.template get<detail::constantly<size_type, 1>,
                                  detail::constantly<size_type, 0>>(value);
    }

    /*!
     * Returns a pointer to the equivalent element in the set, or
     * `nullptr` when it is not contained in the set.  It does not
     * allocate memory and its complexity is @f$ O(\log{}n) @f$.
     */
    IMMER_NODISCARD const T* find(const T& value) const
    {
        return impl_.template get<project_value_ptr, constantly_nullptr>(value);
    }

    /*!
     * Returns a pointer to the equivalent element in the set, or
     * `nullptr` when it is not contained in the set.  It does not
     * allocate memory and its complexity is @f$ O(\log{}n) @f$.
     *
     * This overload participates in overload resolution only if
     * `Compare::is_transparent` is valid and denotes a type.
     */
    template <typename Key,
              typename U = Compare,
              typename   = typename U::is_transparent>
    IMMER_NODISCARD const T* find(const Key& value) const
    {
        return impl_.template get<project_value_ptr, constantly_nullptr>(value);
    }

    /*!
     * Returns an iterator pointing at the first element that is not
     * less than `value`, or `end()` when there is none.  It does not
     * allocate memory and its complexity is @f$ O(\log{}n) @f$.
     */
    IMMER_NODISCARD iterator lower_bound(const T& value) const
    {
        return {impl_, value, typename iterator::lower_bound_t{}};
    }

    /*!
     * Returns an iterator pointing at the first element that is not
     * less than `value`, or `end()` when there is none.  It does not
     * allocate memory and its complexity is @f$ O(\log{}n) @f$.
     *
     * This overload participates in overload resolution only if
     * `Compare::is_transparent` is valid and denotes a type.
     */
    template <typename Key,
              typename U = Compare,
              typename   = typename U::is_transparent>
    IMMER_NODISCARD iterator lower_bound(const Key& value) const
    {
        return {impl_, value, typename iterator::lower_bound_t{}};
    }

    /*!
     * Returns an iterator pointing at the first element that is
     * greater than `value`, or `end()` when there is none.  It does
     * not allocate memory and its complexity is @f$ O(\log{}n) @f$.
     */
    IMMER_NODISCARD iterator upper_bound(const T& value) const
    {
        return {impl_, value, typename iterator::upper_bound_t{}};
    }

    /*!
     * Returns an iterator pointing at the first element that is
     * greater than `value`, or `end()` when there is none.  It does
     * not allocate memory and its complexity is @f$ O(\log{}n) @f$.
     *
     * This overload participates in overload resolution only if
     * `Compare::is_transparent` is valid and denotes a type.
     */
    template <typename Key,
              typename U = Compare,
              typename   = typename U::is_transparent>
    IMMER_NODISCARD iterator upper_bound(const Key& value) const
    {
        return {impl_, value, typename iterator::upper_bound_t{}};
    }

    /*!
     * Returns an iterator pointing at the `i`-th smallest element, or
     * `end()` when `i >= size()`.  It does not allocate memory and
     * its complexity is @f$ O(\log{}n) @f$.
     */
    IMMER_NODISCARD iterator nth(size_type i) const
    {
        return {impl_, i, typename iterator::nth_t{}};
    }

    /*!
     * Returns the number of elements that are less than `value`.  It
     * does not allocate memory and its complexity is
     * @f$ O(\log{}n) @f$.
     */
    IMMER_NODISCARD size_type rank(const T& value) const
    {
        return impl_.rank(value);
    }

    /*!
     * Returns the number of elements that are less than `value`.  It
     * does not allocate memory and its complexity is
     * @f$ O(\log{}n) @f$.
     *
     * This overload participates in overload resolution only if
     * `Compare::is_transparent` is valid and denotes a type.
     */
    template <typename Key,
              typename U = Compare,
              typename   = typename U::is_transparent>
    IMMER_NODISCARD size_type rank(const Key& value) const
    {
        return impl_.rank(value);
    }

    /*!
     * Returns a set containing only the `n` smallest elements,
     * sharing as much structure as possible with this one.  When
     * `n >= size()` it returns this same set.  It may allocate memory
     * and its complexity is @f$ O(\log{}n) @f$.
     */
    IMMER_NODISCARD sorted_set take(size_type n) const { return impl_.take(n); }

    /*!
     * Returns a set without the `n` smallest elements, sharing as
     * much structure as possible with this one.  When `n >= size()`
     * it returns an empty set.  It may allocate memory and its
     * complexity is @f$ O(\log{}n) @f$.
     */
    IMMER_NODISCARD sorted_set drop(size_type n) const { return impl_.drop(n); }

    /*!
     * Returns a pair of sets containing, respectively, the elements
     * before `value` and the elements equivalent to or after `value`,
     * sharing as much structure as possible with this one.  It may
     * allocate memory and its complexity is @f$ O(\log{}n) @f$.
     */
    IMMER_NODISCARD std::pair<sorted_set, sorted_set>
    split(const T& value) const
    {
        auto parts = impl_.split(value);
        return {std::move(parts.first), std::move(parts.second)};
    }

    /*!
     * Returns a pair of sets containing, respectively, the elements
     * before `value` and the elements equivalent to or after `value`,
     * sharing as much structure as possible with this one.  It may
     * allocate memory and its complexity is @f$ O(\log{}n) @f$.
     *
     * This overload participates in overload resolution only if
     * `Compare::is_transparent` is valid and denotes a type.
     */
    template <typename Key,
              typename U = Compare,
              typename   = typename U::is_transparent>
    IMMER_NODISCARD std::pair<sorted_set, sorted_set>
    split(const Key& value) const
    {
        auto parts = impl_.split(value);
        return {std::move(parts.first), std::move(parts.second)};
    }

    /*!
     * Returns whether the sets are equal.  Two sets are equal when
     * they contain equal elements in the same order, this is,
     * elements are compared with their `operator==`.
     */
    IMMER_NODISCARD bool operator==(const sorted_set& other) const
    {
        return impl_.template equals<std::equal_to<value_type>>(other.impl_);
    }
    IMMER_NODISCARD bool operator!=(const sorted_set& other) const
    {
        return !(*this == other);
    }

    /*!
     * Returns a set containing `value`.  If the value is already in
     * the set, it replaces the equivalent value in the set.  It may
     * allocate memory and its complexity is @f$ O(\log{}n) @f$.
     */
    IMMER_NODISCARD sorted_set insert(T value) const&
    {
        return impl_.add(std::move(value));
    }
    IMMER_NODISCARD decltype(auto) insert(T value) &&
    {
        return insert_move(move_t{}, std::move(value));
    }

    /*!
     * Returns a set containing all the elements of both sets.  For
     * equivalent elements present in both, those of `other` win.
     * Structure is shared with the inputs where their ranges do not
     * interleave, which makes this operation very fast when the sets
     * cover disjoint ranges or one of them is small, and it is
     * immediate for two copies of the same set.  Sets that are
     * otherwise derived from one another get no special treatment:
     * merging two big sets that only differ in a few elements visits
     * them all and shares none of their structure.  It may allocate
     * memory and, for sets of sizes @f$ p \le q @f$, its complexity
     * is @f$ O(p \log(q/p)) @f$.
     */
    IMMER_NODISCARD sorted_set merge(const sorted_set& other) const
    {
        return impl_.union_keep_other(other.impl_);
    }

    /*!
     * Returns a set with the elements of this set that have an
     * equivalent element in `other`.  It may allocate memory and, for
     * sets of sizes @f$ p \le q @f$, its complexity is
     * @f$ O(p \log(q/p)) @f$.
     */
    IMMER_NODISCARD sorted_set intersect(const sorted_set& other) const
    {
        return impl_.intersect(other.impl_);
    }

    /*!
     * Returns a set with the elements of this set that do not have an
     * equivalent element in `other`.  It may allocate memory and, for
     * sets of sizes @f$ p \le q @f$, its complexity is
     * @f$ O(p \log(q/p)) @f$.
     */
    IMMER_NODISCARD sorted_set difference(const sorted_set& other) const
    {
        return impl_.difference(other.impl_);
    }

    /*!
     * Returns a set without `value`.  If the value is not in the set
     * it returns the same set.  It may allocate memory and its
     * complexity is @f$ O(\log{}n) @f$.
     */
    IMMER_NODISCARD sorted_set erase(const T& value) const&
    {
        return impl_.sub(value);
    }
    IMMER_NODISCARD decltype(auto) erase(const T& value) &&
    {
        return erase_move(move_t{}, value);
    }

    /*!
     * Returns a @a transient form of this container, an
     * `immer::sorted_set_transient`.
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
     * Returns a value that can be used as identity for the container.  If two
     * values have the same identity, they are guaranteed to be equal and to
     * contain the same objects.  However, two equal containers are not
     * guaranteed to have the same identity.
     */
    void* identity() const { return impl_.root; }

    // Semi-private
    const impl_t& impl() const { return impl_; }

private:
    friend transient_type;

    sorted_set&& insert_move(std::true_type, T value)
    {
        impl_.add_mut({}, std::move(value));
        return std::move(*this);
    }
    sorted_set insert_move(std::false_type, T value)
    {
        return impl_.add(std::move(value));
    }

    sorted_set&& erase_move(std::true_type, const T& value)
    {
        impl_.sub_mut({}, value);
        return std::move(*this);
    }
    sorted_set erase_move(std::false_type, const T& value)
    {
        return impl_.sub(value);
    }

    // for immer::persist
public:
    sorted_set(impl_t impl)
        : impl_(std::move(impl))
    {
    }

private:
    impl_t impl_ = impl_t::empty();
};

static_assert(std::is_nothrow_move_constructible<sorted_set<int>>::value,
              "sorted_set is not nothrow move constructible");
static_assert(std::is_nothrow_move_assignable<sorted_set<int>>::value,
              "sorted_set is not nothrow move assignable");

} // namespace immer
