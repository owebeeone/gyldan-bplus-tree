#include <algorithm>
#include <array>
#include <cstring>
#include <map>
#include <random>
#include <string>
#include <gyldan/bplus_tree/intern_pool.h>
#include <gyldan/bplus_tree/radix_binding.h>
#include <gyldan/bplus_tree/testing/shared_binding.h>
#include <gyldan/bplus_tree/testing/model.h>
#include <gyldan/store/plain_store.h>
#include "allocation_probe.h"

namespace bt = gyldan::bplus_tree;
namespace gs = gyldan::store;
namespace gb = gyldan::base;

struct PlainWorld {
    using Store = gs::PlainStore;
    using Binding = bt::RadixBinding<Store>;
};

struct CheckedWorld {
    using Store = gs::TestStore;
    using Binding = bt::RadixBinding<Store>;
};

struct SharedWorld {
    using Binding = bt::testing::SharedBinding;
    using Store = Binding::Store;
};

struct BufferedWorld {
    using Store = gs::TestStore;
    using Map = gyldan::radix_map::LookAsideMap<Store, bt::SlotId, Store::fixed_ref<std::byte>,
                                                gyldan::radix_map::Width16, 48>;
    using Directory = bt::RadixDirectory<Store, Map>;
    using Binding = bt::RadixBinding<Store, Directory>;
};

using Worlds = ::testing::Types<PlainWorld, CheckedWorld, SharedWorld, BufferedWorld>;

namespace gyldan::bplus_tree::testing {
INSTANTIATE_TYPED_TEST_SUITE_P(AllBindings, OrderedModel, Worlds);
}

static bt::KeyView bytes(const std::string &text) {
    return std::as_bytes(std::span(text.data(), text.size()));
}

template <class W> class ByteModel : public ::testing::Test {};

TYPED_TEST_SUITE(ByteModel, Worlds);

TYPED_TEST(ByteModel, SortedWritesCrossLeavesAndAssignExistingKeys) {
    using B = typename TypeParam::Binding;
    using Tree = bt::BPlusTree<B, bt::DirectByteKeys<B>, std::uint64_t>;
    typename TypeParam::Store store;
    typename B::State state;
    auto tx = store.begin();
    typename B::Writer writer(tx, state);
    auto root = Tree::empty();
    const auto owner = bt::TreeId::of(1);
    std::map<std::string, std::uint64_t> expected;
    for (std::uint64_t i = 100; i <= 200; i += 10) {
        const auto key = std::to_string(i);
        Tree::insert_or_assign(writer, owner, root, bytes(key), i);
        expected.emplace(key, i);
    }
    // The first split chose 150 as its fence. Deleting that key leaves the
    // right leaf above minimum occupancy, with 160 as its first live key.
    EXPECT_EQ(Tree::erase(writer, owner, root, bytes("150")), bt::Erasure::erased);
    expected.erase("150");
    const auto read = writer.tree(owner);
    auto prior = Tree::begin(read, root);
    Tree::insert_sorted(writer, owner, root, {});
    EXPECT_EQ(prior.value(), 100U);

    std::vector<std::pair<std::string, std::uint64_t>> rows{
        {"145", 145}, {"150", 150}, {"155", 155}, {"160", 1600},
        {"165", 165}, {"165", 1650}, {"168", 168}, {"185", 185},
    };
    for (std::uint64_t i = 201; i < 280; ++i) {
        rows.emplace_back(std::to_string(i), i);
    }
    std::vector<std::pair<bt::KeyView, std::uint64_t>> entries;
    for (const auto &[key, value] : rows) {
        entries.emplace_back(bytes(key), value);
        expected.insert_or_assign(key, value);
    }
    Tree::insert_sorted(writer, owner, root, entries);
    EXPECT_THROW(prior.value(), bt::InvalidTreeUse);
    EXPECT_EQ(gb::NumberAccess::raw(root.size()), expected.size());
    EXPECT_GT(gb::NumberAccess::raw(root.height()), 2U);

    auto cursor = Tree::begin(read, root);
    for (const auto &[key, value] : expected) {
        ASSERT_FALSE(cursor.at_end());
        EXPECT_TRUE(std::ranges::equal(cursor.key(), bytes(key)));
        EXPECT_EQ(cursor.value(), value);
        EXPECT_EQ(Tree::find(read, root, bytes(key)), value);
        cursor.next();
    }
    EXPECT_TRUE(cursor.at_end());
}

