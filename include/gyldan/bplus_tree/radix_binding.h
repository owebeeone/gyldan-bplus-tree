#pragma once
#include <gyldan/bplus_tree/binding.h>
#include <gyldan/radix_map/radix_map.h>
#include <gyldan/radix_map/look_aside_map.h>

namespace gyldan::bplus_tree {
namespace detail {
template <class Map> struct DirectoryFinger {};

template <class Map>
    requires requires { typename Map::Finger; }
struct DirectoryFinger<Map> {
    using Finger = typename Map::Finger;
};
} // namespace detail

template <class S, class DirectoryMap = radix_map::RadixMap<
                       S, SlotId, typename S::template fixed_ref<std::byte>, radix_map::DirectoryWidth>>
struct RadixDirectory : detail::DirectoryFinger<DirectoryMap> {
    using Map = DirectoryMap;
    using Root = typename Map::Root;
    using Batch = typename Map::Batch;

    template <class View> static auto find(const View &view, const Root &root, SlotId id) {
        return Map::find(view, root, id);
    }
};

template <class S, class Directory = RadixDirectory<S>>
class RadixBinding : public SlotBinding<S, Directory> {
    using Base = SlotBinding<S, Directory>;
    using Map = typename Directory::Map;

  public:
    // Persist the directory root and reservation cursor alongside the owner's
    // tree roots. Runtime identity is supplied by the allocation-domain owner.
    class StoredState {
        friend struct store::LayoutAccess;
        typename Map::StoredRoot root_;
        detail::Word next_{};
        typename S::template stored_fixed_ref<std::byte> marker_{};

        void clone_word(const StoredState &source) noexcept {
            store::LayoutAccess::clone_field(root_, source.root_);
            next_ = source.next_;
            store::LayoutAccess::clone_field(marker_, source.marker_);
        }

      public:
        StoredState() = default;
        StoredState(const StoredState &) = delete;
        StoredState &operator=(const StoredState &) = delete;

        template <class View>
        typename Base::State load(const View &view,
                                  std::shared_ptr<typename Base::Identity> identity) const {
            auto next = next_.value();
            const auto root = root_.load(view);
            if (next == 0) {
                if (!root.is_unallocated()) {
                    detail::damaged();
                }
                next = 1;
            }
            const auto marker = marker_.load(view);
            if (!root.is_unallocated() && marker.is_null()) {
                detail::damaged();
            }
            return {root, SlotId::at(next), std::move(identity), marker};
        }

        struct Prepared {
            decltype(Map::StoredRoot::prepare(
                std::declval<typename S::transaction &>(),
                std::declval<store::FieldSlot<S, typename Map::StoredRoot>>(),
                std::declval<const typename Map::Root &>())) root;
            store::PreparedWrite<S, detail::Word> next;
            store::PreparedWrite<S, typename S::template stored_fixed_ref<std::byte>> marker;

            void install() && noexcept {
                std::move(std::get<0>(root)).install();
                std::move(std::get<1>(root)).install();
                std::move(next).install();
                std::move(marker).install();
            }
        };

        static Prepared prepare(typename S::transaction &tx, store::FieldSlot<S, StoredState> field,
                                const typename Base::State &state) {
            return {
                Map::StoredRoot::prepare(tx, field.member(&StoredState::root_), state.directory),
                field.member(&StoredState::next_)
                    .prepare(detail::Word(base::NumberAccess::raw(state.next))),
                field.member(&StoredState::marker_).prepare(state.marker)};
        }
    };
};
} // namespace gyldan::bplus_tree
