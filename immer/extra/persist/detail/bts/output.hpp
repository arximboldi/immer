#pragma once

#include <immer/extra/persist/detail/bts/pool.hpp>

namespace immer::persist::bts {

template <class Container>
struct output_pool_builder
{
    using btree_t = typename container_output_pool<Container>::btree_t;
    using node_t  = typename btree_t::node_t;
    using T       = typename btree_t::value_t;

    container_output_pool<Container> pool;

    void visit(const node_t* node, immer::detail::bts::count_t level)
    {
        if (level == 0u) {
            visit_leaf(node);
        } else {
            visit_inner(node, level);
        }
    }

    void visit_leaf(const node_t* node)
    {
        auto id = get_node_id(node);
        if (pool.leaves.count(id)) {
            return;
        }

        auto info = persist::detail::values_save<T>{
            node->values(),
            node->values() + node->count(),
        };
        pool.leaves = std::move(pool.leaves).set(id, std::move(info));
    }

    void visit_inner(const node_t* node, immer::detail::bts::count_t level)
    {
        auto id = get_node_id(node);
        if (pool.inners.count(id)) {
            return;
        }

        auto node_info = inner_node{};
        auto fst       = node->children();
        auto lst       = fst + node->count();
        for (; fst != lst; ++fst) {
            node_info.children =
                std::move(node_info.children).push_back(get_node_id(*fst));
            visit(*fst, level - 1u);
        }

        pool.inners = std::move(pool.inners).set(id, node_info);
    }

    node_id get_node_id(const node_t* ptr)
    {
        auto [pool2, id] = immer::persist::bts::get_node_id(
            std::move(pool), static_cast<const void*>(ptr));
        pool = std::move(pool2);
        return id;
    }
};

template <class Container>
std::pair<container_output_pool<Container>, node_id>
add_to_pool(Container container, container_output_pool<Container> pool)
{
    const auto& impl = container.impl();
    auto root_id     = node_id{};
    std::tie(pool, root_id) =
        get_node_id(std::move(pool), static_cast<const void*>(impl.root));

    if (pool.leaves.count(root_id) || pool.inners.count(root_id)) {
        // Already been saved
        return {std::move(pool), root_id};
    }

    auto save = output_pool_builder<Container>{std::move(pool)};
    save.visit(impl.root, impl.depth);
    pool = std::move(save.pool);

    assert(pool.leaves.count(root_id) || pool.inners.count(root_id));

    pool.containers =
        std::move(pool.containers).push_back(std::move(container));

    return {std::move(pool), root_id};
}

} // namespace immer::persist::bts
