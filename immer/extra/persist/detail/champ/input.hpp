#pragma once

#include <immer/extra/persist/detail/champ/pool.hpp>
#include <immer/extra/persist/detail/node_ptr.hpp>
#include <immer/extra/persist/errors.hpp>

#include <immer/flex_vector.hpp>

#include <boost/hana/functional/id.hpp>
#include <boost/range/adaptor/indexed.hpp>

namespace immer::persist::champ {

class children_count_corrupted_exception : public pool_exception
{
public:
    children_count_corrupted_exception(node_id id,
                                       std::uint64_t nodemap,
                                       std::size_t expected_count,
                                       std::size_t real_count)
        : pool_exception{fmt::format(
              "Loaded container is corrupted. Inner "
              "node ID {} has nodemap {} which means it should have {} "
              "children but it has {}",
              id,
              nodemap,
              expected_count,
              real_count)}
    {
    }
};

class child_node_too_small_exception : public pool_exception
{
public:
    explicit child_node_too_small_exception(node_id id)
        : pool_exception{fmt::format(
              "Loaded container is corrupted. Child node ID {} has fewer than "
              "2 values and no children",
              id)}
    {
    }
};

class nodemap_datamap_overlap_exception : public pool_exception
{
public:
    nodemap_datamap_overlap_exception(node_id id,
                                      std::uint64_t nodemap,
                                      std::uint64_t datamap)
        : pool_exception{fmt::format(
              "Loaded container is corrupted. Inner node ID {} has nodemap {} "
              "and datamap {}, which have a common bit",
              id,
              nodemap,
              datamap)}
    {
    }
};

class data_count_corrupted_exception : public pool_exception
{
public:
    data_count_corrupted_exception(node_id id,
                                   std::uint64_t datamap,
                                   std::size_t expected_count,
                                   std::size_t real_count)
        : pool_exception{fmt::format(
              "Loaded container is corrupted. Inner "
              "node ID {} has datamap {} which means it should contain {} "
              "values but it has {}",
              id,
              datamap,
              expected_count,
              real_count)}
    {
    }
};

class invalid_node_depth_exception : public pool_exception
{
public:
    invalid_node_depth_exception(node_id id,
                                 std::size_t depth,
                                 std::size_t max_depth)
        : pool_exception{fmt::format(
              "Loaded container is corrupted. Node ID {} is placed at depth {} "
              "which is invalid for its kind (a collision node is only valid "
              "at depth {}, an inner node only above it)",
              id,
              depth,
              max_depth)}
    {
    }
};

template <class T,
          typename Hash,
          typename Equal,
          typename MemoryPolicy,
          immer::detail::hamts::bits_t B,
          typename NodesLoad  = nodes_load<T, B>,
          typename TransformF = boost::hana::id_t>
class nodes_loader
{
public:
    using champ_t =
        immer::detail::hamts::champ<T, Hash, Equal, MemoryPolicy, B>;
    using node_t   = typename champ_t::node_t;
    using node_ptr = immer::persist::detail::node_ptr<node_t>;

    static constexpr auto max_depth =
        immer::detail::hamts::max_depth<typename node_t::hash_t, B>;

    using values_t = immer::flex_vector<immer::array<T>>;

    explicit nodes_loader(NodesLoad pool)
        : pool_{std::move(pool)}
    {
    }

    explicit nodes_loader(NodesLoad pool, TransformF transform)
        : pool_{std::move(pool)}
        , transform_{std::move(transform)}
    {
    }

    std::pair<node_ptr, values_t>
    load_collision(node_id id, immer::detail::hamts::count_t depth)
    {
        if (depth != max_depth) {
            throw invalid_node_depth_exception{id, depth, max_depth};
        }

        if (auto* p = collisions_.find(id)) {
            return *p;
        }

        if (id.value >= pool_.size()) {
            throw invalid_node_id{id};
        }

        const auto& node_info = pool_[id.value];
        const auto values     = get_values(node_info.values.data);

        const auto n = values.size();
        auto* raw    = node_t::make_collision_n(n);
        // The deleter of node_ptr destroys n values, so node_ptr takes the
        // node only after all n values are copied.
        try {
            immer::detail::uninitialized_copy(
                values.begin(), values.end(), raw->collisions());
        } catch (...) {
            node_t::deallocate_collision(raw, n);
            throw;
        }
        auto node =
            node_ptr{raw, [](auto* ptr) { node_t::delete_collision(ptr); }};
        auto result = std::make_pair(std::move(node), values_t{values});
        collisions_ = std::move(collisions_).set(id, result);
        return result;
    }