TYPED_TEST(ByteModel, InternedKeysJointInsertionBorrowingAndAbandonment) {
    using B = typename TypeParam::Binding;
    using Pool = bt::InternPool<B, bt::testing::TinyCapacity>;
    using Tree = bt::BPlusTree<B, bt::AdoptedByteKeys<B>, std::uint64_t, bt::testing::TinyCapacity>;
    typename TypeParam::Store store;
    typename B::State state;
    typename Pool::Root pool;
    typename Tree::Root root;
    const auto pool_id = bt::TreeId::of(10), owner = bt::TreeId::of(11), other = bt::TreeId::of(12);
    auto tx = store.begin();
    typename B::Writer writer(tx, state);
    typename Tree::Root other_root;
    std::vector<std::string> keys{"",
                                  "bar",
                                  "foo",
                                  "fooex",
                                  std::string("a\0\0b", 4),
                                  std::string(1, static_cast<char>(255)),
                                  std::string(4096, 'x')};
    for (std::uint64_t i = 0; i < 90; ++i) {
        keys.push_back("key-" + std::to_string(i));
    }
    for (std::size_t i = 0; i < keys.size(); ++i) {
        EXPECT_EQ(Pool::template insert<Tree>(writer, pool_id, pool, owner, root, bytes(keys[i]),
                                              static_cast<std::uint64_t>(i)),
                  bt::Insertion::inserted);
    }
    auto read = writer.tree(owner);
    auto pool_read = writer.tree(pool_id);
    const auto original_pool = pool;
    for (std::size_t i = 0; i < keys.size(); ++i) {
        auto canonical = Pool::intern(writer, pool_id, pool, bytes(keys[i]));
        EXPECT_EQ(pool, original_pool);
        Tree::insert_or_assign(writer, other, other_root, canonical, std::uint64_t{777});
        auto found = Tree::lower_bound(read, root, bytes(keys[i]));
        EXPECT_EQ(found.key_reference(), canonical.reference(read));
        EXPECT_EQ(Pool::Tree::find(pool_read, pool, bytes(keys[i])).value(), found.key_reference());
        EXPECT_EQ(Tree::find(read, root, bytes(keys[i])).value(), i);
    }
    const auto before_reads = state.next;
    EXPECT_FALSE(Tree::find(read, root, bytes("temporary-zigzag-bound")));
    EXPECT_EQ(state.next, before_reads);
    auto end = Tree::lower_bound(read, root, bytes(std::string(5000, static_cast<char>(255))));
    EXPECT_TRUE(end.at_end());
    EXPECT_THROW(end.key(), bt::InvalidTreeUse);
    EXPECT_THROW(end.next(), bt::InvalidTreeUse);
    const auto published_state = state;
    const auto published_pool = pool;
    const auto published_root = root;
    const auto published = store.publish(std::move(tx));
    typename B::template Reader<typename TypeParam::Store::published> old(published,
                                                                          published_state, owner);
    auto cursor = Tree::lower_bound(old, root, bytes(keys.back()));
    const auto held_bytes = cursor.key();
    cursor.next();
    EXPECT_EQ(bt::detail::byte_order(held_bytes, bytes(keys.back())), std::strong_ordering::equal);
    auto update = store.begin();
    auto working_state = state;
    typename B::Writer update_writer(update, working_state);
    auto changed_root = root;
    auto changed_pool = pool;
    Pool::template insert<Tree>(update_writer, pool_id, changed_pool, owner, changed_root,
                                bytes("abandoned"), 99);
    EXPECT_FALSE(Tree::find(old, root, bytes("abandoned")));
    auto escaped = Pool::intern(update_writer, pool_id, changed_pool, bytes("escaped"));
    store.abandon(std::move(update));
    auto retry = store.begin();
    typename B::Writer retry_writer(retry, state);
    EXPECT_THROW(Tree::insert_or_assign(retry_writer, owner, root, escaped, 99),
                 gs::InvalidReference);
    Pool::template insert<Tree>(retry_writer, pool_id, pool, owner, root, bytes("retry"), 100);
    EXPECT_EQ(Tree::find(old, published_root, bytes(keys.back())).value(), keys.size() - 1);
    EXPECT_EQ(published_pool, original_pool);
}

TYPED_TEST(ByteModel, PerTreeCursorInvalidationAndForeignDomain) {
    using B = typename TypeParam::Binding;
    using Pool = bt::InternPool<B>;
    using Tree = bt::BPlusTree<B, bt::AdoptedByteKeys<B>, std::uint64_t>;
    typename TypeParam::Store store;
    typename B::State state;
    auto tx = store.begin();
    typename B::Writer writer(tx, state);
    typename Pool::Root pool;
    typename Tree::Root root, other;
    const auto pool_id = bt::TreeId::of(1), owner = bt::TreeId::of(2), other_id = bt::TreeId::of(3);
    auto read = writer.tree(owner);
    auto empty_cursor = Tree::begin(read, root);
    auto key = Pool::intern(writer, pool_id, pool, bytes("hello"));
    Tree::insert_or_assign(writer, other_id, other, key, 20);
    EXPECT_TRUE(empty_cursor.at_end());
    Tree::insert_or_assign(writer, owner, root, key, 10);
    try {
        static_cast<void>(empty_cursor.at_end());
        FAIL();
    } catch (const bt::InvalidTreeUse &error) {
        EXPECT_EQ(error.fault(), bt::TreeFault::invalidated);
    }
    auto cursor = Tree::begin(read, root);
    Tree::insert_or_assign(writer, owner, root, key, 11);
    EXPECT_THROW(cursor.value(), bt::InvalidTreeUse);
    typename B::State foreign;
    typename B::Writer foreign_writer(tx, foreign);
    EXPECT_THROW(Tree::insert_or_assign(foreign_writer, owner, root, key, 20), bt::InvalidTreeUse);
    auto wrong_owner = writer.tree(other_id);
    EXPECT_THROW(Tree::find(wrong_owner, root, bytes("hello")), gb::Damaged);
    std::optional<typename Pool::Handle> uninstalled;
    {
        typename B::Mutation operation(writer);
        auto staged = Pool::prepare(operation, pool_id, pool, bytes("uninstalled"));
        uninstalled.emplace(staged.key);
    }
    EXPECT_THROW(Tree::insert_or_assign(writer, owner, root, *uninstalled, 1), bt::InvalidTreeUse);
}

TYPED_TEST(ByteModel, RejectsRootFromDifferentDirectoryWithCollidingSlotIds) {
    using B = typename TypeParam::Binding;
    using Tree = bt::BPlusTree<B, bt::FixedKeys<B, std::uint64_t>, std::uint64_t>;
    typename TypeParam::Store store;
    typename B::State first, second;
    auto tx = store.begin();
    typename B::Writer left(tx, first), right(tx, second);
    typename Tree::Root left_root, right_root;
    const auto owner = bt::TreeId::of(1);
    Tree::insert_or_assign(left, owner, left_root, 1, 11);
    Tree::insert_or_assign(right, owner, right_root, 2, 22);
    const auto read = right.tree(owner);
    EXPECT_EQ(Tree::find(read, right_root, 2).value(), 22);
    EXPECT_THROW(Tree::find(read, left_root, 1), bt::InvalidTreeUse);
}

struct SmallCapacity {
    static constexpr auto leaf = bt::EntryCount::of(2);
    static constexpr auto branch = bt::EntryCount::of(3);
};

class RuntimeNodeSize : public ::testing::TestWithParam<std::uint64_t> {};

