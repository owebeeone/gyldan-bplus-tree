# gyldan-bplus-tree: requirements

Status: 16 November 2026. Requirements, with proposed interfaces. A signature
marked *proposed* is a starting point for review, not a decision.

## Purpose

gyldan-bplus-tree is an ordered map: a copy-on-write B+ tree whose nodes live
in a store. It is the structure a database keeps its sorted tables in, and the
one an index is scanned through.

## Where it sits

- **Uses:** [gyldan-store](../../gyldan-store/dev-docs/REQUIREMENTS.md), and
  nothing else of gyldan.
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
  alone. Its tests use the plain store and the test store.
- **BPT-3.** Every operation takes the transaction it is done in. A read
  takes a published transaction or the open one; a change takes the open one.
- **BPT-4.** A node is a copied object of the store. A node refers to its
  children, and a leaf to the next leaf, by the store's reference.
- **BPT-5.** A tree is reached from its root value: the top node, the height
  and the number of entries. The owner keeps the root. Every operation that
  changes the tree returns the new root for the owner to store.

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
- **BPT-15.** The design states what becomes of a leaf that erasing leaves
  empty or nearly empty, and of the links to it, so that scans stay correct
  and a tree that shrinks does not keep its size.

### Keys and values

- **BPT-20.** Keys follow a key policy given as a template parameter. The
  policy says what a caller's key is, what a node holds for it, and how the
  two compare.
- **BPT-21.** Two key policies are supplied: fixed-size keys with a comparison
  the caller gives, and byte-string keys of any length compared as unsigned
  bytes, shorter prefix first.
- **BPT-22.** A long byte-string key keeps its bytes in a fixed object of the
  store, written once. A comparison follows it through the transaction.
- **BPT-23.** Every comparison the tree makes is between a caller's key and a
  stored key. It never compares two stored keys.
- **BPT-24.** A value is plain data of a fixed size.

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

### Limits

- **BPT-40.** A tree belongs to one root. Two roots never share nodes. Making
  a second tree from a first means building it.

## Interface (proposed)

Namespace `gyldan::bplus_tree`. `S` is the store, `tx` a transaction.

```cpp
template<class S, class KeyPolicy, base::PlainValue Value, NodeCapacity Capacity = NodeCapacity::standard()>
class BPlusTree {
public:
    class Root;            // top node, height, number of entries; copies freely
    class StoredRoot;      // its form inside an object: get(), assign(tx, root)
    class Cursor;          // one position in one transaction

    using Given = typename KeyPolicy::given;     // the key a caller gives
    using View  = typename KeyPolicy::view;      // the key a cursor gives back

    static Root empty() noexcept;

    // Reads: Transaction is S::published or S::transaction.
    template<class Transaction> static std::optional<Value> find(const Transaction&, const Root&, const Given&);
    template<class Transaction> static Cursor begin(const Transaction&, const Root&);
    template<class Transaction> static Cursor lower_bound(const Transaction&, const Root&, const Given&);
    template<class Transaction, class Visit> static void for_each(const Transaction&, const Root&, Visit&&);
    static EntryCount size(const Root&) noexcept;

    // Changes: only in the open transaction. Each returns the new root.
    static Inserted insert_or_assign(typename S::transaction&, const Root&, const Given&, const Value&);
    static Erased   erase(typename S::transaction&, const Root&, const Given&);
};

enum class Insertion { inserted, assigned };
enum class Erasure   { erased, absent };
struct Inserted { Root root; Insertion insertion; };
struct Erased   { Root root; Erasure erasure; };

class Cursor {
public:
    bool at_end() const noexcept;
    View key() const;
    const Value& value() const;
    void next();
};
```

A key policy supplies:

```cpp
struct KeyPolicy {
    using given  = /* the key a caller gives */;
    using stored = /* the fixed-size form a node holds; plain data */;
    using view   = /* the key a cursor gives back */;

    template<class Transaction>
    static std::strong_ordering order(const Transaction&, const given&, const stored&);
    static stored keep(typename S::transaction&, const given&);      // called only on insertion
    template<class Transaction>
    static view view_of(const Transaction&, const stored&);
};
```

The two supplied policies are `FixedKeys<Key, Compare>` and `ByteKeys`.

## Tests required

All on the plain store and the test store.

- Against `std::map`, for long random sequences of insert, replace and erase,
  with tiny nodes, checking every published transaction still reads what it
  held.
- Splits and merges at every height, and erasing down to empty and building
  up again.
- Scans from every position after erasures, including across leaves that
  were emptied.
- Byte-string keys from empty to several thousand bytes, many sharing long
  prefixes.
- Cost, using the test store's counts: BPT-30 and BPT-31 hold exactly.
- A failed creation at each point of an insert and an erase leaves the tree
  as it was.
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
   borrow from one, or leave it and skip empty leaves in scans.
