#pragma once
#include <map>
#include <random>
#include <gtest/gtest.h>
#include <gyldan/bplus_tree/bplus_tree.h>

namespace gyldan::bplus_tree::testing {
struct TinyCapacity {
    static constexpr auto leaf = EntryCount::of(3);
    static constexpr auto branch = EntryCount::of(4);
};

// Exported world protocol: Store, Binding, begin/publish/abandon/latest are the
// provider's public operations. No counters, diagnostics or concrete pointers.
template <class World> class OrderedModel : public ::testing::Test {};

TYPED_TEST_SUITE_P(OrderedModel);

TYPED_TEST_P(OrderedModel, ModelSnapshotsEraseAndRebuild) {
    using B = typename TypeParam::Binding;
    using S = typename TypeParam::Store;
    using Tree = BPlusTree<B, FixedKeys<B, std::uint64_t>, std::uint64_t, TinyCapacity>;
    S store;
    typename B::State state;
    auto root = Tree::empty();
    const auto owner = TreeId::of(1);
    std::map<std::uint64_t, std::uint64_t> model;
    std::mt19937_64 random(0xb1234567);
    const auto verify = [&](const auto &read, const auto &expected_root, const auto &expected) {
        EXPECT_EQ(base::NumberAccess::raw(expected_root.size()), expected.size());
        auto cursor = Tree::begin(read, expected_root);
        for (const auto &[key, value] : expected) {
            ASSERT_FALSE(cursor.at_end());
            EXPECT_EQ(cursor.key(), key);
            EXPECT_EQ(cursor.value(), value);
            cursor.next();
        }
        EXPECT_TRUE(cursor.at_end());
        for (std::uint64_t key = 0; key <= 128; ++key) {
            auto actual = Tree::lower_bound(read, expected_root, key);
            const auto at = expected.lower_bound(key);
            ASSERT_EQ(actual.at_end(), at == expected.end());
            if (at != expected.end()) {
                EXPECT_EQ(actual.key(), at->first);
                EXPECT_EQ(actual.value(), at->second);
            }
        }
    };
    for (std::uint64_t batch = 0; batch < 12; ++batch) {
        const auto old_view = store.latest();
        const auto old_state = state;
        const auto old_root = root;
        const auto old_model = model;
        auto tx = store.begin();
        typename B::Writer writer(tx, state);
        auto read = writer.tree(owner);
        for (std::uint64_t step = 0; step < 64; ++step) {
            const auto key = random() % 128;
            if (random() % 3 != 0) {
                const auto value = random();
                const bool existed = model.contains(key);
                EXPECT_EQ(Tree::insert_or_assign(writer, owner, root, key, value),
                          existed ? Insertion::assigned : Insertion::inserted);
                model.insert_or_assign(key, value);
            } else {
                const bool existed = model.erase(key) != 0;
                EXPECT_EQ(Tree::erase(writer, owner, root, key),
                          existed ? Erasure::erased : Erasure::absent);
            }
            verify(read, root, model);
        }
        store.publish(std::move(tx));
        typename B::template Reader<typename S::published> old(old_view, old_state, owner);
        verify(old, old_root, old_model);
    }
    auto tx = store.begin();
    typename B::Writer writer(tx, state);
    auto read = writer.tree(owner);
    while (!model.empty()) {
        auto at = model.begin();
        std::advance(at, static_cast<std::ptrdiff_t>(random() % model.size()));
        const auto key = at->first;
        model.erase(at);
        EXPECT_EQ(Tree::erase(writer, owner, root, key), Erasure::erased);
        verify(read, root, model);
    }
    EXPECT_EQ(root, Tree::empty());
    for (std::uint64_t key = 0; key < 150; ++key) {
        Tree::insert_or_assign(writer, owner, root, key, key);
    }
    for (std::uint64_t key = 150; key > 0; --key) {
        EXPECT_EQ(Tree::erase(writer, owner, root, key - 1), Erasure::erased);
    }
    EXPECT_EQ(root, Tree::empty());
}

REGISTER_TYPED_TEST_SUITE_P(OrderedModel, ModelSnapshotsEraseAndRebuild);
} // namespace gyldan::bplus_tree::testing
