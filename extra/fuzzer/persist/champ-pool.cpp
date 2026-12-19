//
// immer: immutable data structures for C++
// Copyright (C) 2016, 2017, 2018 Juan Pedro Bolivar Puente
//
// This software is distributed under the Boost Software License, Version 1.0.
// See accompanying file LICENSE or copy at http://boost.org/LICENSE_1_0.txt
//

// Loads set pools that the input builds, not pools that immer saved. Each set
// that the loader accepts must work like a set that insert() builds.

#include <fuzzer/fuzzer_input.hpp>

#include <immer/extra/persist/detail/champ/champ.hpp>
#include <immer/set.hpp>

#include <algorithm>
#include <bitset>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using immer::persist::node_id;
namespace champ = immer::persist::champ;

struct copy_error
{};

// The hash is the field hash, so the input sets the place of each value in
// the tree. A long string owns heap memory, so the sanitizer sees a value
// that is destroyed twice. The copy throws when copies_left drops to 0.
struct value_t
{
    static inline int copies_left = 0;

    std::size_t hash;
    std::string data;

    value_t(std::size_t hash_, int tag)
        : hash{hash_}
        , data{std::string(32, 'x') + std::to_string(tag)}
    {
    }

    value_t(const value_t& other)
        : hash{other.hash}
        , data{other.data}
    {
        if (copies_left > 0 && --copies_left == 0) {
            throw copy_error{};
        }
    }

    value_t& operator=(const value_t&) = default;

    friend bool operator==(const value_t& a, const value_t& b)
    {
        return a.hash == b.hash && a.data == b.data;
    }
};

struct value_hash
{
    std::size_t operator()(const value_t& x) const { return x.hash; }
};

constexpr auto B = immer::detail::hamts::bits_t{5};
using set_t      = immer::
    set<value_t, value_hash, std::equal_to<>, immer::default_memory_policy, B>;
using pool_t   = champ::container_input_pool<set_t>;
using node_t   = typename decltype(pool_t{}.nodes)::value_type;
using bitmap_t = typename node_t::bitmap_t;

constexpr auto max_depth =
    immer::detail::hamts::max_depth<std::size_t, B, unsigned>;
constexpr auto branches = 1u << B;

void require(bool ok)
{
    if (!ok) {
        throw std::logic_error{"a loaded set does not work"};
    }
}

struct pool_builder
{
    // After this many nodes, each new child is a node that exists.
    static constexpr std::size_t max_nodes = 64;

    fuzzer_input& in;
    immer::vector<node_t> nodes;
    int next_tag = 0;
    bool deep    = false;

    explicit pool_builder(fuzzer_input& in_)
        : in{in_}
    {
    }

    std::uint8_t byte() { return read<std::uint8_t>(in); }

    // 1 in n inputs builds a shape that immer may never make.
    bool odd(unsigned n) { return byte() % n == 0; }

    std::size_t random_hash()
    {
        auto result = std::size_t{};
        for (auto i = 0u; i < sizeof(std::size_t); ++i) {
            result = (result << 8) | byte();
        }
        return result;
    }

    // A hash with the bits of prefix below the given depth, and the given
    // index at the given depth.
    std::size_t hash_at(std::size_t prefix, unsigned depth, unsigned index)
    {
        const auto shift = depth * B;
        const auto low   = (std::size_t{1} << shift) - 1;
        auto result      = (prefix & low) | (std::size_t{index} << shift);
        if (shift + B < 64) {
            result |= random_hash() << (shift + B);
        }
        return odd(64) ? random_hash() : result;
    }

    node_id reserve()
    {
        const auto id = node_id{nodes.size()};
        nodes         = std::move(nodes).push_back(node_t{});
        return id;
    }

