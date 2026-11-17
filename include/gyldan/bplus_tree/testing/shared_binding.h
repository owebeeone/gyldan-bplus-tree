#pragma once
#include <gyldan/bplus_tree/binding.h>
#include <gyldan/store/testing/shared_store.h>

namespace gyldan::bplus_tree::testing {
// Independent persistent map fixture, deliberately not backed by the radix map.
// shared_ptr owns native test metadata; stored node references use SharedStore's
// typed allocation/deletion and address-free stored reference codecs.
template <class S> struct SharedDirectory {
    using Ref = typename S::template fixed_ref<std::byte>;
    using Entries = std::map<SlotId, Ref>;
    using Root = std::shared_ptr<const Entries>;

    template <class View>
    static std::optional<Ref> find(const View &view, const Root &root, SlotId id) {
        static_cast<void>(view.number());
        if (root) {
            const auto at = root->find(id);
            if (at != root->end()) {
                return at->second;
            }
        }
        return std::nullopt;
    }

    class Batch {
        std::shared_ptr<Entries> entries_;

      public:
        Batch(typename S::transaction &tx, const Root &root)
            : entries_(root ? std::make_shared<Entries>(*root) : std::make_shared<Entries>()) {
            static_cast<void>(tx.number());
        }

        void set(SlotId id, Ref value) {
            if (value.is_null()) {
                entries_->erase(id);
            } else {
                entries_->insert_or_assign(id, std::move(value));
            }
        }

        Root prepared_root() const {
            return entries_;
        }

        Root commit() && noexcept {
            return std::move(entries_);
        }
    };
};

using SharedBinding =
    SlotBinding<store::testing::SharedStore, SharedDirectory<store::testing::SharedStore>>;
} // namespace gyldan::bplus_tree::testing