TEST_P(RuntimeNodeSize, DescendingSplitsSnapshotAndErase) {
    using Store = gs::TestStore;
    using Binding = bt::RadixBinding<Store>;
    using Tree = bt::BPlusTree<Binding, bt::FixedKeys<Binding, std::uint64_t>, std::uint64_t,
                               bt::RuntimeCapacity>;
    const auto size = GetParam();
    const bt::NodeOptions options{.node_size = size};
    const auto owner = bt::TreeId::of(1);
    const auto count = std::max(std::uint64_t{160}, size + 4);
    Store store;
    Binding::State state;
    auto root = Tree::empty();
    auto insert = store.begin();
    {
        Binding::Writer writer(insert, state, options);
        for (auto key = count; key > 0; --key) {
            EXPECT_EQ(Tree::insert_or_assign(writer, owner, root, key, key * 2),
                      bt::Insertion::inserted);
        }
        EXPECT_LT(gb::NumberAccess::raw(root.height()), 16U);
        EXPECT_GT(gb::NumberAccess::raw(root.height()), 1U);
        const auto read = writer.tree(owner);
        Tree::for_each_node(read, root, [&](const auto &node) {
            const auto entries = gb::NumberAccess::raw(node.count());
            if (gb::NumberAccess::raw(node.level()) == 0) {
                EXPECT_LE(entries, size);
            } else {
                EXPECT_GE(entries, 2U);
                EXPECT_LE(entries, size + 1);
            }
        });
    }
    const auto published = store.publish(std::move(insert));
    const auto original = root;
    const Binding::Reader<Store::published> snapshot(published, state, owner, options);
    const Binding::Reader<Store::published> mismatched(
        published, state, owner, bt::NodeOptions{.node_size = size + 1});
    EXPECT_THROW(Tree::find(mismatched, root, 1), gb::Damaged);

    auto erase = store.begin();
    auto working_state = state;
    {
        Binding::Writer writer(erase, working_state, options);
        std::vector<std::uint64_t> keys;
        for (std::uint64_t key = 1; key <= count; ++key) {
            keys.push_back(key);
        }
        std::mt19937_64 random(17);
        std::shuffle(keys.begin(), keys.end(), random);
        for (const auto key : keys) {
            EXPECT_EQ(Tree::erase(writer, owner, root, key), bt::Erasure::erased);
        }
        EXPECT_TRUE(root.is_empty());
    }
    store.abandon(std::move(erase));

    auto cursor = Tree::begin(snapshot, original);
    for (std::uint64_t key = 1; key <= count; ++key) {
        ASSERT_FALSE(cursor.at_end());
        EXPECT_EQ(cursor.key(), key);
        EXPECT_EQ(cursor.value(), key * 2);
        cursor.next();
    }
    EXPECT_TRUE(cursor.at_end());
}

INSTANTIATE_TEST_SUITE_P(ArbitraryCapacities, RuntimeNodeSize,
                         ::testing::Values(2, 5, 33, 732));

TEST(RuntimeNodeOptions, RejectsUnrepresentableCapacities) {
    using Store = gs::TestStore;
    using Binding = bt::RadixBinding<Store>;
    Store store;
    Binding::State state;
    auto tx = store.begin();
    for (const auto size : {std::uint64_t{1}, bt::NodeOptions::max_node_size + 1}) {
        try {
            const Binding::Writer writer(tx, state, bt::NodeOptions{.node_size = size});
            FAIL() << "Accepted an invalid capacity";
        } catch (const bt::InvalidTreeUse &error) {
            EXPECT_EQ(error.fault(), bt::TreeFault::invalid_capacity);
        }
    }
}

TEST(RuntimeNodeOptions, InternPoolUsesTheMutationCapacity) {
    using Store = gs::TestStore;
    using Binding = bt::RadixBinding<Store>;
    using Pool = bt::InternPool<Binding, bt::RuntimeCapacity>;
    Store store;
    Binding::State state;
    auto tx = store.begin();
    Binding::Writer writer(tx, state, bt::NodeOptions{.node_size = 5});
    const auto owner = bt::TreeId::of(1);
    auto root = Pool::Tree::empty();
    for (std::uint64_t i = 20; i > 0; --i) {
        const auto key = std::to_string(i);
        Pool::intern(writer, owner, root, bytes(key));
    }
    const auto read = writer.tree(owner);
    const auto saved = Pool::Tree::find(read, root, bytes("10"));
    const auto original = root;
    ASSERT_TRUE(saved);
    EXPECT_EQ(Pool::intern(writer, owner, root, bytes("10")).reference(read), *saved);
    EXPECT_EQ(root, original);
    EXPECT_GT(gb::NumberAccess::raw(root.height()), 1U);
}

struct NonDefault {
    std::uint64_t word;
    NonDefault() = delete;

    explicit NonDefault(std::uint64_t n) : word(n) {}
};

struct Descending {
    bool operator()(const NonDefault &left, const NonDefault &right) const {
        return left.word > right.word;
    }
};

struct DescendingIdentity {
    static constexpr auto value = gs::ObjectType::named("descfix");
};

TEST(FixedKeys, NonDefaultDescendingAndReferenceValues) {
    using S = gs::TestStore;
    using B = bt::RadixBinding<S>;
    using V = S::fixed_ref<std::byte>;
    using Tree = bt::BPlusTree<B, bt::FixedKeys<B, NonDefault, Descending, DescendingIdentity>, V,
                               SmallCapacity>;
    S store;
    B::State state;
    auto tx = store.begin();
    B::Writer writer(tx, state);
    auto root = Tree::empty();
    const auto owner = bt::TreeId::of(1);
    const auto allocation = V::allocate(tx, gb::ByteCount::bytes(8), gb::Alignment::word());
    for (std::uint64_t key = 0; key < 80; ++key) {
        Tree::insert_or_assign(writer, owner, root, NonDefault(key),
                               key == 7 ? V{} : allocation.ref);
    }
    const auto read = writer.tree(owner);
    auto cursor = Tree::begin(read, root);
    for (std::uint64_t key = 80; key > 0; --key) {
        ASSERT_FALSE(cursor.at_end());
        EXPECT_EQ(cursor.key().word, key - 1);
        cursor.next();
    }
    EXPECT_TRUE(cursor.at_end());
    EXPECT_TRUE(Tree::find(read, root, NonDefault(7))->is_null());
    EXPECT_EQ(Tree::find(read, root, NonDefault(6)), allocation.ref);
    for (std::uint64_t key = 0; key < 80; ++key) {
        EXPECT_EQ(Tree::erase(writer, owner, root, NonDefault(key)), bt::Erasure::erased);
    }
    EXPECT_TRUE(root.is_empty());
}

