#include <gyldan/bplus_tree/intern_pool.h>
#include <gyldan/bplus_tree/testing/shared_binding.h>
bool other_translation_unit();

int main() {
    using B = gyldan::bplus_tree::testing::SharedBinding;
    using Pool = gyldan::bplus_tree::InternPool<B>;
    using Tree =
        gyldan::bplus_tree::BPlusTree<B, gyldan::bplus_tree::AdoptedByteKeys<B>, std::uint64_t>;
    B::Store store;
    B::State state;
    auto tx = store.begin();
    B::Writer writer(tx, state);
    Pool::Root pool;
    Tree::Root tree;
    const auto pool_id = gyldan::bplus_tree::TreeId::of(1);
    const auto tree_id = gyldan::bplus_tree::TreeId::of(2);
    Pool::insert<Tree>(writer, pool_id, pool, tree_id, tree, {}, 42);
    const auto read = writer.tree(tree_id);
    return Tree::find(read, tree, {}).value() == 42 && other_translation_unit() ? 0 : 1;
}
