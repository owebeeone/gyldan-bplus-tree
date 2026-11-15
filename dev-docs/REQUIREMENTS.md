# gyldan-bplus-tree: requirements

Status: 16 November 2026. Requirements, with proposed interfaces. A signature
marked *proposed* is a starting point, not a decision.

## Purpose

gyldan-bplus-tree is an ordered map: a copy-on-write B+ tree whose nodes live
in a store. It is the structure a database keeps its sorted tables in, and the
one an index is scanned through.

## Where it sits

- **Uses:** [gyldan-store](../../gyldan-store/dev-docs/REQUIREMENTS.md), and
  [gyldan-base](../../gyldan-base/dev-docs/REQUIREMENTS.md) directly, for
  typed numbers, byte counts, the plain-value rule, the numbers with a fixed
  byte order and the shared error. Nothing else of gyldan.
- **Used by:** [gyldan-engine](../../gyldan-engine/dev-docs/REQUIREMENTS.md).
  See [the repository map](../../dev-docs/repo-map.md).
- **Rules for the code:**
  [C++ coding standards](../../dev-docs/CPP_CODING_STANDARDS.md).

## Requirements

### Written against a store

- **BPT-1.** The tree takes the store as a template parameter and takes its
  pointer types from it. It names no particular pointer, table, segment or
  generation.
- **BPT-2.** The tree, and every test of it, builds and runs with gyldan-store
  and gyldan-base alone. Its tests use the plain store and the test store.
- **BPT-3.** Every operation takes the transaction it is done in. A read
  takes a published transaction or the open one; a change takes the open one.
- **BPT-4.** A node is a copied object of the store. A node refers to its
  children, and a leaf to the next leaf, by the store's reference. A branch
  holds one kind of stored reference for a child, and a root one kind for its
  top node. The tree reads what such a reference names as a leaf or as a
  branch by the level it is at, through the reference's named change of type
  (STORE-9).
- **BPT-5.** A tree is reached from its root value: the top node, the height
  and the number of entries. The owner keeps the root. Every operation that
  changes the tree returns the new root for the owner to store.
- **BPT-6.** A root value says whether its tree is empty, and gives its height
  and its number of entries. Two root values are equal exactly when the top
  node, the height and the number of entries are the same.
- **BPT-7.** A root is kept inside an owner's object as a stored root. A
  stored root in zero-filled memory is the empty tree, so a newly created
  owner holds an empty tree without initialising it.
- **BPT-8.** A tree's leaves and branches carry object types named by its key
  policy. A checking store therefore refuses a root read as a tree of another
  key policy.
- **BPT-9.** Every number the tree keeps in a node, a stored root or a stored
  key (a count, a height, a length) is held in gyldan-base's numbers with a
  fixed byte order, which is big-endian (BASE-40). Nothing the tree stores
  records a byte order. A caller's fixed-size key and plain value are held as
  the bytes the caller gives.

### Behaviour

- **BPT-10.** It maps keys to values, in key order, with one value per key.
- **BPT-11.** It offers: find a key; the first entry at or after a key; the
  first entry; stepping to the next entry; visiting every entry; the number
  of entries; inserting or replacing an entry; and erasing an entry.
- **BPT-12.** A range scan follows the leaves in order without going back to
  the root for each one.
- **BPT-13.** Erasing removes a key from the transaction being built. A key
  erased in one transaction is not found in it or in any later one. Earlier
  published transactions still hold it.
- **BPT-14.** A published transaction reads the tree as it was when that
  transaction was published, however many changes follow.
- **BPT-15.** What becomes of a leaf that erasing leaves empty or nearly
  empty, and of the links to it, follows open decision 1. Scans stay correct
  and a tree that shrinks does not keep its size.
- **BPT-16.** A cursor that has passed the last entry is at the end. Asking a
  cursor at the end for its key or its value, or stepping it, is refused with
  a named error.
- **BPT-17.** A cursor, and every key it gives, stays valid for as long as its
  published transaction is held. In the open transaction they stay valid only
  until the next change to the tree. Making a cursor from a temporary
  transaction does not compile.
- **BPT-18.** For tests, the tree offers a walk over its nodes: every node
  with its level, parents first; and the nodes from the top to the leaf that
  holds, or would hold, a key. A node's keys, separators and links can be read
  through the walk.
- **BPT-19.** Order means the key policy's order. Under a descending
  comparison, the first entry at or after a key is the first whose key is not
  greater than it.

### Keys and values

- **BPT-20.** Keys follow a key policy given as a template parameter. The
  policy says what a caller's key is, what a node holds for it, and how the
  two compare.
