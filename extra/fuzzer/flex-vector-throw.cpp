//
// immer: immutable data structures for C++
// Copyright (C) 2016, 2017, 2018 Juan Pedro Bolivar Puente
//
// This software is distributed under the Boost Software License, Version 1.0.
// See accompanying file LICENSE or copy at http://boost.org/LICENSE_1_0.txt
//

// Runs vector operations whose allocations and element copies throw. After
// each operation, each vector must hold the elements of its model: an
// operation that throws changes no vector.

#include "fuzzer_input.hpp"

#include <immer/flex_vector.hpp>
#include <immer/heap/cpp_heap.hpp>
#include <immer/heap/heap_policy.hpp>

#include <array>
#include <memory>
#include <stdexcept>
#include <vector>

namespace {

struct error
{};

// When countdown drops to 0, the allocation or the copy throws.
int countdown = 0;

void maybe_throw()
{
    if (countdown > 0 && --countdown == 0) {
        throw error{};
    }
}

struct throwing_heap
{
    template <typename... Tags>
    static void* allocate(std::size_t size, Tags...)
    {
        maybe_throw();
        return immer::cpp_heap::allocate(size);
    }

    template <typename... Tags>
    static void deallocate(std::size_t size, void* data, Tags...)
    {
        immer::cpp_heap::deallocate(size, data);
    }
};

// The value owns heap memory, so the sanitizer sees a value that is destroyed
// twice or never constructed. It has no move constructor, so each move is a
// copy that can throw.
struct value_t
{
    std::unique_ptr<const int> data;

    value_t(int x)
        : data{std::make_unique<const int>(x)}
    {
    }

    value_t(const value_t& other)
    {
        maybe_throw();
        data = std::make_unique<const int>(*other.data);
    }

