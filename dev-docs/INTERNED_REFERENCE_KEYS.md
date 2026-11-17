# Transactional interned reference keys

Decision selected by the user, 17 November 2026. The consolidated
[design](DESIGN.md), [API](API.md) and [requirements](REQUIREMENTS.md) incorporate
this record. This supersedes the probe's
32-byte inline-prefix scheme and the earlier byte-key requirements where they
conflict. Fixed-size inline key policies remain supported. This is a design
record, not a claim that the B+ tree or interning pool is implemented.

## Stored keys

For variable-length encoded keys, store only the supplied store's fixed
reference to an immutable key allocation. Do not cache 32 prefix bytes or any
other inline byte prefix in tree nodes. The key allocation still needs its own
canonical kind/length metadata and complete bytes; removing the prefix does
not remove validation or permit a raw process pointer in persistent storage.

Compare complete key bytes using unsigned lexical order, shorter prefix first.
Follow the supplied store reference through the operation's transaction.
Validate the allocation kind, bounds and recorded length when accessed. Keys
of every length, including empty keys, use this reference representation.
No latency benchmark is a prerequisite for this selected design, and no
specific nanosecond/microsecond performance claim is made.

Node copies, splits, merges and routing separators reuse the key allocation.
They never reintern or recopy the payload. Stored references are assigned and
cloned through provider semantics; native runtime reference bytes are not copied
into nodes. The actual persistent pointer representation belongs to the store,
including segment pointers in a generations-backed provider.

## Reserved slots and immutable node layouts

The user selected the grow-list-style reserved-slot optimization for **both**
the interning tree and ordinary target trees. Create each node's layout with
distinct stable IDs for its slots; initially unused IDs have no value binding.
Do not use one shared null ID for every position. Subsequent changes alter the
bindings, not the slot IDs stored in the node descriptor.

To avoid whole-node copying on ordinary edits, all mutable fields must go
through the versioned slot binding: entry key/value references, child links,
separators, occupancy/count metadata and forward leaf links. Immutable node
descriptors hold their shape, kind/level and reserved IDs. The owner still
keeps/publishes the tree root, height and total entry count as required.

A middle insertion can shift key/value bindings among the fixed positions;
neither those positions' IDs nor the interned payloads move. Prepare every
affected slot assignment before installation and use the radix batch's common
path sharing when that is the chosen binding. Ordinary replacement, insertion
with room, or erase does not copy the node descriptor merely to update a field.

Splitting still copies/redistributes entry and separator references into the
resulting node layouts and allocates the additional node structure. It does
not duplicate the immutable interned key bytes. Merges, node removal and root
growth similarly prepare their structural and slot changes together. This is
not a claim that the radix map stops copying its affected nodes, nor that
copying/moving references during structural changes disappears.

The generic tree needs an allocator plus a transactional slot binding. Physical
node/key references come from the allocator; logical field IDs resolve through
the supplied snapshot/writer. A radix-backed binding supplies that versioning
without a second copy-on-write B+ directory above it. A shared_ptr test binding
must provide the same slot/snapshot semantics and proper C++ construction and
destruction. Persistent node admissibility remains unchanged.

This supersedes the earlier BPT-4 copied-node representation and BPT-30/31/36
whole-node copy accounting. Replace those checks with descriptor immutability,
stable slot IDs, exact versioned-slot/path allocation counts and structural
split/merge coverage. The [API protocol](API.md) replaces the previous
CopyingStore-only interface; validate exact generic signatures against both
adapters before freezing headers. Do not mix the old and new representations.

## Two trees on insertion

One interning B+ tree belongs to the allocation/ID and publication domain.
The ordinary data/index B+ trees in that domain reference its canonical keys.

1. Search the interning tree using the caller's complete encoded key bytes.
2. On a hit, return its existing immutable key reference.
3. On a miss, allocate and initialize the complete key once, then insert its
   reference directly into the interning tree. Its key and returned value may
   both be that reference; they must identify the same allocation. A set-like
   representation could remove the redundant value later.
4. Supply the canonical reference to the target tree insertion. The target
   key policy adopts it instead of allocating another byte-key payload.

The interning tree uses the same generic B+ tree algorithm with a direct/adopt
key policy. Its own insertion does not call the interning operation again;
otherwise insertion would ask itself to intern indefinitely. Target-tree key
adoption is likewise distinct from requesting a new allocation.

Reference equality can establish equality of canonical keys within the domain.
Reference addresses or numeric encodings do not establish lexical order.
Search by caller bytes remains possible without first interning the search
probe; a read-only seek must not create a key.

### Two policy instantiations and the allocation boundary

Use two instantiations of the same generic B+ tree engine, with different
key-admission policies; do not duplicate the tree/split/merge algorithms.