- **BPT-21.** Two key policies are supplied: fixed-size keys with a comparison
  the caller gives, and byte-string keys compared as unsigned bytes, shorter
  prefix first. A byte-string key may be of any length the store can hold as
  one fixed object (BPT-42).
- **BPT-22.** A byte-string key longer than the policy's inline size is a long
  key. The node holds its length and its first inline bytes; the whole key is
  in a fixed object of the store, written once in the transaction that
  inserts the key and never changed. A comparison follows it through the
  transaction.
- **BPT-23.** Every comparison the tree makes is between a caller's key and a
  stored key. It never compares two stored keys.
- **BPT-24.** A value is of a fixed size. It is plain data, or a reference of
  the same store: to a copied object or to a fixed object. That is what
  gyldan-store lets a structure hold (STORE-16).
- **BPT-25.** A byte-string key no longer than the inline size is held whole
  in the node. Nothing is written outside the node for it.
- **BPT-26.** The inline size is a parameter of the byte-string policy: a
  nonzero multiple of eight bytes, 32 by default. Any other size is refused at
  compile time. Tests set it small, so that most of their keys are long.
- **BPT-27.** A value that is a reference is held in the node in the
  reference's stored form. It is given to the tree, and read back from it, in
  the runtime form. A null reference is a value like any other (STORE-17).
- **BPT-28.** The fixed-size policy takes a comparison that has no state and
  is made afresh for each use. The default is ascending. Keys the comparison
  holds equivalent are one key.
- **BPT-29.** A fixed-size key needs no default constructor, so a typed number
  is a key.

### Cost

- **BPT-30.** Changing an entry in a leaf that has room copies that leaf and
  nothing else: not its parent, not its neighbours, not the root.
- **BPT-31.** A parent is copied only when a child splits or is removed. The
  root value changes only when the top node changes or the number of entries
  changes.
- **BPT-32.** The number of entries a node holds is a parameter, so that tests
  can use tiny nodes and reach every split and merge at small sizes.
- **BPT-33.** For the same sequence of operations the tree makes the same
  calls to the store.
- **BPT-34.** A comparison with a long key reads the key's fixed object only
  when the bytes held in the node tie and both keys continue past them. A
  comparison with a short key reads nothing outside the node.
- **BPT-35.** Replacing the value of an existing key writes no key object: the
  policy's stored form of a key is made only when a key is inserted. Copying
  or splitting a node, or using a key as a separator, copies what the node
  holds for the key and shares the key's fixed object.
- **BPT-36.** A node is copied at most once in a transaction. Replacing values
  in a leaf the transaction has already copied copies nothing and creates
  nothing.

### Limits

- **BPT-40.** A tree belongs to one root. Two roots never share nodes. Making
  a second tree from a first means building it.
- **BPT-41.** A key, a stored key or a value that needs a stricter alignment
  than a word of eight bytes is refused at compile time. This is the
  plain-value rule of gyldan-base (BASE-50).
- **BPT-42.** A key the store cannot hold as one fixed object is refused: the
  store's named refusal of the allocation, `too_large` (STORE-29), reaches
  the caller, and the insert leaves the tree as it was. A key is refused for
  its length in no other case.
- **BPT-43.** The capacity of BPT-32 is given separately for leaves (entries)
  and for branches (children), and is 64 for each by default. A leaf of fewer
  than two entries, or a branch of fewer than three children, is refused at
  compile time.

### Damaged contents

Stored bytes that are not what the tree wrote are refused with the shared
error of gyldan-base (BASE-61), each with one of its named reasons (BASE-63).

- **BPT-50.** A stored byte-string key whose length, reference and key object
  do not agree is refused as damaged, when it is compared and when it is read
  back. The cases are: a long length with no key object; a short length with
  one; a reference to something that is not a key object; and a key object of
  another length. A key object that does not start with the node's inline
  bytes is refused when the key is read back.
- **BPT-51.** A leaf that records more entries than its capacity, or a branch
  that records more children than its capacity or fewer than a branch can
  have, is refused as damaged. A branch has at least two children unless the
  answer to open decision 1 says otherwise.
- **BPT-52.** A stored root whose parts disagree is refused as damaged when it
  is read: no top node with a height or with entries, or a top node with no
  height. A top node with no entries is refused too, unless the answer to
  open decision 1 leaves an emptied tree with a node.

### Tests another repository runs

- **BPT-60.** The test of the tree against a model in memory is supplied in a
  form another repository can run on a store of its own. It is a typed test
  over worlds (TEST-2). A world names a store that offers copied objects, and
  how a transaction on it is opened, published, abandoned and held.
