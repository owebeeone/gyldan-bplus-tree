# gyldan-bplus-tree design

Status: 16 November 2026. Implementation design, not an implemented or measured
tree. [Requirements](REQUIREMENTS.md) are authoritative. API spellings below
are proposals; the chosen algorithms are local design decisions. Shared
semantics follow the [dependency contracts](../../dev-docs/DEPENDENCY_CONTRACTS.md)
and [authoring brief](../../dev-docs/DESIGN_BRIEF.md).

## Responsibility and boundary

This repository implements an ordered, unique-key map over a caller-supplied
copying store. It owns tree shape, routing fences, leaf links, key policies,
cursors and structural updates. Its direct production dependencies are **gyldan-store and gyldan-base**. Store
provides references, transactions and held-value operations; base provides
semantic quantities, canonical numeric fields, plain-value rules and errors.
It never names an object table, segment, generation, file or database concept.

An implementation agent may add this repository's headers, focused build
integration and tests. It must agree a missing store capability with that
provider, rather than implement one here or edit a dependency. Tests use the
plain and checking stores and GoogleTest; optional workspace test helpers must
not be required to instantiate the tree with store and base alone.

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
leaf root has height one. Root equality compares exactly top reference, height
and entry count. `StoredRoot` stores those meanings in canonical stored fields,
is empty when zero-filled, and offers transaction-aware load and assignment,
not native assignment. Its owner needs no writing initializer for the empty tree.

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

The cursor borrows a transaction that must outlive it; creating one from a
temporary transaction is rejected at compile time. It holds a leaf reference
and typed slot index, not a path back to the root. Every key view it returns
remains valid for the lifetime of its published transaction, including after
advancing or destroying the cursor. Access retains transaction-scoped backing
or a transaction-scoped read lease; it is not tied to a temporary cursor lease.
Plain values are returned by value; copied/fixed reference values are returned
in their runtime form. In an open transaction, the next change to this tree
invalidates its cursors and returned key views. The checking binding detects
invalidated use. A cursor at end refuses key, value and next with the named
`at_end` cursor error.

For test inspection the tree supplies a parents-first node walk with levels,
keys, separators and links, plus the root-to-target path for a present or absent
key. These operations also resolve references through their supplied transaction.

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

A leaf contains a typed occupancy, `LeafEntries` key/value slots and a stored
copied reference to its forward successor. A branch contains a typed child
count, `BranchChildren` child links and one fewer separator slots. Each child
and root uses one stored node-reference type. The remaining level determines
whether to use the store's named reference type change to read a leaf or branch;
no second discriminant or separate per-kind pointer slot is needed. Key policies
supply distinct leaf and branch object-type tags, so a checking store refuses a
root read under the wrong policy.

No native pointer, owning standard container, destructor work or virtual
function is placed in stored nodes. Base's big-endian fields encode every count,
height and stored key length; no byte-order marker is stored. Fixed-size keys
and plain values retain the bytes supplied by the caller. Reference values use
`store::Held<S, Value>` and transaction-aware semantic assignment; runtime
reference bytes are never copied into stored nodes. The admitted values are
exactly `store::HeldValue`: plain values, copied references and fixed references,
including null. Base/store own admissibility checks; the tree adds no competing
value concept or requirement to convert all plain caller data to another format.
Nodes begin zero-filled, and structural padding and unused slots stay zero.

Capacities are separate compile-time parameters: 64 entries per leaf and 64
children per branch by default. A leaf capacity below two or branch capacity
below three is rejected at compile time. Keys, stored keys and values requiring
alignment above eight bytes are also rejected. Tests use independent tiny
odd/even capacities. Capacity and key/value layout identify an instantiation
and must not change while reading its stored objects.

## Key policies

The policy defines `given`, `stored` and `view`. The tree's only ordering call
is `order(tx, given, stored)`. Search never compares two stored keys, including
during split, merge or checking. A policy can inspect a stored key through the
supplied transaction; successful comparison does not allocate.

