#pragma once

#include <immer/extra/persist/detail/bts/pool.hpp>
#include <immer/extra/persist/detail/node_ptr.hpp>
#include <immer/extra/persist/errors.hpp>

#include <immer/set.hpp>

#include <boost/hana/functional/id.hpp>

#include <cstddef>
#include <utility>
#include <vector>

namespace immer::persist::bts {

class same_depth_children_exception : public pool_exception
{
public:
    same_depth_children_exception(node_id id,
                                  std::size_t expected_depth,
                                  node_id child_id,
                                  std::size_t real_depth)
        : pool_exception{
              fmt::format("All children of node {} must have the same depth "
                          "{}, but the child {} has depth {}",
                          id,
                          expected_depth,
                          child_id,
                          real_depth)}
    {
    }
};

class tree_corrupted_exception : public pool_exception
{
public:
    tree_corrupted_exception(node_id id, const std::string& what)
        : pool_exception{fmt::format(
              "Loaded container with root ID {} is corrupted: {}", id, what)}
    {
    }
};

class ambiguous_node_id : public pool_exception
{
public:
    explicit ambiguous_node_id(node_id id)
        : pool_exception{
              fmt::format("Node ID {} is both a leaf and an inner node", id)}
    {
    }
};

class tree_too_deep_exception : public pool_exception
{
public:
    tree_too_deep_exception(node_id id, std::size_t max_depth)
        : pool_exception{fmt::format(
              "Node {} is part of a path of more than {} inner nodes, which "
              "is more than a tree can have",
              id,
              max_depth)}
    {
    }
};

class incompatible_bits_parameters : public pool_exception
{
public:
    incompatible_bits_parameters(immer::detail::bts::bits_t loader_bits,
                                 immer::detail::bts::bits_t loader_bits_leaf,
                                 immer::detail::bts::bits_t pool_bits,
                                 immer::detail::bts::bits_t pool_bits_leaf)
        : pool_exception{
              fmt::format("B and BL parameters must be the same. Loader "
                          "expects {} and {} but the pool has {} and {}",
                          loader_bits,
                          loader_bits_leaf,
                          pool_bits,
                          pool_bits_leaf)}
    {
    }
};

/**
 * Loads sorted containers out of a pool of B-tree nodes.
 *
 * The separator keys and the size augmentation of the inner nodes are
 * not part of the pool: they are rederived from the loaded children,
 * which guarantees by construction that they are consistent.  The
 * tree invariants (uniform depth, in-node capacities, global key
 * order, fill minima) are validated while loading and via the tree
 * checker before a container is handed out, so a corrupted pool can
 * not produce a broken container.  The work of rejecting one is
 * bounded by the size of the pool: no path is followed deeper than a
 * valid tree can be, and the tree checker stops at the first broken
 * invariant.
 *
 * When a transforming function is provided, it is applied to the
 * values as they are loaded.  The transformation must preserve the
 * relative order of the values (for maps, not touching the keys is
 * always safe); otherwise the loading fails with
 * `tree_corrupted_exception`.
 */
template <class Container,
          typename Pool       = container_input_pool<Container>,
          typename TransformF = boost::hana::id_t>
class container_loader
{
    using btree_t  = std::decay_t<decltype(std::declval<Container>().impl())>;
    using node_t   = typename btree_t::node_t;
    using T        = typename btree_t::value_t;
    using key_t    = typename btree_t::key_t;
    using key_fn_t = typename btree_t::key_fn_t;
    using count_t  = immer::detail::bts::count_t;
    using node_ptr = immer::persist::detail::node_ptr<node_t>;

    using nodes_set_t = immer::set<node_id>;

public:
    explicit container_loader(Pool pool)
        : pool_{std::move(pool)}
    {
    }

    explicit container_loader(Pool pool, TransformF transform)
        : pool_{std::move(pool)}
        , transform_{std::move(transform)}
    {
    }

