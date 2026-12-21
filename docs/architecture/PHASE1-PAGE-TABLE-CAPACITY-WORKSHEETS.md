# Phase 1 — Page-table capacity worksheets

**Status:** CLOSED — the reserve correction and self-mapping convergence implementation were owner-validated in Debug and Release, including focused harnesses and EFI-Alt QEMU runs. See `docs/agent-coordination/CURRENT-TASK.md`, closeout gate 6, for the retained validation summary.

**Scope:** Current Phase 1 x86-64 startup path only. This worksheet does not define a future driver quota or a general-purpose VMM growth policy. Protocol v3, PMM reclamation policy, and the original EFI producer remain unchanged.

## Worksheet A — Kernel bootstrap page-table pool

### A1. What the pool must hold

The bootstrap arena's page-table pool is shared by the producer's root and the kernel's cloned hierarchy. VirtualMemoryManager::AllocateTable allocates one 4 KiB page per new table and fails when the pool is exhausted.

| Allocation | Pages | Ownership / purpose |
|---|---:|---|
| Producer root | 1 | Active producer hierarchy root; root page is retained in the bootstrap pool |
| Candidate kernel root | 1 | New root created by BuildKernelOwnedAddressSpace |
| Clone destinations | E | One destination page for each distinct non-root producer table copied by CloneTable |
| Debug pre-clone test source tables | 15 | Debug-only MapPage preflight creates 15 distinct intermediate tables in the producer hierarchy |
| Debug clone destinations for those test tables | 15 | CloneTable copies those additional source tables into the kernel-owned hierarchy |
| Release-only startup-test reserve | 0 | Release excludes the startup preflight mapping tests |

Here E = PDPTPagesRequired + PDPagesRequired + PTPagesRequired.

The analyzer's E counts the final EFI-Alt producer mapping inventory. It does not include the 15 Debug-only synthetic mapping tables created later by the kernel preflight tests.

### A2. Distinct-path accounting

MapPage can allocate at most three intermediate tables for a new 512 GiB PML4 region: PDPT, PD, and PT. Shared ancestors are counted once. The current Debug preflight workload creates:

- 9 source tables below the test range beginning at 0x0000600000000000;
- 3 source tables below 0xFFFF800000000000;
- 3 source tables below 0x0000500000000000.

Total Debug source tables: 9 + 3 + 3 = 15.

The same virtual-address paths are exercised again after CR3 activation. Because those paths were already created before cloning and are copied into the new hierarchy, the post-switch repetitions allocate zero additional intermediate tables, provided the test addresses remain unchanged. The current source uses the same constants.

No currently reachable non-test post-activation MapPage call was identified in the Phase 1 startup path. The AudioDriver mapping call is in a dormant header and is not part of this boot configuration. Future driver initialization must define a separate bounded mapping quota rather than borrowing an unexplained Phase 1 reserve.

### A3. Required capacity

| Configuration | Formula | Reason |
|---|---|---|
| Release | 2 + E | Producer root + kernel root + E clone destinations; no startup mapping tests |
| Debug | 2 + E + 15 + 15 = 32 + E | Adds the 15 pre-clone source tables and 15 corresponding clone destinations |

The 30-page Debug increment is a source-derived test reserve, not a future-growth reserve. No additional generic growth reserve is justified by the current Phase 1 startup call graph.

### A4. Ownership and exhaustion

- Producer root and clone pages are owned by the bootstrap pool.
- The kernel's active hierarchy is cloned into pool-owned pages before CR3 activation.
- AllocateTable fails closed when no pool page remains; it does not allocate from the external producer store.
- WinOSAltX64CalculateBootstrapPoolPages must use checked arithmetic for BootstrapPoolMinimumPages + AdditionalReservePages.
- The arena planner must reject arithmetic overflow or a pool extent that cannot be represented/allocated.
- Unused pool pages remain reserved; they are not external producer capacity.

### A5. Arena self-mapping convergence

The initial mapping analysis runs before the bootstrap arena has a physical allocation, so it cannot yet include the arena's identity mapping. The final pool budget must include that mapping because the arena maps its own bitmap and page-table-pool storage.

EFI-Alt therefore uses a bounded sizing-convergence loop:

