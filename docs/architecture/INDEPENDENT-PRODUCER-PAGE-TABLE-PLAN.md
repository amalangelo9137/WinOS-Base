# Independent Producer — x86-64 Page-Table Mapping Plan

Status: first implementation milestone. The pure 4 KiB mapping-plan capacity analyzer and its isolated synthetic test project are committed. This is **not** the page-table writer, allocation tracker, or integrated producer.

**Current implementation checkpoint (2026-12-21):** The analyzer, table writer, independent verifier, UEFI external-store allocation, and integrated mapping inventory are now present under `EFI-Alt/`. The producer currently adds a fixed 64-page extra reserve to both the bootstrap pool and external store. This is an implementation over-allocation, not a completed kernel VMM capacity derivation. The bootstrap pool's final reserve worksheet and the external mapping/capacity worksheet remain required by approved design §7.3. Keep this document's original milestone history below; do not read its earlier “not yet implemented” wording as current source status.

## Scope and independence

Implemented:
- `EFI-Alt/X64PageTables.h`
- `EFI-Alt/X64PageTables.c`
- `Tests/X64PageTablePlanValidation/X64PageTablePlanValidation.c`
- `Tests/X64PageTablePlanValidation/X64PageTablePlanValidation.vcxproj`
- `Tests/X64PageTablePlanValidation/Run-X64PageTablePlanValidation.cmd`

The analyzer is standalone C17 and has no dependency on the current EFI producer, kernel C++ implementation, EDK-II headers, or firmware services. It consumes only caller-supplied mapping ranges and the already validated physical-address limit. It performs no allocations and writes no page-table memory.

The current producer files `EFI/main.c` and `EFI/X64Paging.h` were consulted only as prohibited-reuse reference points in the approved design/source audit. No implementation helper or fixed table-store constant was copied. The selected recursive index is 509, not the current producer's 510.

## Mapping-plan contract

Each range describes:
- page-aligned virtual base;
- page-aligned physical base;
- nonzero page-multiple length;
- exact leaf PTE flags.

The first implementation deliberately supports only 4 KiB leaf mappings. This matches the current kernel's `CloneTable` behavior, which rejects large-page entries at intermediate levels. Large-page eligibility/splitting is therefore not enabled; any future support must first update the kernel contract or continue emitting 4 KiB leaves.

The analyzer rejects:
- unaligned or empty ranges;
- arithmetic overflow;
- noncanonical ranges or ranges crossing the canonical hole;
- physical extents beyond the exclusive CPU physical-address limit;
- recursive PML4 slot 509;
- unknown PTE flags, user mappings, and writable-executable leaves;
- conflicting virtual overlaps (different physical backing or leaf flags).

Consistent duplicate/overlapping virtual descriptions are accepted and counted once. Different virtual addresses may alias the same physical pages only when their exact leaf flags match; this deliberately conservative rule prevents a physical page from becoming writable through one alias and executable through another, and keeps cache attributes consistent.

## Distinct hierarchy-page derivation

For every range, it derives three flattened index intervals:

- PDPT pages: distinct PML4 indices, `(VA >> 39) & 0x1ff`.
- PD pages: distinct (PML4, PDPT) pairs, `(VA >> 30) & 0x3ffff`.
- PT pages: distinct (PML4, PDPT, PD) triples, `(VA >> 21) & 0x7ffffff`.

Intervals from all ranges are sorted and unioned, so shared ancestors are counted once. The intervals are bounded by the 48-bit canonical halves; a range may not cross the canonical hole.

The external live hierarchy requirement is:

`ExternalRequired = PDPTPages + PDPages + PTPages`

The root PML4 page is separate and lives inside the bootstrap arena's page-table pool. The recursive PML4 entry points back to that root and does not require another table page.

The external producer-table capacity is:

`ExternalCapacity = ExternalRequired + max(ceil(ExternalRequired / 4), 4)`

This applies the required 25% reserve, rounded up, with a minimum of four pages. Every external live page must be separately allocated/tracked and remain outside the bootstrap pool.

## Bootstrap pool budget — deliberately not finalized

The current kernel's `BuildKernelOwnedAddressSpace` allocates a candidate kernel root, then clones every non-root producer table into the bootstrap pool. The producer root itself is also resident in that pool and is skipped by the allocator. Therefore the minimum pool needed for the handoff/clone path is:

`BootstrapPoolMinimum = 2 pages + ExternalRequired`

The two fixed pages are the live producer root and the candidate kernel root; `ExternalRequired` is one destination page for each non-root producer table. The analyzer reports this minimum as `BootstrapPoolMinimumPages`. This is **not** the final pool capacity: a separately justified kernel VMM growth reserve must still be derived from the kernel-facing early VMM capacity requirement and added explicitly. Do not merge that reserve into the external producer-table budget or copy the current producer's fixed 128-page allocation. Final pool sizing and its worksheet remain open.

## Tests

The isolated test harness contains 33 named assertions covering:
- one-page path counts and both capacity budgets;
- 2 MiB, 1 GiB, and 512 GiB boundary crossings;
- shared ancestor counting and distinct PML4 paths;
- upper canonical addresses and canonical-hole rejection;
- recursive-slot rejection;
- physical overflow and exclusive-limit enforcement;
- alignment and zero-length rejection;
- executable read-only and writable NX policy;
- W+X, user, and unknown-flag rejection;
- conflicting virtual overlaps and consistent duplicate overlap;
- different-virtual-address physical aliases with conflicting W^X/permission policy rejected, and identical-policy aliases accepted.

The owner must run the test runner in Debug and Release and provide the output. No build or runtime result is claimed by this source commit.

## Next implementation gates

1. Owner Debug and Release test runs; fix any failures before proceeding.
2. Claude second-architect review of the planner and test harness.
3. Decide and document the kernel VMM growth reserve separately from the exact clone minimum.
4. Build the concrete producer mapping inventory (kernel PE sections, headers, boot metadata, arena, both stacks, framebuffer, and all tracked live allocations), with exact per-range permissions and page-granular backing.
5. Only after that inventory and the two budgets are approved, implement table allocation, 4 KiB page-table writes, recursive mapping, duplicate-map rejection, effective-permission self-walk, and explicit exhaustion halt.

Protocol v3 remains active. Protocol v4 remains validation-only. No existing EFI producer, kernel ABI, PMM policy, or boot path was changed.