    value_t& operator=(const value_t& other)
    {
        maybe_throw();
        data = std::make_unique<const int>(*other.data);
        return *this;
    }
};

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size)
{
    constexpr auto var_count = 4;
    constexpr auto bits      = 2;
    constexpr auto max_size  = std::size_t{1} << 10;

    using memory_t = immer::memory_policy<immer::heap_policy<throwing_heap>,
                                          immer::refcount_policy,
                                          immer::spinlock_policy>;
    using vector_t = immer::flex_vector<value_t, memory_t, bits, bits>;
    using model_t  = std::vector<int>;
    using size_t   = std::uint8_t;

    auto vars   = std::array<vector_t, var_count>{};
    auto models = std::array<model_t, var_count>{};

    auto is_valid_var = [](auto idx) { return idx >= 0 && idx < var_count; };
    auto is_valid_var_neq = [](auto other) {
        return [=](auto idx) {
            return idx >= 0 && idx < var_count && idx != other;
        };
    };
    auto is_valid_index = [](auto& v) {
        return [&](auto idx) { return idx >= 0 && idx < v.size(); };
    };
    auto is_valid_size = [](auto& v) {
        return [&](auto idx) { return idx >= 0 && idx <= v.size(); };
    };
    auto can_concat = [&](auto a, auto b) {
        return models[a].size() + models[b].size() < max_size;
    };
    auto check = [&] {
        for (auto i = 0; i < var_count; ++i) {
            auto elems = model_t{};
            for (const auto& x : vars[i]) {
                elems.push_back(*x.data);
            }
            if (elems != models[i] || vars[i].size() != models[i].size()) {
                throw std::logic_error{"a vector does not match its model"};
            }
        }
    };
    const auto next = [](const value_t& x) { return value_t{*x.data + 1}; };

    countdown = 0;
    return fuzzer_input{data, size}.run([&](auto& in) {
        enum ops
        {
            op_push_back,
            op_update,
            op_take,
            op_drop,
            op_concat,
            op_push_back_move,
            op_update_move,
            op_take_move,
            op_drop_move,
            op_concat_move_l,
            op_concat_move_r,
            op_concat_move_lr,
            op_push_front,
        };
        auto src  = read<char>(in, is_valid_var);
        auto dst  = read<char>(in, is_valid_var);
        auto op   = read<char>(in);
        auto x    = static_cast<int>(read<std::uint8_t>(in));
        auto& v   = vars[src];
        auto& m   = models[src];
        auto want = m;
        // A vector that a move leaves in an unspecified state.
        auto moved   = std::array<int, 2>{src, -1};
        auto is_move = true;
        countdown    = read<std::uint8_t>(in);
        try {
            switch (op) {
            case op_push_back: {
                is_move = false;
                want.push_back(x);
                vars[dst] = v.push_back(x);
                break;
            }
            case op_update: {
                is_move  = false;
                auto idx = read<size_t>(in, is_valid_index(v));
                ++want[idx];
                vars[dst] = v.update(idx, next);
                break;
            }
            case op_take: {
                is_move  = false;
                auto idx = read<size_t>(in, is_valid_size(v));
                want.resize(idx);
                vars[dst] = v.take(idx);
                break;
            }
            case op_drop: {
                is_move  = false;
                auto idx = read<size_t>(in, is_valid_size(v));
                want.erase(want.begin(), want.begin() + idx);
                vars[dst] = v.drop(idx);
                break;
            }
            case op_concat: {
                is_move   = false;
                auto src2 = read<char>(in, is_valid_var);
                if (!can_concat(src, src2)) {
                    countdown = 0;
                    return true;
                }
                want.insert(
                    want.end(), models[src2].begin(), models[src2].end());
                vars[dst] = v + vars[src2];
                break;
            }
            case op_push_back_move: {
                want.push_back(x);
                vars[dst] = std::move(v).push_back(x);
                break;
            }
            case op_update_move: {
                auto idx = read<size_t>(in, is_valid_index(v));
                ++want[idx];
                vars[dst] = std::move(v).update(idx, next);
                break;
            }
            case op_take_move: {
                auto idx = read<size_t>(in, is_valid_size(v));
                want.resize(idx);
                vars[dst] = std::move(v).take(idx);
                break;
            }
            case op_drop_move: {
                auto idx = read<size_t>(in, is_valid_size(v));
                want.erase(want.begin(), want.begin() + idx);
                vars[dst] = std::move(v).drop(idx);
                break;
            }
            case op_concat_move_l: {
                auto src2 = read<char>(in, is_valid_var_neq(src));
                if (!can_concat(src, src2)) {
                    countdown = 0;
                    return true;
                }
                want.insert(
                    want.end(), models[src2].begin(), models[src2].end());
                vars[dst] = std::move(v) + vars[src2];
                break;
            }
            case op_concat_move_r: {
                auto src2 = read<char>(in, is_valid_var_neq(src));
                if (!can_concat(src, src2)) {
                    countdown = 0;
                    return true;
                }
                want.insert(
                    want.end(), models[src2].begin(), models[src2].end());
                moved     = {src2, -1};
                vars[dst] = v + std::move(vars[src2]);
                break;
            }
            case op_concat_move_lr: {
                auto src2 = read<char>(in, is_valid_var_neq(src));
                if (!can_concat(src, src2)) {
                    countdown = 0;
                    return true;
                }
                want.insert(
                    want.end(), models[src2].begin(), models[src2].end());
                moved     = {src, src2};
                vars[dst] = std::move(v) + std::move(vars[src2]);
                break;
            }
            case op_push_front: {
                is_move = false;
                want.insert(want.begin(), x);
                vars[dst] = v.push_front(x);
                break;
            }
            default:
                countdown = 0;
                return true;
            }
            countdown   = 0;
            models[dst] = std::move(want);
            for (auto i : moved) {
                if (is_move && i >= 0 && i != dst) {
                    vars[i]   = {};
                    models[i] = {};
                }
            }
        } catch (const error&) {
            countdown = 0;
        }
        check();
        return true;
    });
}
