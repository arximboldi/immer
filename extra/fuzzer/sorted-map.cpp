//
// immer: immutable data structures for C++
// Copyright (C) 2016, 2017, 2018 Juan Pedro Bolivar Puente
//
// This software is distributed under the Boost Software License, Version 1.0.
// See accompanying file LICENSE or copy at http://boost.org/LICENSE_1_0.txt
//

#include "fuzzer_input.hpp"

#include <immer/sorted_map.hpp>
#include <immer/sorted_map_transient.hpp>

#include <array>
#include <cassert>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size)
{
    constexpr auto var_count = 8;

    using map_t = immer::sorted_map<int,
                                    int,
                                    std::less<int>,
                                    immer::default_memory_policy,
                                    2u,
                                    2u>;

    auto vars = std::array<map_t, var_count>{};

    auto is_valid_var = [&](auto idx) { return idx >= 0 && idx < var_count; };

    return fuzzer_input{data, size}.run([&](auto& in) {
        enum ops
        {
            op_set,
            op_erase,
            op_set_move,
            op_erase_move,
            op_update,
            op_update_if_exists,
            op_transient_set,
            op_transient_erase,
            op_take,
            op_drop,
            op_split_left,
            op_split_right,
            op_merge,
            op_merge_fn,
            op_nth,
            op_iterate,
            op_find,
            op_lower_bound,
            op_equals,
        };
        auto src = read<char>(in, is_valid_var);
        auto dst = read<char>(in, is_valid_var);
        auto key = static_cast<int>(read<std::uint8_t>(in));
        switch (read<char>(in)) {
        case op_set:
            vars[dst] = vars[src].set(key, key);
            break;
        case op_erase:
            vars[dst] = vars[src].erase(key);
            break;
        case op_set_move:
            vars[dst] = std::move(vars[src]).set(key, key);
            break;
        case op_erase_move:
            vars[dst] = std::move(vars[src]).erase(key);
            break;
        case op_update:
            vars[dst] = vars[src].update(key, [](int x) { return x + 1; });
            break;
        case op_update_if_exists:
            vars[dst] =
                vars[src].update_if_exists(key, [](int x) { return x - 1; });
            break;
        case op_transient_set: {
            auto t = vars[src].transient();
            t.set(key, key);
            t.set(key + 1, key);
            vars[dst] = t.persistent();
            break;
        }
        case op_transient_erase: {
            auto t = vars[src].transient();
            t.erase(key);
            t.erase(key + 2);
            vars[dst] = t.persistent();
            break;
        }
        case op_take:
            vars[dst] = vars[src].take(static_cast<std::size_t>(key));
            break;
        case op_drop:
            vars[dst] = vars[src].drop(static_cast<std::size_t>(key));
            break;
        case op_split_left:
            vars[dst] = vars[src].split(key).first;
            break;
        case op_split_right:
            vars[dst] = vars[src].split(key).second;
            break;
        case op_merge:
            vars[dst] = vars[src].merge(vars[dst]);
            break;
        case op_merge_fn:
            vars[dst] =
                vars[src].merge(vars[dst], [](int a, int b) { return a + b; });
            break;
        case op_nth: {
            auto i  = static_cast<std::size_t>(key);
            auto it = vars[src].nth(i);
            assert(i >= vars[src].size() ? it == vars[src].end()
                                         : vars[src].rank(it->first) == i);
            (void) it;
            break;
        }
        case op_iterate: {
            auto last = -1;
            auto n    = std::size_t{};
            for (auto&& kv : vars[src]) {
                assert(kv.first > last);
                last = kv.first;
                ++n;
            }
            assert(n == vars[src].size());
            (void) last;
            (void) n;
            break;
        }
        case op_find: {
            auto p = vars[src].find(key);
            assert(vars[src].count(key) == (p ? 1u : 0u));
            (void) p;
            break;
        }
        case op_lower_bound: {
            auto it = vars[src].lower_bound(key);
            assert(it == vars[src].end() || it->first >= key);
            (void) it;
            break;
        }
        case op_equals:
            if (vars[src] == vars[dst])
                assert(vars[src].size() == vars[dst].size());
            break;
        default:
            break;
        };
        assert(vars[dst].impl().check_tree());
        return true;
    });
}