    node_id collision(std::size_t hash)
    {
        const auto id = reserve();
        auto values   = std::vector<value_t>{};
        const auto n  = odd(8) ? byte() % 4u : 2u + byte() % 3u;
        for (auto i = 0u; i < n; ++i) {
            const auto tag =
                i > 0 && odd(16) ? next_tag - 1 : next_tag++; // duplicate
            values.push_back(value_t{hash, tag});
        }
        auto node       = node_t{};
        node.values     = {immer::array<value_t>{values.begin(), values.end()}};
        node.collisions = true;
        nodes           = std::move(nodes).set(id.value, node);
        return id;
    }

    node_id inner(unsigned depth, std::size_t prefix)
    {
        const auto id = reserve();
        // At the last inner depth, the hash has fewer than B bits left.
        const auto slots =
            depth * B + B > 64 ? 1u << (64 - depth * B) : branches;
        auto taken   = std::bitset<branches>{};
        const auto n = 1u + byte() % 4u;
        for (auto i = 0u; i < n; ++i) {
            taken.set(byte() % (odd(16) ? branches : slots));
        }

        auto node     = node_t{};
        auto values   = std::vector<value_t>{};
        auto children = immer::vector<node_id>{};
        auto first    = true;
        for (auto index = 0u; index < branches; ++index) {
            if (!taken[index]) {
                continue;
            }
            const auto hash = hash_at(prefix, depth, index);
            const auto child =
                (deep && first) || (depth + 1 < max_depth && odd(4));
            if (odd(32)) {
                // A value and a child at one index.
                node.datamap |= bitmap_t{1} << index;
                values.push_back(value_t{hash, next_tag++});
            }
            if (child) {
                node.nodemap |= bitmap_t{1} << index;
                if (nodes.size() >= max_nodes || odd(32)) {
                    // A shared node, a cycle or a node at another depth.
                    children = std::move(children).push_back(
                        node_id{byte() % nodes.size()});
                } else if (depth + 1 == max_depth) {
                    children = std::move(children).push_back(collision(hash));
                } else {
                    children =
                        std::move(children).push_back(inner(depth + 1, hash));
                }
            } else {
                node.datamap |= bitmap_t{1} << index;
                values.push_back(value_t{hash, next_tag++});
            }
            first = false;
        }
        if (odd(32)) {
            node.collisions = true;
        }
        node.values   = {immer::array<value_t>{values.begin(), values.end()}};
        node.children = children;
        nodes         = std::move(nodes).set(id.value, node);
        return id;
    }

    pool_t build()
    {
        deep = byte() % 2 == 0;
        inner(0, 0);
        return pool_t{nodes};
    }
};

void check(const set_t& set)
{
    auto items = std::vector<value_t>{};
    for (const auto& x : set) {
        items.push_back(x);
    }
    require(items.size() == set.size());

    auto twin = set_t{};
    for (const auto& x : items) {
        require(set.count(x) == 1);
        require(*set.find(x) == x);
        twin = std::move(twin).insert(x);
    }
    require(twin.size() == set.size());
    require(set == twin && twin == set);

    for (const auto& x : items) {
        const auto erased = set.erase(x);
        require(erased.size() + 1 == set.size());
        require(erased.count(x) == 0);
        require(erased == twin.erase(x));
    }

    const auto extra    = value_t{items.empty() ? 0 : items[0].hash, -1};
    const auto inserted = set.insert(extra);
    require(inserted.size() == set.size() + 1);
    require(inserted.count(extra) == 1);
    require(inserted == twin.insert(extra));
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size)
{
    return fuzzer_input{data, size}.run([&](auto& in) {
        const auto pool   = pool_builder{in}.build();
        const auto copies = read<std::uint8_t>(in) % 64;

        // The set outlives the loader, as in a program.
        auto set = std::optional<set_t>{};
        {
            auto loader = champ::container_loader<set_t>{pool};
            try {
                value_t::copies_left = copies;
                set                  = loader.load(node_id{});
            } catch (const immer::persist::pool_exception&) {
            } catch (const copy_error&) {
            }
            value_t::copies_left = 0;
        }
        if (set) {
            check(*set);
        }
        return false;
    });
}
