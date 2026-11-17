#include <gyldan/bplus_tree/bplus_tree.h>
#include <gyldan/bplus_tree/radix_binding.h>
#include <gyldan/store/plain_store.h>

int main() {
    using S = gyldan::store::PlainStore;
    using B = gyldan::bplus_tree::RadixBinding<S>;
    using Tree = gyldan::bplus_tree::BPlusTree<B, gyldan::bplus_tree::FixedKeys<B, std::uint64_t>,
                                               std::uint64_t>;
    S store;
    B::State state;
    auto tx = store.begin();
    B::Writer writer(tx, state);
    Tree::Root root;
    const auto owner = gyldan::bplus_tree::TreeId::of(1);
    Tree::insert_or_assign(writer, owner, root, 7, 49);
    const auto read = writer.tree(owner);
    return Tree::find(read, root, 7).value() == 49 ? 0 : 1;
}
