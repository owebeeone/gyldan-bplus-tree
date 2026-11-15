# gyldan-bplus-tree design

Status: 16 November 2026. Implementation design, not an implemented or measured
tree. [Requirements](REQUIREMENTS.md) are authoritative. API spellings below
are proposals; the chosen algorithms are local design decisions. Shared
semantics follow the [dependency contracts](../../dev-docs/DEPENDENCY_CONTRACTS.md)
and [authoring brief](../../dev-docs/DESIGN_BRIEF.md).

## Responsibility and boundary

This repository implements an ordered, unique-key map over a caller-supplied
copying store. It owns tree shape, routing fences, leaf links, key policies,
cursors and structural updates. Its production dependency is **gyldan-store
only**. It obtains references, transaction types, semantic byte types and the
base plain-value/store-object constraints through that dependency's contract.
It never names an object table, segment, generation, file or database concept.

An implementation agent may add this repository's headers, focused build
integration and tests. It must agree a missing store capability with that
provider, rather than implement one here or edit a dependency. Tests use the
plain and checking stores and GoogleTest; optional workspace test helpers must
not be required to instantiate the tree with gyldan-store alone.

The owner, initially gyldan-engine, keeps the root and commits transactions.
Encoding model values as ordered bytes belongs to gyldan-key-encoding and its
engine adapter. The tree does not know either component. Backwards leaf links,
physical reclamation, storage publication, multi-root node sharing and an index
planner are excluded. Erase is included in the first implementation.

## Store and caller contracts

The store must meet `CopyingStore`: runtime and stored references to copied
nodes, fixed allocations for long keys, published/open transaction reads,
first-write copying and transaction-aware assignment. The detailed definition
belongs to [gyldan-store](../../gyldan-store/dev-docs/DESIGN.md).

Every operation that accesses an object receives its transaction. `size(root)`
is a pure inspection of a runtime root value and therefore needs no store
access. A stored root is read/assigned through its owning object's transaction.
Use the provider's checked read/write leases in implementation; the raw
references in the requirements' proposed signatures are illustrative, not a
permission to retain an unchecked address across mutations or transactions.

The provider must support the following preparation/install division:

1. All reads, ownership/type checks, fixed allocations, new-node creations and
   requests for writable node copies may fail and take place during preparation.
2. Assigning or clearing a stored reference in an already validated,
   transaction-owned node, and writing its prepared scalar fields, allocates
   nothing and cannot fail for valid prepared inputs.
3. Semantic field cloning uses runtime values and transaction-aware assignment.
   It never invokes a deleted copy operation on a stored reference or blindly
   copies an object whose stored words need rebasing.

No store savepoint is assumed. The tree does not call copied-object `remove`
when it detaches a node: old snapshots retain their nodes, and reclaiming
unreachable allocations is outside this first store design. The live tree's
reachable node count shrinks even though allocated storage is retained.

Before calling a mutation, an owner that keeps `StoredRoot` inside a copied
object obtains writable access to that holder. Installing the returned root
then cannot allocate. Otherwise a later root-installation failure requires the
owner to abandon the whole transaction. A successful mutation always returns
the root the owner must keep; silently continuing with the old root is invalid.

### Roots and independent trees

`Root` is a runtime value containing the top-node reference, `Height` and
`EntryCount`. Empty means a null top, zero height and zero count. A nonempty
leaf root has height one. `StoredRoot` stores those meanings in canonical
stored fields and offers transaction-aware assignment, not native assignment.

A root value is meaningful together with the transaction that resolves its
references. Copying a root to preserve a published view is legitimate; copying
it does not create an independently mutable second tree. Two separately owned
trees must be built separately and share no nodes (BPT-40). The checking suite
tracks root-owner tokens in runtime test metadata to expose accidental sharing.

## Public operations and lifetimes

The operation set remains the proposed one in the requirements:

