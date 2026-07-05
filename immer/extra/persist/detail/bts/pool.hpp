#pragma once

#include <immer/extra/persist/detail/cereal/compact_map.hpp>
#include <immer/extra/persist/detail/common/pool.hpp>

#include <immer/extra/cereal/immer_map.hpp>
#include <immer/extra/cereal/immer_vector.hpp>

#include <immer/detail/bts/bits.hpp>
#include <immer/map.hpp>
#include <immer/vector.hpp>

#include <cereal/cereal.hpp>

namespace immer::persist::bts {

/**
 * A B-tree inner node is just the list of its children: the separator
 * keys and the cumulative size augmentation are not serialized, as
 * they can always be rederived from the children while loading --
 * `first_key(child)` is a valid separator under the loose separator
 * invariant, and deriving keeps a corrupted pool from ever violating
 * the tree invariants.
 */
struct inner_node
{
    immer::vector<node_id> children;

    friend bool operator==(const inner_node& left, const inner_node& right)
    {
        return left.children == right.children;
    }

    template <class Archive>
    void serialize(Archive& ar)
    {
        ar(CEREAL_NVP(children));
    }
};

/**
 * Container is a sorted container based on `immer::detail::bts`.
 */
template <class Container>
struct container_output_pool
{
    using btree_t = std::decay_t<decltype(std::declval<Container>().impl())>;
    using T       = typename btree_t::value_t;

    static constexpr auto B  = btree_t::bits;
    static constexpr auto BL = btree_t::bits_leaf;

    immer::map<node_id, detail::values_save<T>> leaves;
    immer::map<node_id, inner_node> inners;

    immer::map<const void*, node_id> node_ptr_to_id;

    // Saving the persisted containers, so that no mutations are
    // allowed to happen.
    immer::vector<Container> containers;

    auto tie() const { return std::tie(leaves, inners); }

    friend bool operator==(const container_output_pool& left,
                           const container_output_pool& right)
    {
        return left.tie() == right.tie();
    }

    friend bool operator!=(const container_output_pool& left,
                           const container_output_pool& right)
    {
        return left.tie() != right.tie();
    }

    template <class Archive>
    void save(Archive& ar) const
    {
        auto leaves_copy = leaves;
        auto inners_copy = inners;
        ar(CEREAL_NVP(B),
           CEREAL_NVP(BL),
           cereal::make_nvp("leaves", detail::make_compact_map(leaves_copy)),
           cereal::make_nvp("inners", detail::make_compact_map(inners_copy)));
    }
};

template <class Container>
struct container_input_pool
{
    using btree_t = std::decay_t<decltype(std::declval<Container>().impl())>;
    using T       = typename btree_t::value_t;

    immer::detail::bts::bits_t bits{};
    immer::detail::bts::bits_t bits_leaf{};
    immer::map<node_id, detail::values_load<T>> leaves;
    immer::map<node_id, inner_node> inners;

    auto tie() const { return std::tie(bits, bits_leaf, leaves, inners); }

    friend bool operator==(const container_input_pool& left,
                           const container_input_pool& right)
    {
        return left.tie() == right.tie();
    }

    template <class Archive>
    void load(Archive& ar)
    {
        auto& B  = bits;
        auto& BL = bits_leaf;
        ar(CEREAL_NVP(B),
           CEREAL_NVP(BL),
           cereal::make_nvp("leaves", detail::make_compact_map(leaves)),
           cereal::make_nvp("inners", detail::make_compact_map(inners)));
    }

    void merge_previous(const container_input_pool& other) {}
};

template <class Container>
std::pair<container_output_pool<Container>, node_id>
get_node_id(container_output_pool<Container> pool, const void* ptr)
{
    if (auto* maybe_id = pool.node_ptr_to_id.find(ptr)) {
        auto id = *maybe_id;
        return {std::move(pool), id};
    }

    const auto id       = node_id{pool.node_ptr_to_id.size()};
    pool.node_ptr_to_id = std::move(pool.node_ptr_to_id).set(ptr, id);
    return {std::move(pool), id};
}

// This is needed to be able to use the pool that was not read from
// JSON because the loadable data is set only while reading from JSON.
template <class Container>
container_input_pool<Container>
to_input_pool(const container_output_pool<Container>& pool)
{
    using T     = typename container_output_pool<Container>::T;
    auto leaves = immer::map<node_id, detail::values_load<T>>{};
    for (const auto& item : pool.leaves) {
        leaves = std::move(leaves).set(item.first, item.second);
    }

    return {
        .bits      = container_output_pool<Container>::B,
        .bits_leaf = container_output_pool<Container>::BL,
        .leaves    = std::move(leaves),
        .inners    = pool.inners,
    };
}

} // namespace immer::persist::bts