- **BPT-61.** That test asks nothing of a store beyond gyldan-store's
  definition and those four calls. It uses no counts and nothing else that
  only the test store has.

## Interface (proposed)

Namespace `gyldan::bplus_tree`. `S` is the store, `tx` a transaction.

```cpp
class EntryCount;       // typed number: zero(), next()
class Height;           // typed number: none() for the empty tree, leaf(), above()
class LeafEntries;      // typed number: the most entries a leaf holds
class BranchChildren;   // typed number: the most children a branch has

class NodeCapacity {    // BPT-32, BPT-43; a template argument
public:
    static constexpr NodeCapacity standard() noexcept;                  // 64 and 64
    static constexpr NodeCapacity of(LeafEntries, BranchChildren);      // at least 2 and at least 3
};

// What a tree holds as a value (BPT-24, BPT-27, BPT-41) is gyldan-store's
// store::HeldValue: plain data, or S::ref<T> or S::fixed_ref<T>. `Value` names
// the runtime form. A node holds it as store::Held<S, Value>. The tree defines
// no concept of its own for it.
template<class S, class KeyPolicy, store::HeldValue<S> Value, NodeCapacity Capacity = NodeCapacity::standard()>
class BPlusTree {
public:
    class Root;            // top node, height, number of entries; copies freely
    class StoredRoot;      // its form inside an object: get(), assign(tx, root); zero-filled is empty (BPT-7)
    class Cursor;          // one position in one transaction
    class Node;            // one node, for tests (BPT-18): its keys, separators and links

    using Given = typename KeyPolicy::given;     // the key a caller gives
    using View  = typename KeyPolicy::view;      // the key a cursor gives back

    static Root empty() noexcept;

    // Reads: Transaction is S::published or S::transaction. A cursor refers to
    // its transaction; begin and lower_bound do not compile for a temporary one.
    template<class Transaction> static std::optional<Value> find(const Transaction&, const Root&, const Given&);
    template<class Transaction> static Cursor begin(const Transaction&, const Root&);
    template<class Transaction> static Cursor lower_bound(const Transaction&, const Root&, const Given&);
    template<class Transaction, class Visit> static void for_each(const Transaction&, const Root&, Visit&&);
    static EntryCount size(const Root&) noexcept;

    // Changes: only in the open transaction. Each returns the new root.
    static Inserted insert_or_assign(typename S::transaction&, const Root&, const Given&, const Value&);
    static Erased   erase(typename S::transaction&, const Root&, const Given&);

    // For tests (BPT-18). visit(Node, Height level), parents first.
    template<class Transaction, class Visit> static void for_each_node(const Transaction&, const Root&, Visit&&);
    template<class Transaction> static std::vector<Node> path_to(const Transaction&, const Root&, const Given&);
};

class Root {                                                      // BPT-6
public:
    bool is_empty() const noexcept;
    Height height() const noexcept;
    EntryCount size() const noexcept;
    friend bool operator==(const Root&, const Root&) noexcept;
};

enum class Insertion { inserted, assigned };
enum class Erasure   { erased, absent };
struct Inserted { Root root; Insertion insertion; };
struct Erased   { Root root; Erasure erasure; };

class Cursor {
public:
    bool at_end() const noexcept;
    View key() const;        // refused at the end (BPT-16)
    Value value() const;     // plain data by copy; a reference in its runtime form
    void next();             // refused at the end
};

enum class CursorFault { at_end };
class InvalidCursor : public std::logic_error {
public:
    CursorFault fault() const noexcept;
};
```

A key policy supplies:

```cpp
struct KeyPolicy {
    using given  = /* the key a caller gives */;
    using stored = /* the fixed-size form a node holds; plain data */;
    using view   = /* the key a cursor gives back */;

    static constexpr store::ObjectType leaf_type   = /* the type of this tree's leaves */;
    static constexpr store::ObjectType branch_type = /* and of its branches (BPT-8) */;

    template<class Transaction>
    static std::strong_ordering order(const Transaction&, const given&, const stored&);
    static stored keep(typename S::transaction&, const given&);      // called only on insertion
    template<class Transaction>
    static view view_of(const Transaction&, const stored&);
};
```

The two supplied policies are `FixedKeys<Key, Compare = std::less<Key>>` and
`ByteKeys<Inline = InlineBytes::standard()>`:

```cpp
class InlineBytes {     // the leading bytes of a key a node holds (BPT-26); a template argument
public:
    static constexpr InlineBytes standard() noexcept;       // 32
    static constexpr InlineBytes of(base::ByteCount);       // a nonzero multiple of eight
};
```