TEST(Failures, JointPoolAndTargetCreationFailuresPreserveEarlierWriterWork) {
    using S = gs::TestStore;
    using B = bt::RadixBinding<S>;
    using Pool = bt::InternPool<B, SmallCapacity>;
    using Tree = bt::BPlusTree<B, bt::AdoptedByteKeys<B>, std::uint64_t, SmallCapacity>;
    bool reached_success = false;
    for (std::uint64_t failure = 1; failure < 150; ++failure) {
        S store;
        B::State state;
        auto tx = store.begin();
        B::Writer writer(tx, state);
        Pool::Root pool;
        Tree::Root root;
        const auto pool_id = bt::TreeId::of(1), owner = bt::TreeId::of(2);
        for (std::uint64_t i = 0; i < 18; ++i) {
            Pool::insert<Tree>(writer, pool_id, pool, owner, root, bytes(std::to_string(i)), i);
        }
        const auto saved_pool = pool;
        const auto saved_root = root;
        const auto saved_next = state.next;
        store.fail_creation(gs::CreationOrdinal::of(failure));
        bool refused = false;
        try {
            Pool::insert<Tree>(writer, pool_id, pool, owner, root, bytes("new-key"), 123);
        } catch (const gs::AllocationRefused &error) {
            EXPECT_EQ(error.fault(), gs::AllocationFault::no_room);
            refused = true;
        }
        store.clear_failure();
        const auto read = writer.tree(owner);
        const auto pool_read = writer.tree(pool_id);
        for (std::uint64_t i = 0; i < 18; ++i) {
            EXPECT_EQ(Tree::find(read, root, bytes(std::to_string(i))).value(), i);
        }
        if (refused) {
            EXPECT_EQ(pool, saved_pool);
            EXPECT_EQ(root, saved_root);
            EXPECT_EQ(state.next, saved_next);
            EXPECT_FALSE(Tree::find(read, root, bytes("new-key")));
            EXPECT_FALSE(Pool::Tree::find(pool_read, pool, bytes("new-key")));
            Pool::insert<Tree>(writer, pool_id, pool, owner, root, bytes("new-key"), 123);
        } else {
            reached_success = true;
        }
        EXPECT_EQ(Tree::find(read, root, bytes("new-key")).value(), 123);
        if (reached_success) {
            break;
        }
    }
    EXPECT_TRUE(reached_success);
}

TEST(Descriptors, ImmutableAcrossEditsAndInspection) {
    using S = gs::TestStore;
    using B = bt::RadixBinding<S>;
    using Tree = bt::BPlusTree<B, bt::FixedKeys<B, std::uint64_t>, std::uint64_t, SmallCapacity>;
    S store;
    B::State state;
    auto tx = store.begin();
    B::Writer writer(tx, state);
    Tree::Root root;
    const auto owner = bt::TreeId::of(1);
    auto read = writer.tree(owner);
    for (std::uint64_t i = 0; i < 40; ++i) {
        Tree::insert_or_assign(writer, owner, root, i * 2, i);
    }
    std::vector<std::pair<Tree::NodeRef, std::array<std::byte, sizeof(bt::detail::Node<S>)>>>
        descriptors;
    Tree::for_each_node(read, root, [&](const auto &node) {
        std::array<std::byte, sizeof(bt::detail::Node<S>)> bytes_{};
        std::memcpy(bytes_.data(), node.reference().read(tx), bytes_.size());
        descriptors.emplace_back(node.reference(), bytes_);
    });
    for (std::uint64_t i = 0; i < 40; ++i) {
        Tree::insert_or_assign(writer, owner, root, i * 2 + 1, i);
    }
    for (std::uint64_t i = 0; i < 80; i += 3) {
        Tree::erase(writer, owner, root, i);
    }
    for (const auto &[ref, bytes_] : descriptors) {
        EXPECT_EQ(std::memcmp(ref.read(tx), bytes_.data(), bytes_.size()), 0);
    }
    EXPECT_EQ(Tree::path_to(read, root, 7).size(), gb::NumberAccess::raw(root.height()));
}

template <class World> class Preparation : public ::testing::Test {};

TYPED_TEST_SUITE(Preparation, Worlds);

TYPED_TEST(Preparation, OrdinaryAllocationFailuresAndAllocationFreeReads) {
    using S = typename TypeParam::Store;
    using B = typename TypeParam::Binding;
    using Pool = bt::InternPool<B, SmallCapacity>;
    using Tree = bt::BPlusTree<B, bt::AdoptedByteKeys<B>, std::uint64_t, SmallCapacity>;
    install_probe_termination_diagnostics();
    bool reached_success = false;
    const std::string new_key = "a-new-key";
    for (std::uint64_t failure = 1; failure < 800; ++failure) {
        S store;
        typename B::State state;
        auto tx = store.begin();
        typename B::Writer writer(tx, state);
        typename Pool::Root pool;
        typename Tree::Root root;
        const auto pool_id = bt::TreeId::of(1), owner = bt::TreeId::of(2);
        for (std::uint64_t i = 0; i < 5; ++i) {
            Pool::template insert<Tree>(writer, pool_id, pool, owner, root,
                                        bytes(std::to_string(i)), i);
        }
        const auto saved_pool = pool;
        const auto saved_root = root;
        const auto saved_next = state.next;
        bool refused = false;
        begin_allocation_probe(gs::CreationOrdinal::of(failure));
        try {
            Pool::template insert<Tree>(writer, pool_id, pool, owner, root, bytes(new_key), 123);
        } catch (const std::bad_alloc &) {
            refused = true;
        } catch (const gs::AllocationRefused &error) {
            if (error.fault() != gs::AllocationFault::no_room) {
                static_cast<void>(end_allocation_probe());
                throw;
            }
            refused = true;
        }
        static_cast<void>(end_allocation_probe());
        auto read = writer.tree(owner);
        auto pool_read = writer.tree(pool_id);
        if (refused) {
            EXPECT_EQ(root, saved_root);
            EXPECT_EQ(pool, saved_pool);
            EXPECT_EQ(state.next, saved_next);
            EXPECT_FALSE(Tree::find(read, root, bytes(new_key)));
            EXPECT_FALSE(Pool::Tree::find(pool_read, pool, bytes(new_key)));
            for (std::uint64_t i = 0; i < 5; ++i) {
                EXPECT_EQ(Tree::find(read, root, bytes(std::to_string(i))).value(), i);
            }
            Pool::template insert<Tree>(writer, pool_id, pool, owner, root, bytes(new_key), 123);
        } else {
            reached_success = true;
        }
        if (reached_success) {
            // Provider diagnostics may allocate; only the quiet Plain/Shared
            // providers are used to measure scratch-free core reads.
            if constexpr (!std::same_as<S, gs::TestStore>) {
                begin_allocation_probe();
                const auto found = Tree::find(read, root, bytes(new_key));
                auto cursor = Tree::begin(read, root);
                std::uint64_t count = 0;
                while (!cursor.at_end()) {
                    static_cast<void>(cursor.key());
                    static_cast<void>(cursor.value());
                    cursor.next();
                    ++count;
                }
                const auto allocations = end_allocation_probe();
                EXPECT_EQ(gb::NumberAccess::raw(allocations), 0);
                EXPECT_EQ(found.value(), 123);
                EXPECT_EQ(count, 6);
            }
            break;
        }
    }
    EXPECT_TRUE(reached_success);
}