| Operation | Result and behavior |
| --- | --- |
| `empty`, `size` | Construct an empty root; inspect the root's typed count. |
| `find(tx, root, key)` | Optional copied fixed-size value; absence is a normal result. |
| `begin`, `lower_bound` | Cursor at the first entry, first entry not below the given key, or end. |
| `for_each` | One forward cursor traversal; stops if the visitor throws, without changing the tree. |
| `insert_or_assign` | New root plus named `inserted` or `assigned` result. Assignment preserves count. |
| `erase` | New root plus named `erased` or `absent` result. Absence performs no write. |

The cursor borrows a transaction that must outlive it. It holds a leaf reference
and typed slot index, not a naked persistent address or a path back to the root.
Its current read lease bounds `key()`/`value()` views; a view is invalid after
advancing or destroying the cursor. A cursor in a published transaction stays
valid across later publications. Any mutation in its open transaction invalidates
that transaction's existing cursors and borrowed key/value views. Tests and the
checking binding detect use after invalidation; users who need stability use a
published transaction. The proposed `const Value&` can become a lease-backed
view without changing these semantics.

Routine absence and end-of-scan do not raise exceptions. Invalid cursor use,
invalid capacity and count/height exhaustion have local named reasons. Store
failures retain the provider's typed errors. Malformed stored counts, links or
node kinds report the shared stored-damage error. No successful path constructs
diagnostic strings. User comparison or key-preparation failures propagate before
install; a visitor's exception affects only that visit.

## Modules and stored layout

All generic implementation is in headers. Proposed cohesive headers are:

| Header responsibility | Contents |
| --- | --- |
| `types` | Height, entry count, node capacity, slot/child index, results and local error reasons. |
| `key_policy` | Policy concept and preparation/install adapters. |
| `fixed_keys`, `byte_keys` | The two supplied policies and their stored key forms. |
| `nodes` | Leaf/branch layouts, canonical field operations and structural invariants. |
| `root`, `cursor` | Root forms and transaction-bound forward traversal. |
| `mutation` | Read-only planning, preparation and nonthrowing install. |
| `bplus_tree` | Public template and operation composition. |

There is no platform branch in the tree. Build tests on macOS, Linux and Windows
with the same headers. New control-flow bodies are braced. The repository's
source check uses syntax-aware control-flow inspection and rejects preprocessor
conditionals in project headers, following the stated C++ standards; scanning
all project sources does not depend on a chosen platform build.

A leaf contains a typed occupancy, at most `Capacity` key slots and values,
and `S::stored_ref<Leaf>` for its forward successor. A branch contains a typed
separator count, at most `Capacity` key slots and `Capacity + 1` child links.
A child link is an explicit leaf/branch discriminant and the appropriate stored
reference; a runtime link is the corresponding copyable value. Exact packing
is local to `nodes`; no native pointer, owning standard container, destructor
work or virtual function is placed in stored nodes.

Stored counts and fixed numeric fields use the store's canonical big-endian
field types. Nodes are zero-filled on creation; unused slots and padding stay
canonical. Key and value types must satisfy the provider's registered stored
object/field rules, including no embedded process address. `PlainValue` alone
cannot prove that recursively, so layout registration and negative compile
tests accompany the concept check. Fixed-size values are copied through their
canonical stored representation; an arbitrary native struct's padding is not a
portable on-disk encoding.

`Capacity` is a typed compile-time configuration, at least three. Tests use
three, four and other small capacities; a production default is a tuning choice,
not a new format requirement. Capacity and key/value layout identify an
instantiation and must not change while reading its stored objects.

## Key policies

The policy defines `given`, `stored` and `view`. The tree's only ordering call
is `order(tx, given, stored)`. Search never compares two stored keys, including
during split, merge or checking. A policy can inspect a stored key through the
supplied transaction; successful comparison does not allocate.

`FixedKeys<Key, Compare>` accepts a fixed-size canonical key representation and
the caller's comparator. The comparator supplies a total ordering consistent
with unique-key equality. `ByteKeys` orders unsigned bytes lexicographically,
with the shorter prefix first; empty keys and embedded zero bytes are ordinary
keys. Its stored key has a typed length, inline bytes for short keys, and a
stored fixed reference for longer bytes. The inline threshold is a local
configuration included in the layout identity. Long bytes are allocated and
written once; separators and leaves can reference the same immutable payload.