    std::pair<node_ptr, values_t>
    load_inner(node_id id, immer::detail::hamts::count_t depth)
    {
        if (depth >= max_depth) {
            throw invalid_node_depth_exception{id, depth, max_depth};
        }

        if (auto* p = inners_.find(id)) {
            // The cached subtree was validated at the depth of the first
            // reference. Reaching the same node at another depth would put
            // its nodes at the wrong level.
            if (*inner_depths_.find(id) != depth) {
                throw invalid_node_depth_exception{id, depth, max_depth};
            }
            return *p;
        }

        if (id.value >= pool_.size()) {
            throw invalid_node_id{id};
        }

        const auto& node_info = pool_[id.value];

        if (node_info.collisions) {
            throw invalid_node_depth_exception{id, depth, max_depth};
        }

        const auto children_count = node_info.children.size();
        const auto values_count   = node_info.values.data.size();

        // Loading validation
        {
            const auto expected_count =
                immer::detail::hamts::popcount(node_info.nodemap);
            if (expected_count != children_count) {
                throw children_count_corrupted_exception{
                    id, node_info.nodemap, expected_count, children_count};
            }
        }

        {
            const auto expected_count =
                immer::detail::hamts::popcount(node_info.datamap);
            if (expected_count != values_count) {
                throw data_count_corrupted_exception{
                    id, node_info.datamap, expected_count, values_count};
            }
        }

        // immer never puts a value and a child at the same index.
        if (node_info.nodemap & node_info.datamap) {
            throw nodemap_datamap_overlap_exception{
                id, node_info.nodemap, node_info.datamap};
        }

        const auto node_values = get_values(node_info.values.data);

        auto values = values_t{};

        // Load children
        const auto children = [&values, &node_info, depth, this] {
            auto [children_ptrs, children_values] =
                load_children(node_info.children, depth + 1);

            if (!children_values.empty()) {
                values = std::move(values) + children_values;
            }

            /**
             * NOTE: Be careful with release_full and exceptions, nodes will not
             * be freed automatically.
             */
            auto result = immer::vector<detail::ptr_with_deleter<node_t>>{};
            for (auto& child : children_ptrs) {
                result = std::move(result).push_back(
                    std::move(child).release_full());
            }
            return result;
        }();
        const auto delete_children = [children]() {
            for (const auto& ptr : children) {
                ptr.dec();
            }
        };

        auto* raw = node_t::make_inner_n(children_count, values_count);
        raw->impl.d.data.inner.nodemap = node_info.nodemap;
        raw->impl.d.data.inner.datamap = node_info.datamap;

        // Values. The deleter of node_ptr destroys the values, so node_ptr
        // takes the node only after all values are copied.
        if (values_count) {
            try {
                immer::detail::uninitialized_copy(
                    node_values.begin(), node_values.end(), raw->values());
            } catch (...) {
                node_t::deallocate_inner(raw, children_count, values_count);
                delete_children();
                throw;
            }
        }
        auto inner = node_ptr{raw, [delete_children](auto* ptr) {
                                  node_t::delete_inner(ptr);
                                  delete_children();
                              }};
        if (values_count) {
            values = std::move(values).push_back(node_values);
        }

        // Set children
        for (const auto& [index, child_ptr] :
             boost::adaptors::index(children)) {
            inner.get()->children()[index] = child_ptr.ptr;
        }

        inners_ = std::move(inners_).set(id, std::make_pair(inner, values));
        inner_depths_ = std::move(inner_depths_).set(id, depth);
        return {std::move(inner), std::move(values)};
    }

    std::pair<node_ptr, values_t>
    load_some_node(node_id id, immer::detail::hamts::count_t depth)
    {
        if (id.value >= pool_.size()) {
            throw invalid_node_id{id};
        }

        // A child node holds at least 2 values or 1 child: immer never makes
        // a smaller child, and erase() relies on it. On a collision node with
        // 1 value, erase() reads past the end of the node. The loader does not
        // load the children of a collision node.
        const auto& info = pool_[id.value];
        if (info.values.data.size() < 2 &&
            (info.collisions || info.children.empty())) {
            throw child_node_too_small_exception{id};
        }

        if (pool_[id.value].collisions) {
            return load_collision(id, depth);
        } else {
            return load_inner(id, depth);
        }
    }

    std::pair<std::vector<node_ptr>, values_t>
    load_children(const immer::vector<node_id>& children_ids,
                  immer::detail::hamts::count_t depth)
    {
        auto children = std::vector<node_ptr>{};
        auto values   = values_t{};
        for (const auto& child_node_id : children_ids) {
            auto [child, child_values] = load_some_node(child_node_id, depth);
            if (!child) {
                throw pool_exception{
                    fmt::format("Failed to load node ID {}", child_node_id)};
            }

            if (!child_values.empty()) {
                values = std::move(values) + child_values;
            }

            children.push_back(std::move(child));
        }
        return {std::move(children), std::move(values)};
    }

private:
    template <class Array>
    immer::array<T> get_values(const Array& array) const
    {
        if constexpr (std::is_same_v<TransformF, boost::hana::id_t>) {
            return array;
        } else {
            auto transformed_values = std::vector<T>{};
            for (const auto& item : array) {
                transformed_values.push_back(transform_(item));
            }
            return immer::array<T>{transformed_values.begin(),
                                   transformed_values.end()};
        }
    }

private:
    const NodesLoad pool_{};
    const TransformF transform_{};
    immer::map<node_id, std::pair<node_ptr, values_t>> collisions_;
    immer::map<node_id, std::pair<node_ptr, values_t>> inners_;
    immer::map<node_id, immer::detail::hamts::count_t> inner_depths_;
};

} // namespace immer::persist::champ