TEST(StoredRoots, PreparedDomainAndRootInstallationRoundTrip) {
    using S = gs::TestStore;
    using B = bt::RadixBinding<S>;
    using Tree = bt::BPlusTree<B, bt::FixedKeys<B, std::uint64_t>, std::uint64_t>;

    struct Holder {
        B::StoredState domain;
        Tree::StoredRoot tree;
    };

    // No persisted process pointers, despite semantic stored reference fields.
    static_assert(gb::StoreObject<Holder>);
    static_assert(!gb::StoreObject<Tree::Root>);
    S store;
    auto tx = store.begin();
    auto held = S::fixed_ref<Holder>::create(tx);
    B::State state;
    state = held.ref.read(tx)->domain.load(tx, state.identity);
    B::Writer writer(tx, state);
    const auto owner = bt::TreeId::of(1);
    auto read = writer.tree(owner);
    EXPECT_TRUE(held.ref.read(tx)->tree.load(read).is_empty());
    B::Mutation operation(writer);
    const auto result = Tree::prepare_insert(operation, owner, Tree::empty(), 7, 49);
    const auto scoped = Tree::staged(operation, owner);
    auto root_write =
        Tree::StoredRoot::prepare(scoped, held.object.slot(&Holder::tree), result.root);
    auto state_write =
        B::StoredState::prepare(tx, held.object.slot(&Holder::domain), operation.prepared_state());
    std::move(operation).commit();
    std::move(state_write).install();
    std::move(root_write).install();
    const auto published = store.publish(std::move(tx));
    const auto restored = held.ref.read(published)->domain.load(published, state.identity);
    B::Reader<S::published> view(published, restored, owner);
    const auto root = held.ref.read(published)->tree.load(view);
    EXPECT_EQ(Tree::find(view, root, 7).value(), 49);
}

TEST(Damage, MalformedKeysNodesCountsAndMissingFields) {
    using S = gs::TestStore;
    using B = bt::RadixBinding<S>;
    using Tree = bt::BPlusTree<B, bt::DirectByteKeys<B>, std::uint64_t>;
    for (unsigned corruption = 0; corruption < 7; ++corruption) {
        S store;
        B::State state;
        auto tx = store.begin();
        B::Writer writer(tx, state);
        Tree::Root root;
        const auto owner = bt::TreeId::of(1);
        auto read = writer.tree(owner);
        Tree::insert_or_assign(writer, owner, root, bytes("foo"), 7);
        const auto nodes = Tree::path_to(read, root, bytes("foo"));
        const auto node = nodes.front();
        if (corruption == 0) {
            auto cursor = Tree::begin(read, root);
            cursor.key_reference().write_bytes(tx).with_bytes([](std::span<std::byte> data) {
                const bt::detail::Word bad_length(std::uint64_t{999});
                std::memcpy(data.data() + 8, &bad_length, sizeof(bad_length));
            });
        } else if (corruption == 1 || corruption == 2) {
            node.reference().write(tx).with_object([&](bt::detail::Node<S> &descriptor) {
                if (corruption == 1) {
                    descriptor.policy = std::uint64_t{0};
                } else {
                    descriptor.level = std::uint64_t{999};
                }
            });
        } else {
            B::Mutation operation(writer);
            const auto first = gb::NumberAccess::raw(node.first_slot());
            if (corruption == 3) {
                operation.clear(bt::SlotId::at(first + 2));
            } else if (corruption == 4) {
                operation.set(bt::SlotId::at(first),
                              B::capture(tx, bt::detail::Word(std::uint64_t{999})));
            } else if (corruption == 5) {
                auto short_key =
                    B::Ref::allocate(tx, gb::ByteCount::bytes(1), gb::Alignment::word());
                operation.set(bt::SlotId::at(first + 2), short_key.ref);
            } else {
                operation.clear(bt::SlotId::at(first));
            }
            std::move(operation).commit();
        }
        EXPECT_THROW(Tree::find(read, root, bytes("foo")), gb::Damaged);
    }
}

TEST(Damage, InspectionRejectsEmptyDescendantBranch) {
    using S = gs::TestStore;
    using B = bt::RadixBinding<S>;
    using Tree = bt::BPlusTree<B, bt::FixedKeys<B, std::uint64_t>, std::uint64_t, SmallCapacity>;
    S store;
    B::State state;
    auto tx = store.begin();
    B::Writer writer(tx, state);
    Tree::Root root;
    const auto owner = bt::TreeId::of(1);
    const auto read = writer.tree(owner);

    Tree::for_each_node(read, root, [](const auto &) { ADD_FAILURE() << "Visited an empty tree"; });
    for (std::uint64_t key = 0; key < 10; ++key) {
        Tree::insert_or_assign(writer, owner, root, key, key);
    }
    const auto visit = [](const auto &) {};
    ASSERT_NO_THROW(Tree::for_each_node(read, root, visit));

    const auto path = Tree::path_to(read, root, 0);
    ASSERT_GE(path.size(), 3U);
    const auto &branch = path[1];
    ASSERT_GT(branch.level(), bt::Height::of(0));
    ASSERT_GT(branch.count(), bt::EntryCount::of(0));
    B::Mutation mutation(writer);
    mutation.set(branch.first_slot(), B::capture(tx, bt::detail::Word(std::uint64_t{0})));
    std::move(mutation).commit();

    EXPECT_THROW(Tree::for_each_node(read, root, visit), gb::Damaged);
}

