# Phase 1 — Capacity Reserve Audit

**Status: SUPERSEDED HISTORICAL AUDIT — capacity correction CLOSED.** This document preserves the staged reasoning and provisional decisions made during the reserve investigation. Its earlier conclusions to retain the fixed 64-page addition and its intermediate “validation pending” statements are historical snapshots, not current policy or instructions. The final source-derived formulas, correction, and owner-reported Debug/Release validation are recorded in `docs/architecture/PHASE1-PAGE-TABLE-CAPACITY-WORKSHEETS.md` and `docs/agent-coordination/CURRENT-TASK.md`, closeout gate 6.

## 1. Scope

This audit examines the fixed 64-page addition in `EFI-Alt/main.c` and the source-derived table requirements used by the independent producer. It does not change protocol v3, activate protocol v4, change PMM reclamation, or modify the original EFI producer.

## 2. Existing source-derived producer table budget

`WinOSAltX64AnalyzeMappingPlan` in `EFI-Alt/X64PageTables.c` counts distinct page-table ancestor intervals across the supplied mapping ranges:

- `PdptPagesRequired`: distinct PML4-index intervals, i.e. required PDPT pages.
- `PdPagesRequired`: distinct PDPT-path intervals, i.e. required PD pages.
- `PtPagesRequired`: distinct PD-path intervals, i.e. required PT pages.

Let:

```text
E = PdptPagesRequired + PdPagesRequired + PtPagesRequired
```

The current external producer-table budget is:

```text
ExternalReservePages   = max(4, ceil(E / 4))
ExternalCapacityPages  = E + ExternalReservePages
```

The kernel clone minimum is:

```text
KernelClonePagesRequired = E
BootstrapPoolMinimumPages = 2 + E
```

The two additional bootstrap pages are the producer root and the candidate kernel root. One further destination page is required for every non-root producer table copied by `CloneTable`.

The planner's own comment explicitly says a separate future-growth reserve must be added by final pool policy. This means the clone minimum is not a proof of future runtime-growth capacity.

## 3. What the 64-page constant actually does

In `EFI-Alt/main.c`:

- `WINOS_ALT_HANDOFF_MAPPING_RESERVE_PAGES` is fixed at 64.
- `WinOSAltAllocateAndVerifyBootstrapArena` adds it to the selected bootstrap-pool reserve.
- `WinOSAltBuildAndVerifyPageTables` adds it to both `ExternalReservePages` and `ExternalCapacityPages`.
- The external inventory is statically limited to 512 entries, and the code rejects a resulting external capacity above that limit.

Therefore the effective budgets are:

```text
BootstrapPoolPages = 2 + E + DebugStartupReserve + 64
ExternalCapacity   = E + max(4, ceil(E / 4)) + 64
```

The Debug startup reserve is 30 pages; the Release early-growth reserve constant is 0 pages.

The source inspected in this audit does not derive the value 64 from:
- a maximum number of post-activation mappings,
- a maximum number of new PML4/PDPT/PD regions,
- a defined driver bring-up workload,
- a bounded number of future map operations, or
- a measured worst-case table allocation trace.

The constant is consequently a policy allowance, not a proven capacity bound. Its name does not establish its adequacy.

## 4. Existing mapping-plan coverage

Before the producer hierarchy is built, the combined mapping plan includes:
1. Kernel PE headers and section ranges.
2. EFI-Alt producer PE headers and section ranges, because the producer continues executing after CR3 activation.
3. The usable transition stack (guard pages excluded).
4. Protocol-v3 BootInfo, architecture state, memory-map allocation, and usable kernel stack.
5. The framebuffer mapping with cache-disable policy.
6. The complete bootstrap arena identity mapping.

The combined plan is analyzed after handoff and framebuffer ranges are appended, then analyzed again after the bootstrap arena mapping is appended. Thus the page-table counts include these boot-time mappings. The 64 pages are not needed merely to make room for those ranges: their table hierarchy is already included in the analyzer's (E).

## 5. Runtime-growth mechanics