1. Plan and allocate an arena using the current mapping budget.
2. Refresh and validate the memory map and arena ownership.
3. Temporarily append the candidate arena's complete identity range to the mapping inventory and re-run the pure x64 mapping analyzer.
4. Compare the candidate pool capacity against the resulting final bootstrap minimum.
5. If insufficient, release the candidate and re-plan using the newly derived budget. If sufficient, retain the allocation and let the normal final inventory append/re-analysis proceed.

The temporary range is removed from the live inventory before returning; the caller appends it exactly once through the normal path. Each retry recalculates the budget from the candidate's actual physical base and complete allocation length. The loop is bounded and fails closed if it cannot converge. The Debug-only 30-page test reserve remains additive to the final derived minimum; Release keeps its existing zero-page extra reserve.

## Worksheet B — External producer page-table store

### B1. Exact live hierarchy count

The final mapping inventory is analyzed after kernel, producer, transition-stack, handoff, framebuffer, and complete bootstrap-arena ranges have been appended. No mapping range is appended after this final analysis. EBS retries validate the already-built hierarchy; they do not grow or rebuild it.

The analyzer counts distinct shared ancestors:

| Count | Meaning |
|---|---|
| PDPTPagesRequired | Distinct PML4-index intervals |
| PDPagesRequired | Distinct (PML4, PDPT) intervals |
| PTPagesRequired | Distinct (PML4, PDPT, PD) intervals |

E = PDPTPagesRequired + PDPagesRequired + PTPagesRequired.

The PML4 root is not part of E; it is allocated from the bootstrap pool. Recursive slot 509 points back to that root and consumes no external table page.

### B2. Guard reserve and capacity

GuardReserve = max(4, ceil(E / 4)).

ExternalCapacity = E + GuardReserve.

This is the established minimum-four-page / at-least-25-percent guard reserve. It belongs only to the external producer store. The store's first E pages are consumed by the live producer hierarchy; the guard-reserve pages remain unused.

### B3. Inventory and failure conditions

- Every non-root producer PDPT/PD/PT page is allocated from the external store.
- The builder re-runs the mapping analyzer and requires the store page count to equal ExternalCapacity.
- The store validator checks that the reserve is at least max(4, ceil(E/4)), that the inventory is large enough, and that every page is aligned, identity-addressed, unique, ordered, within the physical/canonical limits, and disjoint from the bootstrap arena.
- The fixed inventory has 512 entries. Allocation fails closed if ExternalCapacity > 512; arithmetic overflow, invalid ownership, or insufficient capacity also fails closed.
- The current call order has no post-analysis producer mapping append or hierarchy-growth operation. EBS retry validation does not consume external reserve pages.

### B4. Reserve conclusion

The existing max(4, ceil(E/4)) policy already provides the approved producer-side guard reserve. The additional fixed 64 pages were not tied to a producer mapping workload and are not needed to cover any mapping omitted from E. They are removed from external-store sizing by the accompanying source change.

## Reserve correction

The unexplained WINOS_ALT_HANDOFF_MAPPING_RESERVE_PAGES = 64 addition is removed from both allocations:

- Bootstrap pool now uses the source-derived Debug increment (30) or Release increment (0), in addition to 2 + E.
- External store now uses exactly the analyzer's E + max(4, ceil(E/4)) capacity, subject to the existing 512-entry limit.

This is a capacity-policy correction, not a protocol or mapping change. The focused Debug/Release test and QEMU validation passed; the corresponding closeout gate is closed.

## Source basis

- EFI-Alt/X64PageTables.c/.h: distinct-ancestor counting, checked bootstrap pool arithmetic, external reserve formula.
- EFI-Alt/main.c: final mapping-plan call order, bootstrap reserve selection, external-store allocation.
- EFI-Alt/ExternalTableStoreUefi.c: external capacity/reserve validation and inventory ownership.
- EFI-Alt/PageTableBuilder.c and PageTableVerifier.c: exact capacity, page ownership, and fail-closed validation.
- Kernel/Architecture/x86_64/VirtualMemoryManager.cpp/.h: AllocateTable, EnsureTable, MapPage, CloneTable, and kernel-owned hierarchy activation.
- Kernel/Boot/KernelEntryV2.cpp: Debug preflight mapping tests and post-activation repetitions.
- docs/architecture/INDEPENDENT-PRODUCER-MAPPING-INVENTORY.md: detailed mapping inventory and 15+15 Debug table accounting.