struct LifetimeObject {
    static inline std::uint64_t created = 0;
    static inline std::uint64_t destroyed = 0;

    LifetimeObject() {
        ++created;
    }

    ~LifetimeObject() noexcept {
        ++destroyed;
    }
};

TEST(SharedBinding, RealObjectConstructionAndDestruction) {
    static_assert(gs::testing::NoVtableOrVirtualBase<LifetimeObject>);
    static_assert(!gb::StoreObject<LifetimeObject>);
    LifetimeObject::created = 0;
    LifetimeObject::destroyed = 0;
    {
        auto object = gs::testing::SharedObject<LifetimeObject>::make();
        auto retained = object.share();
        EXPECT_EQ(LifetimeObject::created, 1);
        EXPECT_EQ(LifetimeObject::destroyed, 0);
    }
    EXPECT_EQ(LifetimeObject::destroyed, 1);
}

TEST(Failures, EraseMergePreparationPreservesTreesAndRetries) {
    using S = gs::TestStore;
    using B = bt::RadixBinding<S>;
    using Tree = bt::BPlusTree<B, bt::FixedKeys<B, std::uint64_t>, std::uint64_t, SmallCapacity>;
    install_probe_termination_diagnostics();
    for (const bool host_failure : {false, true}) {
        bool success = false;
        for (std::uint64_t failure = 1; failure < 800; ++failure) {
            S store;
            B::State state;
            auto tx = store.begin();
            B::Writer writer(tx, state);
            Tree::Root root;
            const auto owner = bt::TreeId::of(1);
            for (std::uint64_t key = 0; key < 18; ++key) {
                Tree::insert_or_assign(writer, owner, root, key, key);
            }
            // A prior successful mutation has already edited owned radix paths.
            Tree::erase(writer, owner, root, 17);
            const auto saved_root = root;
            const auto saved_next = state.next;
            if (host_failure) {
                begin_allocation_probe(gs::CreationOrdinal::of(failure));
            } else {
                store.fail_creation(gs::CreationOrdinal::of(failure));
            }
            bool refused = false;
            try {
                Tree::erase(writer, owner, root, 0);
            } catch (const std::bad_alloc &) {
                refused = true;
            } catch (const gs::AllocationRefused &) {
                refused = true;
            }
            static_cast<void>(end_allocation_probe());
            store.clear_failure();
            const auto read = writer.tree(owner);
            if (refused) {
                EXPECT_EQ(root, saved_root);
                EXPECT_EQ(state.next, saved_next);
                EXPECT_EQ(Tree::find(read, root, 0).value(), 0);
                Tree::erase(writer, owner, root, 0);
            } else {
                success = true;
            }
            EXPECT_FALSE(Tree::find(read, root, 0));
            EXPECT_FALSE(Tree::find(read, root, 17));
            for (std::uint64_t key = 1; key < 17; ++key) {
                EXPECT_EQ(Tree::find(read, root, key).value(), key);
            }
            if (success) {
                break;
            }
        }
        EXPECT_TRUE(success);
    }
}

struct Record {
    static constexpr auto store_type = gs::ObjectType::named("bptrec");
    bt::detail::Word number{};
};

TEST(Values, CopiedReferencesResolveThroughSnapshotsAndNonDefaultValues) {
    using S = gs::TestStore;
    using B = bt::RadixBinding<S>;
    using Tree = bt::BPlusTree<B, bt::FixedKeys<B, std::uint64_t>, S::ref<Record>>;
    using Plain = bt::BPlusTree<B, bt::FixedKeys<B, std::uint64_t>, NonDefault>;
    S store;
    B::State state;
    auto tx = store.begin();
    B::Writer writer(tx, state);
    const auto owner = bt::TreeId::of(1);
    Tree::Root root;
    Plain::Root plain;
    const auto record =
        S::ref<Record>::create(tx, [](Record &r) { r.number = std::uint64_t{10}; }).ref;
    Tree::insert_or_assign(writer, owner, root, 1, record);
    Tree::insert_or_assign(writer, owner, root, 2, S::ref<Record>{});
    Plain::insert_or_assign(writer, bt::TreeId::of(2), plain, 1, NonDefault(17));
    const auto old_state = state;
    const auto published = store.publish(std::move(tx));
    B::Reader<S::published> old(published, old_state, owner);
    auto update = store.begin();
    B::Writer updater(update, state);
    const auto read = updater.tree(owner);
    record.write(update).slot(&Record::number).store(bt::detail::Word(std::uint64_t{20}));
    EXPECT_EQ(Tree::find(old, root, 1)->read(published).number.value(), 10);
    EXPECT_EQ(Tree::find(read, root, 1)->read(update).number.value(), 20);
    EXPECT_TRUE(Tree::find(old, root, 2)->is_null());
    const auto plain_read = updater.tree(bt::TreeId::of(2));
    EXPECT_EQ(Plain::find(plain_read, plain, 1)->word, 17);
}

TEST(Limits, OversizedKeyAndFailedSessionRefuseWithoutInstalling) {
    using S = gs::TestStore;
    using B = bt::RadixBinding<S>;
    using Pool = bt::InternPool<B>;
    S store(
        gs::AllocationLimits::bounded(gb::ByteCount::bytes(4096), gb::ByteCount::mebibytes(16)));
    B::State state;
    auto tx = store.begin();
    B::Writer writer(tx, state);
    Pool::Root pool;
    const auto owner = bt::TreeId::of(1);
    Pool::intern(writer, owner, pool, bytes("old"));
    const auto original = pool;
    const auto next = state.next;
    const std::string oversized(4096, 'x');
    try {
        Pool::intern(writer, owner, pool, bytes(oversized));
        FAIL();
    } catch (const gs::AllocationRefused &error) {
        EXPECT_EQ(error.fault(), gs::AllocationFault::too_large);
    }
    EXPECT_EQ(pool, original);
    EXPECT_EQ(state.next, next);
    B::Mutation operation(writer);
    EXPECT_THROW(Pool::prepare(operation, owner, pool, bytes(oversized)), gs::AllocationRefused);
    EXPECT_THROW(std::move(operation).commit(), bt::InvalidTreeUse);
}