The requirements' `keep(tx, given) -> stored` sketch needs a preparation form
because stored references cannot be copied like native values. Proposed policy
operations are `prepare_new(tx, given)`, `capture(tx, stored)` and
`install(tx, slot, prepared)`. Preparation may allocate; capture turns a stored
key into a runtime descriptor; install assigns its stored fields without
allocating. Only insertion of a genuinely new key invokes `prepare_new`.
Replacing an equal key retains its stored key. Moving a separator or merging
nodes captures/installs existing descriptors and does not duplicate long bytes.
`view_of` produces the cursor's transaction-bound key view. These adaptations
are local policy spelling, not new operations imposed on gyldan-store.

## Algorithms and invariants

### Routing fences, not current minima

An internal separator is the inclusive lower fence of its right child.
Search chooses the first separator greater than the caller's key, or the last
child if no such separator exists. Every key in a child lies within that
child's inherited half-open fence interval. A separator need not still be a
key in a leaf: deleting a former minimum does **not** refresh ancestors.

This distinction is essential to BPT-30 and BPT-31. Replacing or inserting a
key into a nonfull leaf changes only that leaf. Deleting its first key without
a structural removal also changes only that leaf. None requires a parent copy.
On a split the first key of the right half supplies the new fence by position;
the tree does not compare stored keys to discover it.

### Reading

`find` and `lower_bound` descend branches with binary search using only
caller-to-stored comparisons, then binary-search one leaf. `lower_bound` moves
to the successor when the leaf has no qualifying key. `begin` descends the
leftmost children. `next` advances the slot and follows the leaf's forward
reference when exhausted, resolving it in the cursor's transaction. A complete
scan makes one descent and then follows leaves; it never descends from the root
for each successor. The current tree contains no empty non-root leaf.

### Insertion and assignment

Search records a runtime path of references and typed child positions. For an
existing key, prepare writable access to that leaf and install the new value.
For a new key with spare capacity, prepare its key descriptor and the writable
leaf, shift slots through captured descriptors, and insert. The top reference
and height remain unchanged; only the returned count increases.

For a full leaf, form the `Capacity + 1` entry sequence in runtime staging,
split deterministically at its midpoint, and retain the existing leaf reference
for the left half. Create a right leaf. Set `right.next` to the former successor
and `left.next` to the right reference. No predecessor is copied: its stable
reference still resolves the left leaf in this transaction. Insert the right
reference and its lower fence into the parent. Full branches split similarly;
their promoted fence comes from the positional boundary and is removed from
the child separator arrays. Split propagation stops at a parent with room.
Splitting the top creates a new branch root and increases height.

All copies of existing nodes are requested once during preparation. Repeated
mutations in the same transaction use the store's existing writable copy.

### Erase, underfull nodes and shrinking

The local choice is **merge without redistribution**. Borrowing would change
a routing fence without splitting or removing a child, conflicting with the
parent-copy rule. After deleting an entry:

1. If the leaf is the root, retain it when nonempty; return the canonical empty
   root when its last entry is removed.
2. For a non-root leaf below half capacity, inspect its same-parent neighbors.
   Prefer merging with the right neighbor if their combined entries fit; else
   merge with the left if they fit. An empty leaf always fits with a neighbor
   when one exists in that parent.
3. Retain the left reference of the selected pair, concatenate their ordered
   entries and set its forward link to the right leaf's former successor.
   Remove the right child and the separating fence from the parent. The right
   node is detached, not physically reclaimed or overwritten.
4. If neither pair fits, keep the underfull nonempty leaf. No neighbor is
   borrowed from and no parent is copied solely for occupancy.
5. Apply the same merge rule upwards. For internal nodes, include the parent's
   separating fence between their child groups; merge only if the combined
   children fit. Collapse a top branch with one child to that child. Continue
   until the top is a leaf or has at least two children.

