//
// immer: immutable data structures for C++
// Copyright (C) 2016, 2017, 2018 Juan Pedro Bolivar Puente
//
// This software is distributed under the Boost Software License, Version 1.0.
// See accompanying file LICENSE or copy at http://boost.org/LICENSE_1_0.txt
//

// Loads vector pools that the input builds, not pools that immer saved. Each
// vector that the loader accepts must work like a std::vector of the same
// elements.

#include <fuzzer/fuzzer_input.hpp>

#include <immer/extra/persist/detail/rbts/input.hpp>
#include <immer/flex_vector.hpp>
#include <immer/vector.hpp>

#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using immer::persist::container_id;
using immer::persist::node_id;
namespace rbts = immer::persist::rbts;

struct copy_error
{};

// A long string owns heap memory, so the sanitizer sees a value that is
// destroyed twice. The copy throws when copies_left drops to 0.
struct value_t
{
    static inline int copies_left = 0;

    std::string data;

    explicit value_t(int x)
        : data{std::string(32, 'x') + std::to_string(x)}
    {
    }

    value_t(const value_t& other)
        : data{other.data}
    {
        if (copies_left > 0 && --copies_left == 0) {
            throw copy_error{};
        }
    }

    value_t& operator=(const value_t&) = default;

    friend bool operator==(const value_t& a, const value_t& b)
    {
        return a.data == b.data;
    }
    friend bool operator!=(const value_t& a, const value_t& b)
    {
        return !(a == b);
    }
};

constexpr auto B  = immer::detail::rbts::bits_t{2};
constexpr auto BL = immer::detail::rbts::bits_t{2};
constexpr auto NB = 1u << B;
constexpr auto NL = 1u << BL;

using memory_t = immer::default_memory_policy;
using flex_t   = immer::flex_vector<value_t, memory_t, B, BL>;
using vector_t = immer::vector<value_t, memory_t, B, BL>;
using loader_t = rbts::loader<value_t, memory_t, B, BL>;

void require(bool ok)
{
    if (!ok) {
        throw std::logic_error{"a loaded vector does not work"};
    }
}

struct pool_builder
{
    // After this many nodes, each new child is a node that exists.
    static constexpr std::uint64_t max_nodes = 64;

    fuzzer_input& in;
    rbts::input_pool<value_t> pool;
    std::uint64_t next_id = 0;
    int next_value        = 0;

    explicit pool_builder(fuzzer_input& in_)
        : in{in_}
    {
    }

    std::uint8_t byte() { return read<std::uint8_t>(in); }

    // 1 in n inputs builds a shape that immer may never make.
    bool odd(unsigned n) { return byte() % n == 0; }

    node_id leaf(bool full)
    {
        const auto id = node_id{next_id++};
        const auto n = odd(8) ? byte() % (NL + 2) : full ? NL : 1 + byte() % NL;
        auto values  = std::vector<value_t>{};
        for (auto i = 0u; i < n; ++i) {
            values.push_back(value_t{next_value++});
        }
        pool.leaves =
            std::move(pool.leaves)
                .set(id, {immer::array<value_t>{values.begin(), values.end()}});
        return id;
    }

    node_id inner(unsigned depth, bool relaxed_ok, bool right_edge)
    {
        const auto id      = node_id{next_id++};
        const auto relaxed = relaxed_ok ? byte() % 2 == 0 : odd(16);
        const auto n       = odd(8)                  ? byte() % (NB + 2)
                             : relaxed || right_edge ? 1 + byte() % NB
                                                     : NB;
        auto children      = immer::vector<node_id>{};
        for (auto i = 0u; i < n; ++i) {
            const auto last = i + 1 == n;
            auto child      = node_id{};
            if (next_id >= max_nodes || odd(16)) {
                // Any node: a shared node, a cycle or a node at another depth.
                child = node_id{byte() % next_id};
            } else if (depth == 1) {
                child = leaf(!relaxed && !(right_edge && last));
            } else {
                child = inner(depth - 1, relaxed, right_edge && last);
            }
            children = std::move(children).push_back(child);
        }
        pool.inners =
            std::move(pool.inners).set(id, rbts::inner_node{children, relaxed});
        return id;
    }

