#pragma once
#include <functional>
#include <gyldan/bplus_tree/reference_keys.h>

namespace gyldan::bplus_tree {
// A custom comparator supplies a stable Identity distinct from other persisted
// orderings. The default identity is reserved for ascending fixed keys.
struct AscendingFixedIdentity {
    static constexpr auto value = store::ObjectType::named("fixedkey");
};

template <class B, base::PlainValue Key, class Compare = std::less<Key>,
          class Identity = AscendingFixedIdentity>
struct FixedKeys {
    static_assert(std::is_empty_v<Compare> && std::default_initializable<Compare>);
    static_assert(alignof(Key) <= 8);
    using Probe = Key;
    using InsertKey = Key;
    using View = Key;
    static constexpr auto tag = base::NumberAccess::raw(Identity::value);

    template <class Context> static Key view(const Context &context, typename B::Ref held) {
        const auto bytes = detail::key_bytes<B>(context, held, tag);
        if (bytes.size() != sizeof(Key)) {
            detail::damaged();
        }
        std::array<std::byte, sizeof(Key)> representation{};
        std::memcpy(representation.data(), bytes.data(), bytes.size());
        return std::bit_cast<Key>(representation);
    }

    static std::strong_ordering order_probes(const Key &left, const Key &right) {
        if constexpr (std::same_as<std::invoke_result_t<Compare, const Key &, const Key &>, bool>) {
            if (Compare{}(left, right)) {
                return std::strong_ordering::less;
            }
            if (Compare{}(right, left)) {
                return std::strong_ordering::greater;
            }
            return std::strong_ordering::equal;
        } else {
            const auto ordering = Compare{}(left, right);
            if (ordering < 0) {
                return std::strong_ordering::less;
            }
            if (ordering > 0) {
                return std::strong_ordering::greater;
            }
            return std::strong_ordering::equal;
        }
    }

    template <class Context>
    static std::strong_ordering order(const Context &context, const Key &probe,
                                      typename B::Ref held) {
        return order_probes(probe, view(context, held));
    }

    template <class Context> static const Key &probe(const Context &, const Key &key) {
        return key;
    }

    template <class Operation>
    static typename B::Ref prepare(Operation &operation, const Key &key) {
        return detail::store_key<B>(operation.storage(), std::as_bytes(std::span(&key, 1)), tag);
    }
};
} // namespace gyldan::bplus_tree
