#pragma once
#include <gyldan/bplus_tree/binding.h>

namespace gyldan::bplus_tree::detail {
// No changing field lives in this descriptor. Every slot position has a unique
// preassigned ID, represented compactly by base + checked offset.
template <class S> struct Node {
    static constexpr auto store_type = store::ObjectType::named("bptnode");
    Word policy{};
    Word level{};
    Word leaf_capacity{};
    Word branch_capacity{};
    Word value_size{};
    Word owner{};
    Word first{};
    typename S::template stored_fixed_ref<std::byte> domain;
};
} // namespace gyldan::bplus_tree::detail
