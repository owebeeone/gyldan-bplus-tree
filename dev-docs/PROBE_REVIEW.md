# MacBook probe review

17 November 2026. Read-only review of the remote reference material under
/Volumes/projects/limbo/gyldan-wz/gyldan-bplus-tree/scratch/probe-src.
No probe was built or executed, and no scratch directory was copied locally.
The selected design now deliberately differs from its stored-node layout.

## Inspected material

| Probe file | Scope |
| --- | --- |
| prop8/mapped/include/gyld8/mapped/bplus_policy_tree.h | Generic policy engine, roots/cursors, insertion, leaf/branch splitting; 710 lines |
| prop8/mapped/include/gyld8/mapped/bplus_tree.h | Fixed-key byte wrapper and comparator policy; 90 lines |
| prop8/mapped/include/gyld8/mapped/bplus_byte_keys.h | Byte-key prefix/blob policy; 237 lines |
| prop8/tests/test_bplus_tree.cpp | Fixed-tree scenario/registration inventory; HeapWorld and MappedWorld |
| prop8/tests/test_bplus_byte_keys.cpp | Byte-key scenario/registration inventory; HeapWorld and MappedWorld |

The three production headers were read; test registrations and relevant
scenario boundaries were inspected. This is not an exhaustive assertion-level
audit or an execution result for the old tests.

## Reuse and changes

| Piece | Reuse |
| --- | --- |
| Binary-search leaf position and branch routing | Preserve policy-order semantics; resolve fields through the new binding |
| Stable object-ID motivation | Preserve stable field-ID semantics; replace whole copied nodes with immutable descriptors |
| Lower-half/upper-half split and promoted fence | Preserve deterministic algorithms, with staged slot redistribution |
| Forward leaf cursor | Preserve one descent plus leaf links and complete key views |
| Root top/height/count and empty checks | Preserve behavior with current stored fields, domains and preparation |
| Fixed-key byte wrapper | Preserve no-default-constructor approach and caller bytes; validate stateless comparison/current base rules |
| Long-key blob comparisons/views | Preserve unsigned lexical order and complete immutable bytes; discard prefix cache and length cap |
| Published scenarios and boundary cases | Port to GoogleTest worlds/current contexts; add the new representations and missing operations |

The core is concretely coupled to RadixRef/RadixCommit, generations, root slots
and segment pointers. It throws old database-layer errors, uses native integer
metadata and stores plain values using raw byte moves. Those are not compatible
drop-in interfaces for current generic Store/reference values.

Most importantly, the probe explicitly does not implement erase. It has no
merge/root-shrink algorithm or operation-wide preparation covering a split
cascade. Its mutation writes a leaf before all ancestor split allocations have
finished. That cannot establish the required failure atomicity in a writer
which already has successful edits.

The old byte policy holds length + pointer + inline prefix and defaults to 32
prefix bytes. That number was a probe default, not a query requirement or a
measured optimum. It must be replaced by the selected direct/adopt key policies
and transactional interning. Its hard segment-derived maximum is also replaced
by the supplied allocator's actual single-object bound.

The current shared_ptr adapter offers AllocationStore only. The revised B+ tree
can use it with a transactional field-slot binding; this does not require
pretending that it already supplies CopyingStore. A radix integration supplies
the same binding protocol over allocation. No compatibility claim is warranted
until those adapters and the revised tree have compiled/run together.

## Handoff

Use [DESIGN.md](DESIGN.md), [API.md](API.md) and [REQUIREMENTS.md](REQUIREMENTS.md)
as the current implementation specification. Preserve useful probe algorithms
and tests, not its concrete storage dependencies. Do not mirror scratch trees.
Implementation, GCI tests and any commits are subsequent work, not results of
this documentation pass.