`FixedKeys<Key, Compare>` accepts a fixed-size plain key without requiring a
default constructor. Its stateless comparator is made afresh for each use and
defaults to ascending order. Comparator-equivalent keys identify one entry. `ByteKeys` orders unsigned bytes lexicographically,
with the shorter prefix first; empty keys and embedded zero bytes are ordinary
keys. Its stored key has a typed length, inline bytes for short keys, and a
stored fixed reference for longer bytes. The inline threshold defaults to 32 bytes and must be a nonzero multiple of
eight, checked at compile time; it is included in the layout identity. A short key stays entirely inline. Long bytes are allocated and
written once; separators and leaves can reference the same immutable payload.

The requirements' `keep(tx, given) -> stored` sketch needs a preparation form
because stored references cannot be copied like native values. Proposed policy
operations are `prepare_new(tx, given)`, `capture(tx, stored)` and
`install(tx, slot, prepared)`. Preparation may allocate; capture turns a stored
key into a runtime descriptor; install assigns its stored fields without
allocating. Only insertion of a genuinely new key invokes `prepare_new`.
Replacing an equal key retains its stored key. Moving a separator or merging
nodes captures/installs existing descriptors and does not duplicate long bytes.
Long-key comparison reads the fixed payload only after the inline bytes tie
and both operands continue past them; a short comparison never reads a payload.
A long key may occupy any single fixed object the store accepts. Allocation
refusal `too_large` propagates unchanged and leaves the tree unchanged; the tree
adds no length cap. `view_of` produces the transaction-bound key view and checks
the returned full bytes against the inline prefix. These adaptations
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

For a full leaf, form the `LeafEntries + 1` entry sequence in runtime staging,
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
This local answer to BPT-15 permits non-root branches with one child; a
nonempty top branch has at least two. A branch with zero children or more than
its capacity is damaged. An emptied tree has the canonical null root. These
choices settle the shape exceptions in BPT-51 and BPT-52 without claiming
strict half-full occupancy after every erase.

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

The repository owns a reusable GoogleTest model suite typed over worlds and
instantiated on PlainStore and TestStore, with no mapped files, object table or
generations. Exact counter and corruption tests are separate local suites;
they do not add checking-store capabilities to the exported model suite. The engine owns
integration tests of its chosen tree bindings. Tests of provider correctness
remain the store's conformance suite, not a second implementation here.