`VirtualMemoryManager::MapPage` calls `EnsureTable` for the PDPT, PD, and PT levels. Each missing intermediate level consumes one page from the bootstrap page-table pool. A mapping in a completely new PML4 region can therefore consume up to three new table pages. If some ancestors already exist, it consumes fewer; mapping another page inside an existing PT consumes none.

This gives a structural upper bound of three pages per newly introduced PML4 region, but it does not give a total workload bound. A finite reserve requires an explicit limit on how many new regions may be introduced after the pool is handed to the kernel.

The inspected kernel entry path builds and activates the kernel-owned address space before the Debug post-switch VMM test suite. Those tests deliberately exercise mapping operations. The Release path excludes the Debug startup preflight suite. The AudioDriver source contains a `MapPage` call for MMIO, but this audit has not established that the driver is initialized by the current kernel entry path or established a bounded set of future driver mappings.

Consequently, counting all test call sites as permanent production demand would overstate Release requirements, while ignoring all post-activation growth would understate Debug and future driver demand.

## 6. External table-store reserve is a separate question

The external table store holds the producer's non-root page-table pages and has a 25% reserve (minimum four pages) above the analyzer's exact (E). The kernel's clone destinations are allocated from the bootstrap pool, not from the external producer store.

The source inspected here does not show that the additional 64 external pages are consumed by kernel cloning or by post-activation `MapPage` growth. A defensible external-store reserve must instead be derived from producer-side hierarchy construction and any documented producer allocations beyond the analyzed mapping plan. No such 64-page workload derivation was found in the inspected paths.

## 7. Historical capacity conclusion (superseded by §13 and the owner-facing worksheet)

| Item | Source-backed conclusion |
|---|---|
| Exact producer hierarchy | Derived by distinct-interval counting in `WinOSAltX64AnalyzeMappingPlan` |
| External base reserve | `max(4, ceil(E / 4))` |
| Kernel clone minimum | `2 + E` |
| Debug startup-test reserve | 30 pages, documented as Debug-only |
| Release early-growth reserve constant | 0 pages |
| Additional fixed handoff reserve | 64 pages added to both allocations; no source-derived workload bound found |
| Maximum per new PML4 region | At most 3 intermediate table pages, if all three levels are absent |
| Total future-growth requirement | Not derivable until the post-activation mapping workload/region limit is specified |

**Historical decision at this audit stage:** retain the existing 64-page behavior pending a bounded workload analysis. This provisional decision was later superseded by the source call-order audit and owner-facing worksheet in §13; the fixed addition was removed and validated.

## 8. Evidence required at the time (historical; later closed)

1. Enumerate all non-test post-activation mapping call paths reachable in the intended Phase 1 kernel configuration.
2. Identify which paths are actually initialized in the current entry flow versus merely declared or implemented.
3. For each bounded mapping workload, calculate newly introduced PML4, PDPT, and PD indices against the initial mapping inventory; do not simply multiply page count by three.
4. Establish whether the external producer hierarchy can grow after its final mapping-plan analysis. If it cannot, document that and derive its capacity from (E) and the existing reserve policy.
5. Add a worksheet/test that checks the resulting capacity against the 512-entry external inventory limit and bootstrap pool size arithmetic.
6. Only then decide whether the 64-page addition is justified, needs a different bound, or should be removed from one or both allocations.

## 9. Source locations reviewed

- `EFI-Alt/X64PageTables.c`: `WinOSAltX64AnalyzeMappingPlan`, distinct interval counts, external reserve, clone minimum.
- `EFI-Alt/X64PageTables.h`: mapping-range limit and Debug/Release startup reserve constants.
- `EFI-Alt/main.c`: fixed 64-page constant, bootstrap reserve addition, external capacity addition, mapping-range construction, handoff/framebuffer/bootstrap mapping append.
- `Kernel/Architecture/x86_64/VirtualMemoryManager.cpp`: `EnsureTable`, `MapPage`, clone and address-space activation.
- `Kernel/Boot/KernelEntryV2.cpp`: kernel initialization order and Debug-only post-switch VMM tests.
- `Kernel/Drivers/Audio/AudioDriver.h`: an MMIO `MapPage` call; initialization reachability remains unproven in this audit.


