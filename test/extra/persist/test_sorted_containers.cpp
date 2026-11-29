//
// immer: immutable data structures for C++
// Copyright (C) 2016, 2017, 2018 Juan Pedro Bolivar Puente
//
// This software is distributed under the Boost Software License, Version 1.0.
// See accompanying file LICENSE or copy at http://boost.org/LICENSE_1_0.txt
//

#include <cstdint>

#include <immer/extra/persist/detail/bts/input.hpp>
#include <immer/extra/persist/detail/bts/output.hpp>
#include <immer/extra/persist/detail/bts/traits.hpp>

#include <immer/extra/cereal/immer_sorted_map.hpp>
#include <immer/extra/cereal/immer_sorted_set.hpp>
#include <immer/extra/persist/transform.hpp>

#include <immer/sorted_map.hpp>
#include <immer/sorted_map_transient.hpp>
#include <immer/sorted_set.hpp>
#include <immer/sorted_set_transient.hpp>
#include <immer/sorted_table.hpp>
#include <immer/sorted_table_transient.hpp>

#include <immer/map.hpp>
#include <immer/vector.hpp>

#include "utils.hpp"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

namespace {

using namespace test;
using json_t = nlohmann::json;

auto gen_sorted_map(int count)
{
    auto t = immer::sorted_map<int, std::string>{}.transient();
    for (auto i = 0; i < count; ++i) {
        t.set(i * 2, fmt::format("_{}_", i));
    }
    return std::move(t).persistent();
}

struct item
{
    int id{};
    std::string name{};

    friend bool operator==(const item& a, const item& b)
    {
        return a.id == b.id && a.name == b.name;
    }

    template <class Archive>
    void serialize(Archive& ar)
    {
        ar(CEREAL_NVP(id), CEREAL_NVP(name));
    }
};

} // namespace

TEST_CASE("Save and load a sorted map")
{
    using Container = immer::sorted_map<int, std::string>;

    const auto value          = gen_sorted_map(300);
    const auto [pool, val_id] = immer::persist::bts::add_to_pool(value, {});
    const auto pool_str       = to_json(pool);

    const auto loaded_pool =
        from_json<immer::persist::bts::container_input_pool<Container>>(
            pool_str);
    auto loader = immer::persist::bts::container_loader{loaded_pool};

    const auto loaded = loader.load(val_id);
    REQUIRE(loaded == value);
    REQUIRE(loaded.impl().check_tree());

    // loading the same id again gives the same container cheaply
    const auto loaded_2 = loader.load(val_id);
    REQUIRE(loaded_2.identity() == loaded.identity());
}

TEST_CASE("Save and load an empty and a tiny sorted set")
{
    using Container = immer::sorted_set<std::string>;

    const auto empty = Container{};
    const auto tiny  = Container{"only"};

    auto pool     = immer::persist::bts::container_output_pool<Container>{};
    auto empty_id = immer::persist::node_id{};
    auto tiny_id  = immer::persist::node_id{};
    std::tie(pool, empty_id) = add_to_pool(empty, std::move(pool));
    std::tie(pool, tiny_id)  = add_to_pool(tiny, std::move(pool));
    const auto pool_str      = to_json(pool);

    const auto loaded_pool =
        from_json<immer::persist::bts::container_input_pool<Container>>(
            pool_str);
    auto loader = immer::persist::bts::container_loader{loaded_pool};

    REQUIRE(loader.load(empty_id) == empty);
    REQUIRE(loader.load(tiny_id) == tiny);
}

