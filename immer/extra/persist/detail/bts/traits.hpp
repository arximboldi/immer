#pragma once

#include <immer/extra/persist/detail/bts/input.hpp>
#include <immer/extra/persist/detail/bts/output.hpp>
#include <immer/extra/persist/detail/traits.hpp>
#include <immer/extra/persist/hash_container_conversion.hpp>

#include <immer/sorted_map.hpp>
#include <immer/sorted_set.hpp>
#include <immer/sorted_table.hpp>

#include <boost/hana/functional/id.hpp>

namespace immer::persist::detail {

template <class Container>
struct bts_traits
{
    using output_pool_t = immer::persist::bts::container_output_pool<Container>;
    using input_pool_t  = immer::persist::bts::container_input_pool<Container>;
    using container_id  = immer::persist::node_id;

    template <typename Pool       = input_pool_t,
              typename TransformF = boost::hana::id_t>
    using loader_t =
        immer::persist::bts::container_loader<Container, Pool, TransformF>;

    template <class F>
    static auto transform(F&& func)
    {
        // We can't determine the comparator for the transformed
        // container, so the function must handle the
        // target_container_type_request, like for the hash-based
        // containers.  The transformation must preserve the relative
        // order of the values and the target container must use the
        // same B and BL parameters.
        using NewContainer =
            std::decay_t<decltype(func(target_container_type_request{}))>;
        return NewContainer{};
    }
};

template <typename K,
          typename T,
          typename Compare,
          typename MemoryPolicy,
          immer::detail::bts::bits_t B,
          immer::detail::bts::bits_t BL>
struct container_traits<immer::sorted_map<K, T, Compare, MemoryPolicy, B, BL>>
    : bts_traits<immer::sorted_map<K, T, Compare, MemoryPolicy, B, BL>>
{};

template <typename T,
          typename Compare,
          typename MemoryPolicy,
          immer::detail::bts::bits_t B,
          immer::detail::bts::bits_t BL>
struct container_traits<immer::sorted_set<T, Compare, MemoryPolicy, B, BL>>
    : bts_traits<immer::sorted_set<T, Compare, MemoryPolicy, B, BL>>
{};

template <typename T,
          typename KeyFn,
          typename Compare,
          typename MemoryPolicy,
          immer::detail::bts::bits_t B,
          immer::detail::bts::bits_t BL>
struct container_traits<
    immer::sorted_table<T, KeyFn, Compare, MemoryPolicy, B, BL>>
    : bts_traits<immer::sorted_table<T, KeyFn, Compare, MemoryPolicy, B, BL>>
{};

} // namespace immer::persist::detail