## 10. Follow-up: reachable post-activation growth paths

A second pass traced the current kernel entry sequence and the actual mapping call sites.

### 10.1 Current startup ordering

KernelEntryV2.cpp performs the Debug VMM startup-preflight tests **before** BuildKernelOwnedAddressSpace and ActivateKernelOwnedAddressSpace. Those tests create their test mappings in the producer-supplied hierarchy. The clone then copies those already-created table pages into the kernel pool.

After the CR3 switch, Debug runs the smoke test and repeats the mapping/edge/range-unmap/alias/basic/large-page checks. The relevant test virtual-address hierarchies were already created by the pre-switch tests and are present in the cloned hierarchy. Repeating the same tests therefore does not require new intermediate page-table pages, assuming the pre-switch test suite and post-switch suite continue using the same address constants (as the current source does).

Release excludes WINOS_DEBUG_RUN_STARTUP_PREFLIGHT_TESTS; it does not run these post-switch test mapping paths.

### 10.2 Non-test MapPage call-site result

The repository search found the VMM implementation and the Debug test call sites. The only other concrete MapPage call found was AudioDriver.h, which is a dormant header and is not included by any current translation unit; the repository's development context explicitly records that qualification. It is therefore not a reachable Phase 1 startup mapping workload.

No currently reachable production post-activation MapPage call was identified in the inspected kernel entry path. This is a bounded statement about the current source/configuration, not a promise about future drivers or dynamically loaded components.

### 10.3 Refined reserve conclusion

For the current Phase 1 startup path:

- **Debug bootstrap pool:** the 30-page Debug reserve accounts for the 15 pre-clone test-created source tables plus 15 clone destinations. The post-switch repetition does not add another 30 pages because those hierarchies are already cloned.
- **Release bootstrap pool:** the current startup path has no identified post-activation production mapping workload. The source-defined early-growth reserve is zero. The fixed extra 64 pages are therefore not justified by the current Release startup call graph.
- **External producer store:** it is used to build the producer hierarchy from the analyzed mapping plan. The inspected flow does not identify a post-analysis producer mapping workload that would consume 64 extra pages. The existing max(4, ceil(E/4)) reserve remains the only source-derived external reserve.

This narrows the remaining uncertainty: a future-driver quota is a future kernel policy question, not a demonstrated Phase 1 boot requirement. It should not be silently charged to the current independent producer.

**Still do not change the constant in this audit.** Before changing it, inspect the exact allocation and page-table-builder call ordering around WinOSAltBuildAndVerifyPageTables, confirm no producer mappings are appended after the final analyzer invocation, and run the focused Debug/Release plan and EFI-Alt QEMU gates after any eventual code change.

## 11. Final producer call-order audit and driver scope

The current `EFI-Alt/main.c` call order was traced from the continuation:

1. Kernel PE mappings, producer PE mappings, and the usable transition stack are assembled and analyzed.
2. Initial memory-map sizing and protocol-v3 handoff allocation occur.
3. Handoff-resource and framebuffer mappings are appended; the mapping plan is analyzed again.
4. The bootstrap arena is sized and allocated using that analyzed table budget plus the selected pool reserve.
5. The complete bootstrap arena is appended as an identity mapping; the mapping plan is analyzed again.
6. `WinOSAltBuildAndVerifyPageTables` allocates the external table store and builds/verifies the producer hierarchy from the final `Load->MappingRanges` and `Load->TableBudget`.
7. The kernel source-file buffer is released, then final memory-map and owned-range validation runs.
8. EBS orchestration obtains fresh snapshots and validates the existing hierarchy and handoff. It does not append mapping ranges or rebuild/grow the producer hierarchy.

No mapping range is appended after the final analyzer invocation in step 5. The page-table builder re-runs the analyzer and requires the external store's page count to equal the resulting capacity. Thus the external store's exact hierarchy demand is already represented by E; the additional 64 pages are not needed to cover a later producer mapping append in the current flow.