TEST_CASE("Derived sorted maps share nodes in the pool")
{
    const auto value   = gen_sorted_map(300);
    const auto derived = value.set(100, "changed");

    auto pool = immer::persist::bts::container_output_pool<
        std::decay_t<decltype(value)>>{};
    auto value_id              = immer::persist::node_id{};
    auto derived_id            = immer::persist::node_id{};
    std::tie(pool, value_id)   = add_to_pool(value, std::move(pool));
    std::tie(pool, derived_id) = add_to_pool(derived, std::move(pool));
    REQUIRE(value_id != derived_id);

    // most nodes are shared: the second container adds only one path
    const auto standalone_count = [&] {
        auto p = immer::persist::bts::container_output_pool<
            std::decay_t<decltype(value)>>{};
        std::tie(p, std::ignore) = add_to_pool(value, std::move(p));
        return p.leaves.size() + p.inners.size();
    }();
    const auto shared_count = pool.leaves.size() + pool.inners.size();
    REQUIRE(shared_count < 2 * standalone_count);
    REQUIRE(shared_count <= standalone_count + 4);

    // loading both preserves the structural sharing
    const auto loaded_pool = immer::persist::bts::to_input_pool(pool);
    auto loader            = immer::persist::bts::container_loader{loaded_pool};
    const auto loaded_value   = loader.load(value_id);
    const auto loaded_derived = loader.load(derived_id);
    REQUIRE(loaded_value == value);
    REQUIRE(loaded_derived == derived);
    REQUIRE(loaded_value.impl().root != loaded_derived.impl().root);
}

TEST_CASE("Save and load a sorted table")
{
    using Container = immer::sorted_table<item>;

    auto t = Container{}.transient();
    for (auto i = 0; i < 200; ++i) {
        t.insert(item{i, fmt::format("n{}", i)});
    }
    const auto value = std::move(t).persistent();

    const auto [pool, val_id] = immer::persist::bts::add_to_pool(value, {});
    const auto pool_str       = to_json(pool);

    const auto loaded_pool =
        from_json<immer::persist::bts::container_input_pool<Container>>(
            pool_str);
    auto loader       = immer::persist::bts::container_loader{loaded_pool};
    const auto loaded = loader.load(val_id);
    REQUIRE(loaded == value);
}

TEST_CASE("A corrupted sorted pool can not produce a broken container")
{
    using Container = immer::sorted_set<int>;

    auto s = Container{}.transient();
    for (auto i = 0; i < 500; ++i) {
        s.insert(i);
    }
    const auto value      = std::move(s).persistent();
    const auto [pool, id] = immer::persist::bts::add_to_pool(value, {});
    const auto pool_json  = json_t::parse(to_json(pool));

    // a lambda can not capture a structured binding before C++20
    const auto val_id        = id;
    const auto expect_broken = [&](json_t broken) {
        const auto loaded_pool =
            from_json<immer::persist::bts::container_input_pool<Container>>(
                broken.dump());
        auto loader = immer::persist::bts::container_loader{loaded_pool};
        REQUIRE_THROWS_AS(loader.load(val_id), immer::persist::pool_exception);
    };

    SECTION("disordered values are caught by the tree checker")
    {
        auto broken    = pool_json;
        auto& leaves   = broken["value0"]["leaves"];
        auto& one_leaf = leaves[0][1];
        REQUIRE(one_leaf.size() >= 2);
        std::swap(one_leaf[0], one_leaf[1]);
        expect_broken(broken);
    }

    SECTION("unknown children ids")
    {
        auto broken                 = pool_json;
        auto& inners                = broken["value0"]["inners"];
        inners[0][1]["children"][0] = 9999;
        expect_broken(broken);
    }

    SECTION("empty leaves below an inner node")
    {
        auto broken  = pool_json;
        auto& leaves = broken["value0"]["leaves"];
        leaves[0][1] = json_t::array();
        expect_broken(broken);
    }

    SECTION("a cycle of inner nodes")
    {
        auto broken  = pool_json;
        auto& inners = broken["value0"]["inners"];
        // point the first inner at itself
        inners[0][1]["children"][0] = inners[0][0];
        expect_broken(broken);
    }

    SECTION("wrong bits parameters")
    {
        auto broken           = pool_json;
        broken["value0"]["B"] = 3;
        expect_broken(broken);
    }
}