    Container load(node_id root_id)
    {
        if (auto* p = loaded_.find(root_id)) {
            return *p;
        }

        validate_bits_params();

        const auto depth = get_node_depth(root_id, {});
        auto root        = load_node(root_id, depth, {});
        const auto size  = get_node_size(root_id, {});
        if (size > btree_t::max_size()) {
            throw tree_corrupted_exception{root_id, "too many elements"};
        }

        auto impl = btree_t{std::move(root).release(),
                            static_cast<immer::detail::bts::size_t>(size),
                            depth};
        if (!impl.check_tree()) {
            throw tree_corrupted_exception{root_id,
                                           "the tree invariants do not hold"};
        }

        auto result = Container{std::move(impl)};
        loaded_     = std::move(loaded_).set(root_id, result);
        return result;
    }

private:
    node_ptr load_node(node_id id, count_t level, nodes_set_t loading_nodes)
    {
        if (level == 0u) {
            if (!pool_.leaves.count(id)) {
                throw invalid_node_id{id};
            }
            return load_leaf(id);
        }
        if (!pool_.inners.count(id)) {
            throw invalid_node_id{id};
        }
        return load_inner(id, level, std::move(loading_nodes));
    }

    node_ptr load_leaf(node_id id)
    {
        if (auto* p = leaves_.find(id)) {
            return *p;
        }

        auto* node_info = pool_.leaves.find(id);
        if (!node_info) {
            throw invalid_node_id{id};
        }

        const auto n         = node_info->data.size();
        constexpr auto max_n = immer::detail::bts::branches<btree_t::bits_leaf>;
        if (n > max_n) {
            throw invalid_children_count{id};
        }

        auto* p    = node_t::make_leaf_n(static_cast<count_t>(n));
        auto* dst  = p->values();
        auto built = std::size_t{};
        IMMER_TRY {
            for (; built < n; ++built) {
                new (dst + built) T(transform_(node_info->data[built]));
            }
        }
        IMMER_CATCH (...) {
            immer::detail::destroy_n(dst, built);
            node_t::deallocate_leaf(p);
            IMMER_RETHROW;
        }

        auto leaf =
            node_ptr{p, [](auto* ptr) { node_t::delete_deep(ptr, 0u); }};
        leaves_ = std::move(leaves_).set(id, leaf);
        return leaf;
    }

    node_ptr load_inner(node_id id, count_t level, nodes_set_t loading_nodes)
    {
        if (loading_nodes.count(id)) {
            throw pool_has_cycles{id};
        }

        if (auto* p = inners_.find(id)) {
            return *p;
        }

        auto* node_info = pool_.inners.find(id);
        if (!node_info) {
            throw invalid_node_id{id};
        }

        const auto n         = node_info->children.size();
        constexpr auto max_n = immer::detail::bts::branches<btree_t::bits>;
        if (n < 1u || n > max_n) {
            throw invalid_children_count{id};
        }

        loading_nodes = std::move(loading_nodes).insert(id);

        auto children = std::vector<node_ptr>{};
        children.reserve(n);
        for (const auto& child_id : node_info->children) {
            const auto child_depth = get_node_depth(child_id, loading_nodes);
            if (child_depth != level - 1u) {
                throw same_depth_children_exception{
                    id, level - 1u, child_id, child_depth};
            }
            if (get_node_size(child_id, {}) == 0u) {
                throw invalid_children_count{child_id};
            }
            children.push_back(load_node(child_id, level - 1u, loading_nodes));
        }

        // separator keys are rederived from the children; a total
        // size beyond the augmentation type is rejected via the root
        auto* p    = node_t::make_inner_n(static_cast<count_t>(n));
        auto* keys = p->keys();
        auto built = std::size_t{};
        IMMER_TRY {
            for (; built + 1u < n; ++built) {
                new (keys + built) key_t(key_fn_t{}(
                    first_value(children[built + 1u].get(), level - 1u)));
            }
        }
        IMMER_CATCH (...) {
            immer::detail::destroy_n(keys, built);
            node_t::deallocate_inner(p);
            IMMER_RETHROW;
        }

        {
            auto running = std::size_t{};
            for (auto i = std::size_t{}; i < n; ++i) {
                p->children()[i] = children[i].get()->inc();
                running += get_node_size(node_info->children[i], {});
                p->sizes()[i] =
                    static_cast<immer::detail::bts::local_size_t>(running);
            }
        }

        auto inner = node_ptr{
            p, [level](auto* ptr) { node_t::delete_deep(ptr, level); }};
        inners_ = std::move(inners_).set(id, inner);
        return inner;
    }