The AudioDriver `MapPage` occurrence is not part of this Phase 1 boot workload. The audio driver is not integrated or initialized by the current startup path, and no audio-driver mapping is appended to the EFI-Alt producer plan. Future driver integration must define its own kernel mapping-growth policy and must not be silently treated as a Phase 1 producer requirement.

### 11.1 Refined allocation finding

- **Bootstrap arena:** the arena is sized after handoff and framebuffer mappings are included, then the arena itself is appended and the plan is re-analyzed before page-table construction. The 64-page addition is therefore not needed to cover omitted boot-time mapping ranges. The only currently source-derived additional bootstrap demand is the 30-page Debug preflight/clone reserve; Release's declared early-growth reserve is zero.
- **External table store:** the final producer hierarchy is built from the fully analyzed mapping plan. Its documented reserve is already `max(4, ceil(E/4))`. No post-analysis producer hierarchy growth path was found. The additional 64 pages are not justified by the current producer call order.
- **Policy boundary:** this is a source-derived finding for the current Phase 1 startup configuration. It does not establish future runtime driver quotas or a general-purpose kernel VMM growth policy.

**Decision remains unchanged in this audit:** do not modify the 64-page constant until the proposed allocation change is treated as a code change with focused Debug/Release validation and end-to-end EFI-Alt QEMU acceptance. The call-order question is now closed; the remaining question is whether the project wants to remove the unjustified policy allowance or retain it as deliberate unused headroom. No source or allocator policy was changed by this audit update.

## 12. Runtime relocation observability added

EFI-Alt now emits explicit debugcon records immediately before kernel transfer:

- `WINOS_ALT_KERNEL_LOAD_BASE`
- `WINOS_ALT_KERNEL_PREFERRED_BASE`
- `WINOS_ALT_KERNEL_RELOCATION` (`NOT_REQUIRED`, `APPLIED_POSITIVE`, or `APPLIED_NEGATIVE`)
- `WINOS_ALT_KERNEL_RELOCATION_DELTA` (unsigned magnitude)

This makes the live relocation result directly auditable rather than inferred by subtracting the logged entry point from the PE entry-point RVA. **Historical status at the time of this entry:** runtime confirmation was pending. The retained Debug QEMU trace later confirmed the nonpreferred load base and negative relocation delta, as recorded in §14 and CURRENT-TASK.md closeout gate 5.



## 13. Owner-facing capacity worksheet and reserve correction (2026-12-21)

The detailed, current worksheets are now in `docs/architecture/PHASE1-PAGE-TABLE-CAPACITY-WORKSHEETS.md`. That document supersedes the earlier provisional “retain 64 pages” decision above.

The source-derived current-startup capacities are:

- Bootstrap pool, Release: `2 + E`.
- Bootstrap pool, Debug: `2 + E + 15 pre-clone test source tables + 15 clone destinations = 32 + E`.
- External producer store: `E + max(4, ceil(E/4))`, bounded by the 512-entry inventory.

The unexplained fixed 64-page increment was removed from both bootstrap and external-store sizing in commit `abd2532a73ea1ba33d1579dd5efe0b2d855d7367`. This keeps the Debug-only 30-page test allowance separate from the external store's 25%/minimum-four-page guard reserve. No future-driver quota is implied.

**Historical status at the time of this entry:** validation was pending. The focused Debug/Release harnesses, EFI-Alt builds, and QEMU runs subsequently passed; closeout gate 6 is closed as recorded in the current tracker.

## 14. Relocation trace runtime confirmation

The checked-in Debug QEMU debugcon log now contains the explicit load-base, preferred-base, relocation-kind, and delta records emitted by EFI-Alt. The observed values are:

- Actual load base: `0x3E1F5000`.
- Preferred base: `0x140000000`.
- Relocation: `APPLIED_NEGATIVE`.
- Delta magnitude: `0x101E0B000`.
- Entry point: `0x3E1FFA20`.

This closes the explicit relocation-observability gate for the retained Debug trace. The source already emitted these records; no additional relocation instrumentation was required. The owner also confirmed the Release EbsRetryTest run reached kernel and framebuffer checks, but the retained numeric trace referenced above is the checked-in Debug run.