namespace {

// builds pools by hand, for trees narrow enough to draw them
struct handmade_pool
{
    using container_t = immer::
        sorted_set<int, std::less<int>, immer::default_memory_policy, 2u, 2u>;
    using pool_t = immer::persist::bts::container_input_pool<container_t>;

    pool_t pool{.bits = 2u, .bits_leaf = 2u, .leaves = {}, .inners = {}};
    std::size_t next_id{};

    immer::persist::node_id leaf(immer::array<int> values)
    {
        const auto id = immer::persist::node_id{next_id++};
        pool.leaves   = std::move(pool.leaves).set(id, {std::move(values)});
        return id;
    }

    immer::persist::node_id inner(immer::vector<immer::persist::node_id> nodes)
    {
        const auto id = immer::persist::node_id{next_id++};
        pool.inners   = std::move(pool.inners).set(id, {std::move(nodes)});
        return id;
    }

    container_t load(immer::persist::node_id root) const
    {
        return immer::persist::bts::container_loader<container_t>{pool}.load(
            root);
    }
};

} // namespace

TEST_CASE("Sorted pools can be made by hand")
{
    auto p          = handmade_pool{};
    const auto root = p.inner({p.leaf({1, 2}), p.leaf({3, 4, 5})});
    CHECK(p.load(root) == handmade_pool::container_t{1, 2, 3, 4, 5});
}

TEST_CASE("A sorted pool with a node of two kinds is rejected")
{
    auto p           = handmade_pool{};
    const auto left  = p.leaf({1, 2});
    const auto right = p.leaf({3, 4, 5});
    const auto root  = p.inner({left, right});

    SECTION("an inner node that is also a leaf")
    {
        // read as a leaf, this would be a valid tree, just another one
        p.pool.leaves =
            std::move(p.pool.leaves).set(root, {immer::array<int>{7, 8, 9}});
        REQUIRE_THROWS_AS(p.load(root), immer::persist::pool_exception);
    }

    SECTION("a leaf that is also an inner node")
    {
        p.pool.inners = std::move(p.pool.inners).set(right, {{left}});
        REQUIRE_THROWS_AS(p.load(root), immer::persist::pool_exception);
    }
}

TEST_CASE("A sorted pool reaching a node through many paths is rejected")
{
    // every level multiplies the number of paths to the leaf by four,
    // up to 2^64 of them: a pool of 32 nodes describes more values
    // than can be counted, let alone visited
    auto p    = handmade_pool{};
    auto node = p.leaf({1, 2, 3, 4});
    for (auto i = 0; i < 31; ++i) {
        node = p.inner({node, node, node, node});
    }
    REQUIRE_THROWS_AS(p.load(node), immer::persist::pool_exception);
}

TEST_CASE("A sorted pool deeper than any valid tree is rejected")
{
    // deep enough to exhaust the stack, if it was followed all the way
    constexpr auto too_deep = 200000;

    SECTION("below the first child")
    {
        auto p    = handmade_pool{};
        auto node = p.leaf({1, 2});
        for (auto i = 0; i < too_deep; ++i) {
            node = p.inner({node});
        }
        REQUIRE_THROWS_AS(p.load(node), immer::persist::pool_exception);
    }

    SECTION("a level at a time")
    {
        // every load finds the depth of the levels below already known
        auto p     = handmade_pool{};
        auto node  = p.leaf({1, 2});
        auto nodes = std::vector<immer::persist::node_id>{};
        for (auto i = 0; i < too_deep; ++i) {
            node = p.inner({node});
            nodes.push_back(node);
        }
        auto loader =
            immer::persist::bts::container_loader<handmade_pool::container_t>{
                p.pool};
        for (auto i = 0; i < too_deep; i += 10) {
            REQUIRE_THROWS_AS(loader.load(nodes[i]),
                              immer::persist::pool_exception);
        }
    }

    SECTION("below any other child")
    {
        auto p    = handmade_pool{};
        auto node = p.leaf({5, 6});
        for (auto i = 0; i < too_deep; ++i) {
            node = p.inner({node});
        }
        // the first children give the tree a depth of two
        const auto left  = p.inner({p.leaf({1, 2})});
        const auto right = p.inner({p.leaf({3, 4}), node});
        const auto root  = p.inner({left, right});
        REQUIRE_THROWS_AS(p.load(root), immer::persist::pool_exception);
    }
}