    const T& first_value(node_t* node, count_t level)
    {
        for (; level > 0u; --level) {
            node = node->children()[0];
        }
        // a leaf reachable from an inner node can not be empty, as
        // guaranteed by the checks in load_inner
        assert(node->count() > 0u);
        return node->values()[0];
    }

    count_t get_node_depth(node_id id, nodes_set_t loading_nodes)
    {
        if (auto* p = depths_.find(id)) {
            return *p;
        }
        auto depth = [&]() -> count_t {
            auto* p = pool_.inners.find(id);
            if (pool_.leaves.count(id)) {
                // every node gets here before it is loaded; picking
                // one of the two would silently load some other tree
                if (p) {
                    throw ambiguous_node_id{id};
                }
                return 0u;
            }
            if (p) {
                if (loading_nodes.count(id)) {
                    throw pool_has_cycles{id};
                }
                if (p->children.empty()) {
                    throw invalid_children_count{id};
                }
                const auto above = loading_nodes.size();
                check_depth(id, above + 1u);
                const auto depth =
                    1u + get_node_depth(p->children.front(),
                                        std::move(loading_nodes).insert(id));
                // the levels below may have been counted by an earlier
                // load, without ever going through them from here
                check_depth(id, above + depth);
                return depth;
            }
            throw invalid_node_id{id};
        }();
        depths_ = std::move(depths_).set(id, depth);
        return depth;
    }

    std::size_t get_node_size(node_id id, nodes_set_t loading_nodes)
    {
        if (auto* p = sizes_.find(id)) {
            return *p;
        }
        auto size = [&] {
            if (auto* p = pool_.leaves.find(id)) {
                return p->data.size();
            }
            if (auto* p = pool_.inners.find(id)) {
                if (loading_nodes.count(id)) {
                    throw pool_has_cycles{id};
                }
                check_depth(id, loading_nodes.size() + 1u);
                loading_nodes = std::move(loading_nodes).insert(id);
                auto result   = std::size_t{};
                for (const auto& child_id : p->children) {
                    result += get_node_size(child_id, loading_nodes);
                }
                return result;
            }
            throw invalid_node_id{id};
        }();
        sizes_ = std::move(sizes_).set(id, size);
        return size;
    }

    // `length` is the number of inner nodes known to be on a path
    // that goes through the inner node `id`.  A valid tree has a
    // bounded number of levels, so a longer path can only belong to a
    // corrupted pool, and following it to its end could exhaust the
    // stack.
    void check_depth(node_id id, std::size_t length) const
    {
        constexpr auto max_depth =
            immer::detail::bts::max_depth<btree_t::bits, std::size_t>;
        if (length > max_depth) {
            throw tree_too_deep_exception{id, max_depth};
        }
    }

    void validate_bits_params() const
    {
        auto good = pool_.bits == btree_t::bits &&
                    pool_.bits_leaf == btree_t::bits_leaf;
        if (!good) {
            throw incompatible_bits_parameters{
                btree_t::bits, btree_t::bits_leaf, pool_.bits, pool_.bits_leaf};
        }
    }

private:
    const Pool pool_{};
    const TransformF transform_{};
    immer::map<node_id, node_ptr> leaves_;
    immer::map<node_id, node_ptr> inners_;
    immer::map<node_id, count_t> depths_;
    immer::map<node_id, std::size_t> sizes_;
    immer::map<node_id, Container> loaded_;
};

template <class Container>
container_loader(container_input_pool<Container> pool)
    -> container_loader<Container>;

} // namespace immer::persist::bts