| Policy | Caller input | Stored form | On a new key |
| --- | --- | --- | --- |
| Interning | Borrowed process-memory byte span | Stored fixed reference to immutable bytes | Use the supplied allocator to create the canonical allocation once, then adopt that reference. |
| Target index | Canonical runtime key reference from the interning result | Stored fixed reference to the same immutable bytes | Adopt the existing reference; allocate no second key payload. |

The interning operation receives the open transaction, the key allocator and
the caller's byte view explicitly. The allocator is substitutable and must
allocate in that transaction's permitted storage/publication domain. It may
use segment-backed storage or a heap/shared_ptr test binding. It does not
assume that a caller's process address is a stored pointer. The caller's bytes
are borrowed only for the operation; a successful miss copies them into the
new owned key allocation before returning. A hit allocates no key payload.
Node allocation continues to use the tree's supplied store/binding.

The comparator is unsigned bytewise lexical order, with a shorter equal
prefix first, for both policies. Comparing process bytes against stored bytes
does not require encoding, decoding or understanding fields. The interning
tree treats an encoded composite key as opaque bytes. Field-aware comparison
belongs to key-encoding/query and is not the interning tree's comparator.

Keep lookup-probe and insertion-input types distinct. Both trees accept a
borrowed process-memory byte span for find/lower_bound; the ordinary tree
accepts an already canonical reference for insertion/adoption. A query's
temporary seek bound is not interned merely to search the index. This
heterogeneous lookup is necessary for read-only zigzag seeks and avoids
requiring query to know the pool or allocate persistent keys during traversal.
The insertion policy can obtain a byte view from a canonical reference once
for the ordinary tree's search; comparisons still use bytes.

## Transaction and lifetime rules

The interning tree is transactional, just like the target tree. Its descriptors
and key objects use fixed references; mutable fields use versioned slot IDs. A writer
sees its newly interned keys and can reuse them on subsequent inserts in that
transaction. Published readers retain their original interning/index roots.
No reader follows a global mutable pool that changes underneath its snapshot.

The owner publishes the interning root and affected target roots in the same
transaction/publication domain. Abandonment discards the working roots and
allocator state under the provider's rules; published roots never refer to an
abandoned key allocation. Do not share canonical references across incompatible
allocator or publication domains.

The composite insertion needs a common preparation/install boundary: prepare
the pool update, key allocation, target update and owner root assignments
before installing either tree's changed fields. All installations then complete
without allocation/comparison/user callbacks. Failure leaves both visible trees
and their roots unchanged, including earlier successful work in the same
writer. Provider-private unreachable allocations are handled by abandonment or
its later reclamation policy. This avoids silently publishing an unused pool
entry as the side effect of a failed target insertion.

Removing an ordinary index entry does not automatically remove its interned
key. Pool eviction, reference counting and cross-domain pools are outside the
initial design. Immutable history and retained snapshots may still reference
the allocation. First-build retention lasts with the owning domain; report
that cost rather than assuming interning guarantees a memory saving.

## Query and field-aware comparisons

The B+ tree remains generic and orders byte keys. Its cursor exposes the
complete key, never a truncated prefix. Key-encoding supplies structural
field-aware comparison and the first differing field; query uses field tests
to construct subsequent zigzag seek bounds. A later field can lie arbitrarily
far beyond the old prefix size. No query-correctness limit follows from 32 bytes.

The existing query traversal currently decodes parts to identify their byte
regions and constructs seek keys from failing field intervals. Its public
step currently reports match/seek/done, not a differing-field number. Improving
that implementation is separate query work; B+ tree integration must supply
full borrowed keys and preserve their transaction lifetime.

## Probe adaptation and binding boundary

The MacBook probe supplies stable-ID leaf/branch links, insertion/splitting,
caller-to-stored routing and scan algorithms, plus fixed/byte-key scenarios.
It does not implement erase, merges or operation-level atomic staging. Its
concrete generation/radix types, native metadata, byte-copy value storage and
inline-prefix byte-key representation must be replaced by current contracts.

The earlier design consumed CopyingStore and expected an object-table adapter
above AllocationStore. Under the newly selected reserved-slot representation,
the versioned-slot binding can be provided directly over allocation instead;
do not add a redundant copying directory merely to retain the old API shape.
SharedStore is allocation-only; the implemented testing::SharedBinding adds
its independent slot/snapshot directory. The generic engine also has a radix
binding over AllocationStore. See [API.md](API.md) and [VALIDATION.md](VALIDATION.md)
for current integration and executed checks; this decision record itself is
not an execution report.

Acceptance needs pool hits/misses, repeated keys in one writer, no second key
allocation in target insertion, distinct byte strings with common long starts,
empty/embedded-zero/high-byte keys, complete field-aware query keys, retained
snapshots, abandonment and failure at every joint preparation point. Existing
erase/merge/cursor/store-binding acceptance requirements remain in force.