TEST_CASE("Transforming a sorted map preserves the tree when the keys are "
          "untouched")
{
    using Container = immer::sorted_map<int, std::string>;

    const auto value          = gen_sorted_map(300);
    const auto [pool, val_id] = immer::persist::bts::add_to_pool(value, {});
    const auto loaded_pool    = immer::persist::bts::to_input_pool(pool);

    const auto xform = [](std::pair<int, std::string> p) {
        return std::make_pair(p.first, p.second + "!");
    };
    auto loader = immer::persist::bts::container_loader<
        Container,
        immer::persist::bts::container_input_pool<Container>,
        decltype(xform)>{loaded_pool, xform};

    const auto loaded = loader.load(val_id);
    REQUIRE(loaded.size() == value.size());
    REQUIRE(loaded.at(0) == "_0_!");
    REQUIRE(loaded.at(598) == "_299_!");
    REQUIRE(loaded.impl().check_tree());
}

TEST_CASE("An order-breaking transformation is rejected")
{
    using Container = immer::sorted_map<int, std::string>;

    const auto value          = gen_sorted_map(300);
    const auto [pool, val_id] = immer::persist::bts::add_to_pool(value, {});
    const auto loaded_pool    = immer::persist::bts::to_input_pool(pool);

    const auto xform = [](std::pair<int, std::string> p) {
        return std::make_pair(-p.first, p.second);
    };
    auto loader = immer::persist::bts::container_loader<
        Container,
        immer::persist::bts::container_input_pool<Container>,
        decltype(xform)>{loaded_pool, xform};

    REQUIRE_THROWS_AS(loader.load(val_id),
                      immer::persist::bts::tree_corrupted_exception);
}

namespace {

template <class Container>
struct direct_container_policy : immer::persist::value0_serialize_t
{
    template <class T>
    auto get_pool_types(const T&) const
    {
        return boost::hana::tuple_t<Container>;
    }
};

} // namespace

TEST_CASE("Transforming a sorted map into values of another size")
{
    // include:start-sorted-transformation-types
    using old_map_t = immer::sorted_map<std::string, int>;
    using new_map_t = immer::sorted_map<std::string,
                                        std::string,
                                        std::less<std::string>,
                                        immer::default_memory_policy,
                                        old_map_t::bits,
                                        old_map_t::bits_leaf>;
    // include:end-sorted-transformation-types

    // on its own, a map of bigger entries would pick narrower leaves
    using default_map_t = immer::sorted_map<std::string, std::string>;
    static_assert(default_map_t::bits_leaf != old_map_t::bits_leaf, "");

    auto value = old_map_t{};
    for (auto i = 0; i < 100; ++i) {
        value = std::move(value).set(fmt::format("{:03}", i), i);
    }
    const auto pools = immer::persist::get_output_pools(
        value, direct_container_policy<old_map_t>{});

    SECTION("with the parameters of the original")
    {
        // include:start-sorted-transformation
        const auto conversion_map = hana::make_map(hana::make_pair(
            hana::type_c<old_map_t>,
            hana::overload(
                [](const std::pair<std::string, int>& item) {
                    return std::make_pair(item.first,
                                          fmt::format("_{}_", item.second));
                },
                [](immer::persist::target_container_type_request) {
                    return new_map_t{};
                })));

        auto transformed_pools =
            immer::persist::transform_output_pool(pools, conversion_map);
        const auto new_value =
            immer::persist::convert_container(pools, transformed_pools, value);
        // include:end-sorted-transformation

        REQUIRE(new_value.impl().check_tree());
        REQUIRE(new_value.size() == 100);
        REQUIRE(new_value.at("042") == "_42_");
    }

    SECTION("with the parameters derived for the new values")
    {
        const auto conversion_map = hana::make_map(hana::make_pair(
            hana::type_c<old_map_t>,
            hana::overload(
                [](const std::pair<std::string, int>& item) {
                    return std::make_pair(item.first,
                                          fmt::format("_{}_", item.second));
                },
                [](immer::persist::target_container_type_request) {
                    return default_map_t{};
                })));

        auto transformed_pools =
            immer::persist::transform_output_pool(pools, conversion_map);
        REQUIRE_THROWS_AS(
            immer::persist::convert_container(pools, transformed_pools, value),
            immer::persist::bts::incompatible_bits_parameters);
    }
}

