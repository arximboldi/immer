//
// immer: immutable data structures for C++
// Copyright (C) 2016, 2017, 2018 Juan Pedro Bolivar Puente
//
// This software is distributed under the Boost Software License, Version 1.0.
// See accompanying file LICENSE or copy at http://boost.org/LICENSE_1_0.txt
//

#pragma once

#include <immer/lock/spinlock_policy.hpp>

#include <cassert>
#include <cstddef>

namespace immer {

/*!
 * Adaptor that does not release the memory to the parent heap but
 * instead it keeps the memory in a thread-safe global free list.
 *
 * @tparam Size Maximum size of the objects to be allocated.
 * @tparam Base Type of the parent heap.
 */
template <std::size_t Size, std::size_t Limit, typename Base>
struct free_list_heap : Base
{
    struct node_t
    {
        node_t* next;
    };

    static_assert(sizeof(node_t) <= Size,
                  "free_list_heap size must at least fit a pointer");

    using base_t = Base;

    template <typename... Tags>
    static void* allocate(std::size_t size, Tags...)
    {
        assert(size <= Size);

        auto& h = head();
        {
            // A popped block can immediately be overwritten by its owner.
            // Keep the link read and the removal under the same lock.
            spinlock_policy::scoped_lock lock{h.lock};
            if (auto n = h.data) {
                h.data = n->next;
                --h.count;
                return n;
            }
        }
        return base_t::allocate(Size);
    }

    template <typename... Tags>
    static void deallocate(std::size_t size, void* data, Tags...)
    {
        assert(size <= Size);

        auto& h = head();
        {
            spinlock_policy::scoped_lock lock{h.lock};
            if (h.count < Limit) {
                auto n  = static_cast<node_t*>(data);
                n->next = h.data;
                h.data  = n;
                ++h.count;
                return;
            }
        }
        base_t::deallocate(Size, data);
    }

private:
    struct head_t
    {
        spinlock_policy lock;
        node_t* data      = nullptr;
        std::size_t count = 0;
    };

    static head_t& head()
    {
        static head_t head_;
        return head_;
    }
};

} // namespace immer