    rbts::input_pool<value_t> build()
    {
        pool.bits      = B;
        pool.bits_leaf = BL;
        const auto root =
            inner(1 + byte() % 6, byte() % 2 == 0, true); // up to 6 levels
        const auto tail = leaf(false);
        if (odd(32)) {
            // A root ID that is also a leaf ID.
            pool.leaves = std::move(pool.leaves)
                              .set(root, {immer::array<value_t>{value_t{-1}}});
        }
        pool.vectors = pool.vectors.push_back(rbts::rbts_info{root, tail});
        return pool;
    }
};

template <class V>
std::vector<std::string> items(const V& v)
{
    auto result = std::vector<std::string>{};
    for (const auto& x : v) {
        result.push_back(x.data);
    }
    return result;
}

template <class V>
void check(const V& v)
{
    // Reads of a tree deeper than 6 inner levels reach IMMER_UNREACHABLE.
    // See https://github.com/arximboldi/immer/issues/339. push_back below can
    // add a level, so the check skips a tree deeper than 5 inner levels.
    if (v.impl().shift > BL + 4 * B) {
        return;
    }

    const auto xs = items(v);
    require(xs.size() == v.size());
    for (auto i = std::size_t{}; i < xs.size(); ++i) {
        require(v[i].data == xs[i]);
    }

    auto twin = V{};
    for (auto i = std::size_t{}; i < xs.size(); ++i) {
        twin = std::move(twin).push_back(v[i]);
    }
    require(v == twin && twin == v);

    {
        auto w = xs;
        w.push_back(value_t{-2}.data);
        require(items(v.push_back(value_t{-2})) == w);
    }
    for (auto n = std::size_t{}; n <= xs.size(); ++n) {
        const auto w = std::vector<std::string>(xs.begin(), xs.begin() + n);
        require(items(v.take(n)) == w);
        require(v.take(n) == twin.take(n));
    }
    if (!xs.empty()) {
        const auto i = xs.size() / 2;
        auto w       = xs;
        w[i]         = value_t{-3}.data;
        require(items(v.set(i, value_t{-3})) == w);
        require(items(v.update(i, [](auto) { return value_t{-3}; })) == w);
    }

    if constexpr (std::is_same_v<V, flex_t>) {
        for (auto n = std::size_t{}; n <= xs.size(); ++n) {
            const auto w = std::vector<std::string>(xs.begin() + n, xs.end());
            require(items(v.drop(n)) == w);
        }
        auto w = xs;
        w.insert(w.end(), xs.begin(), xs.end());
        require(items(v + v) == w);
        require(items(v + twin) == w);
        if (!xs.empty()) {
            const auto i = xs.size() / 2;
            auto e       = xs;
            e.erase(e.begin() + i);
            require(items(v.erase(i)) == e);
        }
    }
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size)
{
    return fuzzer_input{data, size}.run([&](auto& in) {
        const auto pool   = pool_builder{in}.build();
        const auto copies = read<std::uint8_t>(in) % 64;

        // One loader for both kinds: its caches hold nodes from both loads.
        // The vectors outlive the loader, as in a program.
        auto flex   = std::optional<flex_t>{};
        auto strict = std::optional<vector_t>{};
        {
            auto loader = loader_t{pool};
            try {
                value_t::copies_left = copies;
                flex                 = loader.load_flex_vector(container_id{});
            } catch (const immer::persist::pool_exception&) {
            } catch (const copy_error&) {
            }
            try {
                strict = loader.load_vector(container_id{});
            } catch (const immer::persist::pool_exception&) {
            } catch (const copy_error&) {
            }
            value_t::copies_left = 0;
        }
        if (flex) {
            check(*flex);
        }
        if (strict) {
            check(*strict);
        }
        return false;
    });
}
