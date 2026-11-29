#pragma once

#include <cereal/cereal.hpp>

// for the convention on values that carry their own key, which the
// sorted maps share with the hashed ones
#include <immer/extra/cereal/immer_map.hpp>

#include <immer/sorted_map.hpp>

#include <stdexcept>

namespace cereal {

template <typename Archive,
          typename K,
          typename T,
          typename C,
          typename MP,
          immer::detail::bts::bits_t B,
          immer::detail::bts::bits_t BL>
std::enable_if_t<has_auto_id<K, T>::value>
CEREAL_LOAD_FUNCTION_NAME(Archive& ar, immer::sorted_map<K, T, C, MP, B, BL>& m)
{
    size_type size;
    ar(make_size_tag(size));
    m = {};

    for (auto i = size_type{}; i < size; ++i) {
        T x;
        ar(x);
        auto id = get_auto_id(x);
        m       = std::move(m).set(std::move(id), std::move(x));
    }
    if (size != m.size())
        throw std::runtime_error{"duplicate ids?"};
}

template <typename Archive,
          typename K,
          typename T,
          typename C,
          typename MP,
          immer::detail::bts::bits_t B,
          immer::detail::bts::bits_t BL>
std::enable_if_t<has_auto_id<K, T>::value>
CEREAL_SAVE_FUNCTION_NAME(Archive& ar,
                          const immer::sorted_map<K, T, C, MP, B, BL>& m)
{
    // Only the values are saved, and their ids become the keys when
    // loading.  That only gives back the same map when every value is
    // stored under its own id, which is checked before saving any.
    for (auto&& v : m) {
        auto&& id = get_auto_id(v.second);
        if (C{}(v.first, id) || C{}(id, v.first))
            throw std::runtime_error{
                "the key of an entry is not the id of its value"};
    }
    ar(make_size_tag(static_cast<size_type>(m.size())));
    for (auto&& v : m)
        ar(v.second);
}

template <typename Archive,
          typename K,
          typename T,
          typename C,
          typename MP,
          immer::detail::bts::bits_t B,
          immer::detail::bts::bits_t BL>
std::enable_if_t<!has_auto_id<K, T>::value>
CEREAL_LOAD_FUNCTION_NAME(Archive& ar, immer::sorted_map<K, T, C, MP, B, BL>& m)
{
    size_type size;
    ar(make_size_tag(size));
    m = {};

    for (auto i = size_type{}; i < size; ++i) {
        K k;
        T x;
        ar(make_map_item(k, x));
        m = std::move(m).set(std::move(k), std::move(x));
    }
    if (size != m.size())
        throw std::runtime_error{"duplicate ids?"};
}

template <typename Archive,
          typename K,
          typename T,
          typename C,
          typename MP,
          immer::detail::bts::bits_t B,
          immer::detail::bts::bits_t BL>
std::enable_if_t<!has_auto_id<K, T>::value>
CEREAL_SAVE_FUNCTION_NAME(Archive& ar,
                          const immer::sorted_map<K, T, C, MP, B, BL>& m)
{
    ar(make_size_tag(static_cast<size_type>(m.size())));
    for (auto&& v : m)
        ar(make_map_item(v.first, v.second));
}

} // namespace cereal