An empty leaf that is its parent's sole child is a separate removal case.
Use the saved search path to find the nearest ancestor with a preceding child,
then descend that child's right edge to the predecessor leaf. Prepare that
predecessor's forward link to bypass the empty leaf; if the leaf was first,
there is no predecessor to change. Remove the empty child, propagate removal
of now-childless internal nodes, and perform the upward merges/root collapses
above. This costs at most one additional tree-height descent and needs no
whole-tree scan or backwards leaf link. A nonempty leaf under a unary parent
may remain sparse until a subsequent structural change makes merging possible.

Root collapse is performed in the same operation, not deferred. Tests exercise
deletion along a whole boundary path where both leaf and internal ancestors
become sparse, including this no-sibling case. A valid final shape has no empty
non-root leaf and no mergeable underfull sibling pair left on the affected path.
This is a relaxed occupancy tree, not a claim of strict half-full nodes after
every erase.

Unchanged parents may retain stale-but-valid fence values. Removing a child
removes its adjacent fence; the surviving left child inherits the union of the
two ranges. An ordinary merge changes the chain only at the surviving left
leaf; the no-sibling empty removal uses the path-guided predecessor described
above. Neither needs backwards links or a whole-tree predecessor scan. Old published
transactions resolve the old leaf contents, links, parent and root throughout.
Repeated deletion reduces reachable leaves and internal nodes, and deletion of
all entries produces an empty root. Snapshot retention may keep physical bytes
alive; that is separate from the current tree's shape.

### Failure atomicity

Each mutation has a read-only planning phase, a fallible preparation phase and
an allocation-free install phase. Planning computes the complete structural
edit, captures all needed key/value/link descriptors and checks count overflow.
Preparation creates new fixed payloads/nodes and obtains writable copies of
every existing node the plan will modify, in a fixed path/left-to-right order.
It validates every destination and source before install. No live node fields
change during planning or preparation.

If preparation fails, caller-visible tree contents, links, count and height
remain exactly as before, even in the still-open transaction. The store may
retain identical private node copies and unreachable new allocations. Those
are not part of the tree and cannot be found by any successful tree read.
Install invokes neither allocation nor comparison nor user callbacks. It
writes staged node images through semantic field operations and returns the
prepared root. This is the boundary on which operation-level atomicity rests;
if a provider cannot support it, integration must resolve the contract before
claiming the required failure tests pass.

## Determinism and costs

No algorithm chooses by address, unordered iteration, time or process state.
Search order, split midpoint, merge preference, node-preparation order and key
allocation order are fixed. The same operation sequence and configuration
produce the same logical store-call trace; failed-operation retry tests include
the same injected failure schedule. Runtime temporary buffers are allowed on
mutation paths and are allocated before install.

With height `h` and capacity `c`, lookup performs `O(h log c)` comparisons plus
the bytes needed by key comparison. Forward traversal is one descent followed
by `O(entries + leaves)` traversal work. Mutations stage at most the search path
and a bounded number of neighbors per level; a split/merge cascade is `O(h)`
nodes. No strict occupancy theorem or absolute latency is promised before
testing the relaxed merge policy.

BPT-30's nonstructural change copies exactly one leaf on its first write in
the transaction, and zero further copies of that leaf later in the transaction.
It copies no parent, neighbor or root holder owned by this tree. BPT-31 permits
parent copies for split/removal propagation. Structural merges are that explicit
exception; they are not disguised as ordinary leaf edits. The runtime root
changes only when the top changes or entry count changes; a height change
necessarily accompanies a changed top.

## Acceptance tests and requirement coverage

The repository owns a GoogleTest typed suite instantiated on PlainStore and
TestStore, with no mapped files, object table or generations. The engine owns
integration tests of its chosen tree bindings. Tests of provider correctness
remain the store's conformance suite, not a second implementation here.