TEST(Failures, LateSortedWriteRefusalPreservesRootAndCursor) {
    using S = gs::TestStore;
    using B = bt::RadixBinding<S>;
    using Tree = bt::BPlusTree<B, bt::DirectByteKeys<B>, std::uint64_t>;
    S store(
        gs::AllocationLimits::bounded(gb::ByteCount::bytes(4096), gb::ByteCount::mebibytes(16)));
    B::State state;
    auto tx = store.begin();
    B::Writer writer(tx, state);
    const auto owner = bt::TreeId::of(1);
    auto root = Tree::empty();
    Tree::insert_or_assign(writer, owner, root, bytes("100"), 100);
    const auto original = root;
    const auto saved_next = state.next;
    const auto saved_directory = state.directory;
    const auto read = writer.tree(owner);
    auto cursor = Tree::begin(read, root);

    std::vector<std::string> keys;
    for (std::uint64_t i = 200; i < 226; ++i) {
        keys.push_back(std::to_string(i));
    }
    const std::string oversized(4096, 'z');
    std::vector<std::pair<bt::KeyView, std::uint64_t>> entries;
    for (const auto &key : keys) {
        entries.emplace_back(bytes(key), 1);
    }
    entries.emplace_back(bytes(oversized), 2);
    try {
        Tree::insert_sorted(writer, owner, root, entries);
        FAIL() << "Accepted an oversized final key";
    } catch (const gs::AllocationRefused &error) {
        EXPECT_EQ(error.fault(), gs::AllocationFault::too_large);
    }
    EXPECT_EQ(root, original);
    EXPECT_EQ(state.next, saved_next);
    EXPECT_EQ(state.directory, saved_directory);
    EXPECT_EQ(cursor.value(), 100U);
    for (const auto &key : keys) {
        EXPECT_FALSE(Tree::find(read, root, bytes(key)));
    }

    entries.pop_back();
    Tree::insert_sorted(writer, owner, root, entries);
    EXPECT_THROW(cursor.value(), bt::InvalidTreeUse);
    EXPECT_EQ(gb::NumberAccess::raw(root.size()), keys.size() + 1);
    for (const auto &key : keys) {
        EXPECT_EQ(Tree::find(read, root, bytes(key)), 1U);
    }
}

template <class Capacity> static void shape_case() {
    using S = gs::PlainStore;
    using B = bt::RadixBinding<S>;
    using Tree = bt::BPlusTree<B, bt::FixedKeys<B, std::uint64_t>, std::uint64_t, Capacity>;
    S store;
    B::State state;
    auto tx = store.begin();
    B::Writer writer(tx, state);
    typename Tree::Root root;
    const auto owner = bt::TreeId::of(1);
    const auto read = writer.tree(owner);
    for (std::uint64_t i = 0; i < 513; ++i) {
        const auto key = (i * 131) % 513;
        Tree::insert_or_assign(writer, owner, root, key, key);
    }
    auto cursor = Tree::begin(read, root);
    for (std::uint64_t key = 0; key < 513; ++key) {
        ASSERT_FALSE(cursor.at_end());
        EXPECT_EQ(cursor.key(), key);
        cursor.next();
    }
    EXPECT_TRUE(cursor.at_end());
    for (std::uint64_t key = 0; key < 513; ++key) {
        EXPECT_EQ(Tree::erase(writer, owner, root, key), bt::Erasure::erased);
        if (key + 1 < 513) {
            EXPECT_EQ(Tree::begin(read, root).key(), key + 1);
        }
    }
    EXPECT_EQ(root, Tree::empty());
}

struct EvenLeaf {
    static constexpr auto leaf = bt::EntryCount::of(4);
    static constexpr auto branch = bt::EntryCount::of(5);
};

TEST(Shapes, OddEvenAndDefaultCapacities) {
    shape_case<SmallCapacity>();
    shape_case<bt::testing::TinyCapacity>();
    shape_case<EvenLeaf>();
    shape_case<bt::StandardCapacity>();
}

template <class Tree, class Context>
concept BorrowsTemporary =
    requires(const typename Tree::Root &root) { Tree::begin(std::declval<Context>(), root); };

template <class Tree, class Context>
concept AcceptsPathContext =
    requires(const typename Tree::Root &root, const typename Tree::Probe &probe) {
        Tree::path_to(std::declval<Context>(), root, probe);
    };

TEST(Contracts, InspectionPathsRequireNamedContexts) {
    using S = gs::TestStore;
    using B = bt::RadixBinding<S>;
    using Tree = bt::BPlusTree<B, bt::FixedKeys<B, std::uint64_t>, std::uint64_t, SmallCapacity>;
    using Context = B::Writer::View;
    static_assert(!AcceptsPathContext<Tree, Context>);
    static_assert(!AcceptsPathContext<Tree, const Context>);
    static_assert(AcceptsPathContext<Tree, Context &>);
    static_assert(AcceptsPathContext<Tree, const Context &>);

    S store;
    B::State state;
    auto tx = store.begin();
    B::Writer writer(tx, state);
    Tree::Root root;
    const auto owner = bt::TreeId::of(1);
    for (std::uint64_t key = 0; key < 10; ++key) {
        Tree::insert_or_assign(writer, owner, root, key, key);
    }
    const auto read = writer.tree(owner);
    const auto path = Tree::path_to(read, root, 0);
    ASSERT_EQ(path.size(), gb::NumberAccess::raw(root.height()));
    ASSERT_GT(path.size(), 1U);
    EXPECT_GT(gb::NumberAccess::raw(path.front().count()), 0U);
    EXPECT_EQ(path.back().key(bt::SlotPosition::of(0)), 0U);
}