namespace {

// the sorted containers are persistable through the automatic pool
// machinery, like the hash-based ones
struct doc
{
    BOOST_HANA_DEFINE_STRUCT(doc,
                             (immer::sorted_map<int, std::string>, keyed),
                             (immer::sorted_set<int>, marks),
                             (immer::vector<std::string>, log),
                             (immer::map<int, int>, meta));

    friend bool operator==(const doc& a, const doc& b)
    {
        return a.keyed == b.keyed && a.marks == b.marks && a.log == b.log &&
               a.meta == b.meta;
    }

    template <class Archive>
    void serialize(Archive& ar)
    {
        ar(CEREAL_NVP(keyed),
           CEREAL_NVP(marks),
           CEREAL_NVP(log),
           CEREAL_NVP(meta));
    }
};

} // namespace

TEST_CASE("Sorted containers work with the automatic pools")
{
    const auto value = doc{
        gen_sorted_map(100),
        [] {
            auto s = immer::sorted_set<int>{}.transient();
            for (auto i = 0; i < 100; ++i) {
                s.insert(i * 3);
            }
            return std::move(s).persistent();
        }(),
        immer::vector<std::string>{"one", "two"},
        immer::map<int, int>{{1, 10}, {2, 20}},
    };

    const auto pool_types =
        immer::persist::detail::get_named_pools_for_hana_type<doc>();
    const auto str    = to_json_with_auto_pool(value, pool_types);
    const auto loaded = from_json_with_auto_pool<doc>(str, pool_types);
    REQUIRE(loaded.keyed == value.keyed);
    REQUIRE(loaded.marks == value.marks);
    REQUIRE(loaded.log == value.log);
    REQUIRE(loaded.meta == value.meta);
    REQUIRE(loaded == value);
}

namespace {

// sorted containers as the values of other containers
struct nesting_doc
{
    BOOST_HANA_DEFINE_STRUCT(
        nesting_doc,
        (immer::vector<immer::sorted_map<int, std::string>>, history),
        (immer::map<int, immer::sorted_set<int>>, marks));

    friend bool operator==(const nesting_doc& a, const nesting_doc& b)
    {
        return a.history == b.history && a.marks == b.marks;
    }

    template <class Archive>
    void serialize(Archive& ar)
    {
        ar(CEREAL_NVP(history), CEREAL_NVP(marks));
    }
};

} // namespace

TEST_CASE("Sorted containers can be nested in other containers")
{
    auto value = nesting_doc{};
    auto keyed = immer::sorted_map<int, std::string>{};
    auto marks = immer::sorted_set<int>{};
    for (auto i = 0; i < 50; ++i) {
        keyed         = keyed.set(i, fmt::format("_{}_", i));
        marks         = marks.insert(i * 3);
        value.history = value.history.push_back(keyed);
        value.marks   = value.marks.set(i, marks);
    }

    const auto pool_types =
        immer::persist::detail::get_named_pools_for_hana_type<nesting_doc>();
    const auto str    = to_json_with_auto_pool(value, pool_types);
    const auto loaded = from_json_with_auto_pool<nesting_doc>(str, pool_types);
    REQUIRE(loaded == value);
}