| Requirements | Design and acceptance checks |
| --- | --- |
| BPT-1, BPT-2 | Compile the public header and full suite using store and base alone; no other Gyldan dependency. |
| BPT-3 | Compile-time read/write transaction restrictions; checking-store wrong-transaction and expired-access cases. |
| BPT-4, BPT-8 | Three-level trees use named type changes for every child/top access; policy tags reject a different key policy; exercise find, scan, insert and erase after copies move. |
| BPT-5, BPT-6, BPT-7 | Top/height/count and equality after every mutation; persist/reload a zero-filled owner, empty root and populated stored root. |
| BPT-9 | Known counts, heights and key lengths have big-endian bytes; caller key/value bytes are preserved. |
| BPT-10, BPT-11 | Seeded insert/assign/erase sequences versus `std::map`; find, lower_bound, size and full scans after each step. |
| BPT-12 | After initial descent, crossing a leaf adds no root search. |
| BPT-13, BPT-14 | Retain every published root through replace, erase, merge and emptying; abandoned work is invisible. |
| BPT-15 | Exhaust tiny deletion orders, underfull pairs, left/right merges, unary paths, empty boundary leaves and root collapse; check links and lower bounds. |
| BPT-16, BPT-17 | Named end errors; reject temporary transactions; retain keys after cursor advance/destruction and later publication; detect open-transaction invalidation. |
| BPT-18 | Parents-first node walk and present/absent-key paths expose levels, keys, separators and links. |
| BPT-19, BPT-20, BPT-21 | Custom policy; descending fixed keys and correct descending lower_bound; unsigned bytes, empty/prefix/embedded-zero/high-byte and multi-kilobyte keys. |
| BPT-22, BPT-23 | One long-key payload per insertion; only caller-to-stored comparisons; shared separators survive copying. |
| BPT-24, BPT-27 | Plain, copied-reference and fixed-reference values, including null, round-trip in runtime form across every transaction. |
| BPT-25, BPT-26 | Inline boundary fixtures at default 32 and small thresholds; no external short-key allocation; compile-time rejection of zero/nonmultiples of eight. |
| BPT-28, BPT-29 | Stateful comparators refused; fresh stateless descending/equivalence comparators; typed-number keys with no default constructor. |
| BPT-30, BPT-31, BPT-36 | Exact one-leaf first-copy and zero repeat-copy counts; parent copies only for splits/removals; stale routing fences avoid ancestor updates. |
| BPT-32, BPT-43 | Independent tiny leaf/branch capacities, defaults of 64 each and compile-time lower-bound refusals. |
| BPT-33 | Repeat operation/failure schedules and compare ordered store-call traces. |
| BPT-34, BPT-35 | Count long-key reads only on prefix ties, zero short-key reads, and no key writes on replace/split/separator reuse; resolve the damage-check tension below. |
| BPT-40 | Independently built trees have disjoint nodes; root copies are aliases of one tree, not mutable forks. |
| BPT-41, BPT-42 | Reject over-aligned keys/stored keys/values at compile time; oversized single-object keys propagate `too_large` without changing the tree. |
| BPT-50 | Corrupt long/short length-reference pairing, target kind/length and full-key prefix; assert the required named damage reasons on compare/read, subject to the unresolved comparison check below. |
| BPT-51, BPT-52 | Reject excessive leaf/branch counts, zero-child branches, null top with nonzero fields, and nonnull top with zero height/count. Test permitted non-root unary branches. |
| BPT-60, BPT-61 | Export the model suite as a typed world header using only CopyingStore plus begin/publish/abandon/latest; instantiate plain/checking worlds and a minimal world with no counters. |
| Required failure tests | Fail every creation/copy allocation during insert and erase, including cascades; compare open/published trees to pre-call models and continue the same transaction. |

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
6. Export the world-based model suite and run its minimal-provider fixture.
   Run the isolated suite and syntax checks on all supported platforms. Supply
   the engine with the provider contract and a small insert/erase/scan integration
   example that needs no knowledge of the tree's internals.

Completion requires every row above, all creation failure points, exact cost
counts, resolution of the comparison/damage ambiguity below and no forbidden
production dependency. No implementation or runtime test was executed to produce this design.

## Design rationale and remaining decisions

Shared reasons for the boundaries and cost checks appear in
[storage separation](../../dev-docs/DESIGN_RATIONALE.md#separate-model-behavior-from-storage)
and [cost verification](../../dev-docs/DESIGN_RATIONALE.md#cost-and-verification).
Implementation needs the store contract and this design's algorithms, not the
other member designs.

The underfull-node question in the requirements is resolved here by merge-only
relaxed occupancy. Capacity and inline-threshold defaults and valid ranges
are fixed by the requirements; chosen valid overrides, header names and
prepared-policy signatures remain local implementation choices to validate.
The store owns lease and prepared-install spelling. The engine owns root-holder
preflight and the transaction surrounding several container operations. None
of these choices authorizes a dependency or requirement change.

### Long-key comparison and damaged-target validation

BPT-34 allows a fixed-key-object read only when inline bytes tie and both keys
continue. BPT-50 also requires comparison to reject a target of the wrong kind
or length. A comparison decided by different inline bytes cannot inspect those
target facts through the ordinary fixed-object read without violating BPT-34.
Inline length/reference consistency is locally checkable, and read-back can
validate the complete target and prefix, but neither resolves the comparison
case. No additional store metadata interface is authorized by this design.

The requirement owner must clarify whether target validation is conditional on
following a long key, or whether a specific existing metadata operation counts
outside BPT-34. Acceptance must include a mismatched target with unequal inline
prefixes. This ambiguity blocks claiming simultaneous BPT-34/BPT-50 completion;
it does not block implementing the other tree operations. No requirement is
weakened here and no dependency change is presumed necessary.