| Requirements | Design and acceptance checks |
| --- | --- |
| BPT-1, BPT-2 | Compile the public header and full tree suite using store alone; inspect includes and instantiate an independent test store. |
| BPT-3 | Compile-time read/write transaction restrictions; checking-store wrong-transaction and expired-cursor cases. |
| BPT-4 | Node layout checks; move every writable copy, then exercise child and next links without retaining addresses. |
| BPT-5 | Root count/top/height assertions after every operation; root-holder preflight and stored-root round trip. |
| BPT-10, BPT-11 | Long seeded insert/assign/erase runs against `std::map`; compare find, lower_bound, size and every scan after each step. |
| BPT-12 | Count leaf traversal and branch reads: after initial descent, crossing a leaf adds no root search. |
| BPT-13, BPT-14 | Keep multiple published roots/transactions alive through replace, erase, merge and rebuild-to-empty; each retains its original map. |
| BPT-15 | Delete every key order for tiny fixtures; empty boundary leaves, underfull nonmergeable pairs, left/right merges, unary chains and root collapse; check all lower bounds and links. |
| BPT-20 | Instantiate a custom non-byte key policy and a comparator that permits only given-to-stored calls. |
| BPT-21 | Fixed keys with reversed caller ordering; bytes with empty keys, embedded zero/high bytes, prefixes and multi-kilobyte lengths. |
| BPT-22 | Count fixed payload creation once per new long key; compare and scan through transactions after node moves; separator moves do not duplicate payloads. |
| BPT-23 | Instrument policy calls and make stored-to-stored comparison impossible at compile time. |
| BPT-24 | Compile-time accepted/refused values and registered layouts; canonical unused bytes and no persistent addresses. |
| BPT-30 | Exact per-node writable/copy counts for replace, insertion with room and nonstructural erase, including repeated writes in one transaction. |
| BPT-31 | Trace parent copies only for splits/removals; deleting a separator's former minimum does not refresh it; unchanged top/count preserves root value. |
| BPT-32 | Run the complete suite with tiny odd/even capacities and reject unsupported capacities. |
| BPT-33 | Repeat operations and failure schedules in fresh stores, compare ordered calls and canonical stored representations. |
| BPT-40 | Build independent trees, reject sharing in checking fixtures, and ensure mutation of one never changes the other. |
| Required failure tests | Fail each creation/copy allocation in insert and erase preparations, including cascading splits/merges. Compare the still-open tree and all published trees to their pre-operation models, then continue using the same transaction. |

The invariant checker walks each node once, reconstructs caller-key views for
ordering checks, verifies inherited fences, reachable counts, equal leaf depth
and the leaf chain, and detects cycles. It does not add stored-to-stored
comparison to production code. Deterministic seeds are retained for failures;
long randomized runs supplement small exhaustive deletion cases.

## Implementation sequence and completion

1. Agree store leases and prepared nonthrowing field installation. Implement
   typed local quantities, node layouts and fixed-key policy with compile-time
   rejection tests.
2. Implement empty/root forms, read descent and cursors; exercise fixed fixtures
   through both stores before adding mutation.
3. Implement mutation planning/preparation/install and insert/split, with exact
   copy counts and injected failure tests from the first split.
4. Implement erase/merge/root-collapse and its invariant checker. Exhaust small
   operation sequences before running long randomized histories.
5. Add byte-key storage, policy preparation/capture/install and long-prefix
   fixtures. Validate deterministic traces, stored-root owner integration and
   published cursor lifetimes.
6. Run isolated suite and syntax checks on all supported platforms. Supply the
   engine with the provider contract and a small insert/erase/scan integration
   example that needs no knowledge of the tree's internals.

Completion requires every row above, all creation failure points, exact cost
counts and no forbidden production dependency. No implementation or runtime
test was executed to produce this design.

## Design rationale and remaining decisions

Shared reasons for the boundaries and cost checks appear in
[storage separation](../../dev-docs/DESIGN_RATIONALE.md#separate-model-behavior-from-storage)
and [cost verification](../../dev-docs/DESIGN_RATIONALE.md#cost-and-verification).
Implementation needs the store contract and this design's algorithms, not the
other member designs.

The underfull-node question in the requirements is resolved here by merge-only
relaxed occupancy. The exact node capacity, inline-key threshold, header names
and prepared-policy signatures are local implementation choices to validate.
The store owns lease and prepared-install spelling. The engine owns root-holder
preflight and the transaction surrounding several container operations. None
of these choices authorizes a dependency or requirement change.
