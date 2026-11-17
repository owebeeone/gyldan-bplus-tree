#include <gyldan/bplus_tree/bplus_tree.h>
#include <gyldan/bplus_tree/testing/shared_binding.h>

bool other_translation_unit() {
    using B = gyldan::bplus_tree::testing::SharedBinding;
    using Tree = gyldan::bplus_tree::BPlusTree<B, gyldan::bplus_tree::FixedKeys<B, std::uint64_t>,
                                               std::uint64_t>;
    return Tree::empty().is_empty();
}