TEST(Contracts, TemporaryContextsAndTruncatedLeafChains) {
    using S = gs::TestStore;
    using B = bt::RadixBinding<S>;
    using Tree = bt::BPlusTree<B, bt::FixedKeys<B, std::uint64_t>, std::uint64_t, SmallCapacity>;
    static_assert(!BorrowsTemporary<Tree, B::Writer::View>);
    static_assert(!gb::StoreObject<Tree::Root>);
    S store;
    B::State state;
    auto tx = store.begin();
    B::Writer writer(tx, state);
    Tree::Root root;
    const auto owner = bt::TreeId::of(1);
    auto read = writer.tree(owner);
    for (std::uint64_t key = 0; key < 10; ++key) {
        Tree::insert_or_assign(writer, owner, root, key, key);
    }
    const auto path = Tree::path_to(read, root, 0);
    B::Mutation mutation(writer);
    mutation.clear(bt::SlotId::at(gb::NumberAccess::raw(path.back().first_slot()) + 1));
    std::move(mutation).commit();
    EXPECT_THROW(Tree::for_each(read, root, [](auto, auto) {}), gb::Damaged);
}

TEST(Determinism, SameOperationsProduceIdenticalProviderImagesAndCalls) {
    using S = gs::TestStore;
    using B = bt::RadixBinding<S>;
    using Tree = bt::BPlusTree<B, bt::FixedKeys<B, std::uint64_t>, std::uint64_t, SmallCapacity>;
    const auto run = [] {
        S store;
        B::State state;
        auto tx = store.begin();
        B::Writer writer(tx, state);
        Tree::Root root;
        const auto owner = bt::TreeId::of(1);
        for (std::uint64_t key = 0; key < 15; ++key) {
            Tree::insert_or_assign(writer, owner, root, (key * 7) % 15, key);
        }
        for (std::uint64_t key = 0; key < 15; key += 2) {
            Tree::erase(writer, owner, root, key);
        }
        std::vector<std::tuple<gs::Operation, gs::ObjectType, gs::TransactionNumber>> calls;
        const auto trace = store.trace();
        for (const auto &record : trace.records) {
            calls.emplace_back(record.operation, record.type, record.transaction);
        }
        return std::pair{store.image(), calls};
    };
    const auto first = run(), second = run();
    EXPECT_EQ(first, second);
}

TEST(SortedBatch, AdoptedAndFixedKeysMatchSequentialAcrossMultiTreeMutation) {
    using S = gs::PlainStore;
    using B = bt::RadixBinding<S>;
    using Pool = bt::InternPool<B, SmallCapacity>;
    using Forward = bt::BPlusTree<B, bt::AdoptedByteKeys<B>, std::uint64_t, SmallCapacity>;
    using Reverse = bt::BPlusTree<B, bt::FixedKeys<B, std::uint64_t>, typename B::Ref, SmallCapacity>;

    S store;
    B::State state;
    auto tx = store.begin();
    B::Writer writer(tx, state);
    const auto fwd_id = bt::TreeId::of(1);
    const auto rev_id = bt::TreeId::of(2);
    auto fwd_root = Forward::empty();
    auto rev_root = Reverse::empty();

    // Seed a few existing entries first so the batch exercises non-empty trees, interleaving,
    // overwrites, and multiple leaf splits.
    std::vector<std::pair<std::string, std::uint64_t>> expected;
    for (std::uint64_t i = 0; i < 12; ++i) {
        const auto text = "key-" + std::to_string(1000 + i * 10);
        B::Mutation op(writer);
        const auto canon = Pool::prepare_unpooled(op, bytes(text));
        const auto fwd = Forward::prepare_insert(op, fwd_id, fwd_root, canon, i + 1);
        const auto rev = Reverse::prepare_insert(op, rev_id, rev_root, i + 1, canon.reference(op));
        std::move(op).commit();
        fwd_root = fwd.root;
        rev_root = rev.root;
        expected.emplace_back(text, i + 1);
    }

    // Batch-insert 120 new entries in one Mutation (forward sorted by bytes, reverse by ID).
    std::vector<std::pair<std::string, std::uint64_t>> batch_data;
    for (std::uint64_t i = 0; i < 120; ++i) {
        // Interleave keys between existing seeded entries and past the right edge.
        const auto key_num = 1005 + i * 2;
        const auto text = "key-" + std::to_string(key_num);
        const auto id = 13 + i;
        batch_data.emplace_back(text, id);
        expected.emplace_back(text, id);
    }
    {
        B::Mutation op(writer);
        std::vector<std::pair<bt::CanonicalKey<B>, std::uint64_t>> fwd_entries;
        std::vector<std::pair<std::uint64_t, typename B::Ref>> rev_entries;
        fwd_entries.reserve(batch_data.size());
        rev_entries.reserve(batch_data.size());
        for (const auto &[text, id] : batch_data) {
            const auto canon = Pool::prepare_unpooled(op, bytes(text));
            fwd_entries.emplace_back(canon, id);
            rev_entries.emplace_back(id, canon.reference(op));
        }
        const auto next_fwd = Forward::prepare_sorted_batch(op, fwd_id, fwd_root, fwd_entries);
        const auto next_rev = Reverse::prepare_sorted_batch(op, rev_id, rev_root, rev_entries);
        std::move(op).commit();
        fwd_root = next_fwd;
        rev_root = next_rev;
    }

    const auto fwd_read = writer.tree(fwd_id);
    const auto rev_read = writer.tree(rev_id);
    EXPECT_EQ(gb::NumberAccess::raw(fwd_root.size()), expected.size());
    EXPECT_EQ(gb::NumberAccess::raw(rev_root.size()), expected.size());
    for (const auto &[text, id] : expected) {
        EXPECT_EQ(Forward::find(fwd_read, fwd_root, bytes(text)), id);
        const auto ref = Reverse::find(rev_read, rev_root, id);
        ASSERT_TRUE(ref.has_value());
        EXPECT_EQ(bt::DirectByteKeys<B>::view(rev_read, *ref).size(), text.size());
        EXPECT_EQ(std::memcmp(bt::DirectByteKeys<B>::view(rev_read, *ref).data(), text.data(),
                              text.size()),
                  0);
    }
}