Damaged contents are refused with `base::Damaged` and one of its reasons:

| Reason | What the tree found |
| --- | --- |
| `inconsistent` | A stored key whose length and key object disagree; a key object of another length; a key object that does not start with the node's inline bytes; a stored root whose parts disagree |
| `unknown_kind` | A reference that does not lead to a key object |
| `invalid_value` | A node with an impossible count |

The model test of BPT-60 is a header among this repository's tests:

```cpp
namespace gyldan::bplus_tree::model_test {

// What the test asks of a world: `World::store`, a store::CopyingStore, and a
// way to open, publish, abandon and hold a transaction on it, as the plain
// store of gyldan-store offers one: begin(), publish(transaction&&),
// abandon(transaction&&) and latest().
template<class World> concept TreeWorld = /* ... */;

template<TreeWorld World> class TreeAgainstModel;     // a typed test suite over worlds (TEST-2)

}
```

## Tests required

All on the plain store and the test store.

- Against `std::map`, for long random sequences of insert, replace and erase,
  with tiny nodes, checking every published transaction still reads what it
  held. The same test at the default node size, and for byte-string keys at
  the default inline size as well as a small one. This is the model test of
  BPT-60: it is written over a world, and is run here in a world for each of
  the two stores.
- BPT-61: the model test builds in a world whose store offers the store's
  definition and the four calls, and nothing more.
- BPT-4, on the test store, which refuses a read as a type the object is not:
  in a tree of three levels and more, every child and every top node is read
  as what it is, through finds, scans, inserts and erases.
- BPT-9: a stored root and a node that hold known numbers have them in their
  bytes most significant first.
- The shape, after every transaction, through the walk of BPT-18: keys within
  their separators, all leaves at one depth, the leaf links in key order and
  ending, and the root's count equal to the entries held. For byte-string
  keys also: short keys whole in the node, long keys in key objects.
- Splits and merges at every height, and erasing down to empty and building
  up again.
- Scans from every position after erasures, including across leaves that
  were emptied.
- An empty tree: find gives none; the first-entry cursor and a cursor at or
  after any key are at the end; BPT-16 is refused. In a tree with entries, a
  scan from past the last key is at the end.
- Runs of strictly ascending and of strictly descending inserts, across
  several transactions.
- Byte-string keys from empty to several thousand bytes, many sharing long
  prefixes.
- The order of byte-string keys at its edges: the empty key; a key and the
  longer keys it is a prefix of; keys at, and either side of, the inline
  size; bytes of 0x80 and above; embedded zero bytes; and long keys that
  share thousands of leading bytes before they differ or end.
- The fixed-size policy with a typed-number key, and with a descending
  comparison, including BPT-19.
- A tree whose value is a reference to a copied object, and one whose value
  is a reference to a fixed object: each is read back equal to what was set,
  in every published transaction, a null reference included.
- Cost, using the test store's counts: BPT-30 and BPT-31 hold exactly.
- BPT-34 and BPT-35, using the test store's counts: a key object is written
  only for a long key, once; it is read only on a tie; replacing a value
  writes none.
- BPT-36, using the test store's counts: after a leaf's first change in a
  transaction, replacing values in it copies nothing and creates nothing.
- The open transaction finds and scans its own changes at once, including
  long keys whose bytes it has just written, and no published transaction
  sees them.
- An abandoned transaction's inserts and erases, and the key objects of its
  long keys, are seen by no one, and the next transaction changes the tree as
  published.
- A tree kept in a stored root inside an owner object, across several
  transactions; the owner is created with its stored root left zero-filled
  (BPT-7).
- A failed creation at each point of an insert and an erase leaves the tree
  as it was. A key longer than the largest size the test store was given is
  refused with the store's `too_large` and leaves the tree as it was
  (BPT-42).
- Every case of BPT-50 to BPT-52 is refused with its reason.
- The compile-time refusals of BPT-17, BPT-26, BPT-41 and BPT-43.
- BPT-33: the same operations twice give the same calls.

## Out of scope

- Encoding values into byte-string keys:
  [gyldan-key-encoding](../../gyldan-key-encoding/dev-docs/REQUIREMENTS.md).
- Deciding what an index holds.
- Sharing a tree between two tiers or two databases.

## Settled choices

Choices that need no further decision.

- **A leaf links forwards only.** A scan in descending order uses descending
  keys.

## Open decisions

1. **What happens to an underfull leaf** (BPT-15): merge with a neighbour,
   borrow from one, or leave it and skip empty leaves in scans. The answer
   also settles the fewest children a branch can have (BPT-51) and whether an
   emptied tree keeps a node (BPT-52).
