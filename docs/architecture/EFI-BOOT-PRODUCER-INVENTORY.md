# EFI Boot Producer — Allocation Inventory and v4 Implementation Plan

Status: allocation inventory complete; page-backed protocol storage and producer-side v4 descriptor construction are implemented behind the existing v3 handoff. The v3 ABI, magic/version, memory-map translation, and kernel consumer remain unchanged.

## 1. Purpose

Protocol v4 resource descriptors must describe exact page-backed physical extents. The EFI producer must not infer allocation ownership from arbitrary pointers, treat pool objects as independent page allocations, or mark untracked EFI loader memory reclaimable.

This document records the current x86-64 EFI producer allocation inventory and the implementation sequence for Phase 1.3.5.

## 2. Current allocation inventory

The inventory below is based on `EFI/main.c` and `EFI/X64Paging.h` on `main`.

| Allocation | EFI allocation method/type | Current lifetime / use | v4 treatment |
|---|---|---|---|
| Kernel PE image | `AllocatePages`, `EfiLoaderCode` | Remains the executing kernel image | Exact image extent; kernel-owned; never automatic; reserved |
| Kernel raw-file staging buffer | `AllocatePages`, `EfiLoaderData` | Supplies PE sections and section headers through `PrepareWinOSX64Handoff`; not mapped into the final kernel address space | Prefer freeing after successful handoff preparation and before final memory-map acquisition; otherwise describe exact extent as producer-owned |
| Bootstrap arena | `AllocatePages`, `EfiLoaderData` | Contains PMM bitmap and kernel page-table pool | Exact arena extent; kernel-owned; never automatic; reserved |
| Dedicated kernel stack allocation | `AllocatePages`, `EfiLoaderData`; 16 usable pages plus two guard pages | Usable 64 KiB stack remains active after handoff; guard pages remain unmapped | Three non-overlapping descriptors: lower guard, usable stack, upper guard. Do not describe all 18 pages with one nonzero virtual base |
| Separate EFI page-table storage | `AllocatePages`, `EfiLoaderData`; 128 pages | Provider-created page-table storage; mapped identity; kernel clones mappings and switches CR3 | Exact extent; producer-owned; release after address-space transition, subject to kernel dependency audit |
| EFI memory-map buffer | `AllocatePool`, `EfiLoaderData` | Used by EFI producer to obtain final map; not consumed by the kernel after handoff | Leave untracked and reserved in the first v4 producer; do not guess its pool backing extent |
| v3 boot-info object | `AllocatePages`, `EfiLoaderData` (one page) | Kernel reads it throughout current v3 boot and PMM/VMM initialization | Exact page extent is now available; v3 structure and handoff remain unchanged |
| WinOS memory-region array | `AllocatePages`, `EfiLoaderData` (page-rounded capacity) | Kernel and PMM retain references to the array | Exact page extent is now available; do not reclaim while the current PMM retains its pointer |
| x86-64 architecture state | `AllocatePages`, `EfiLoaderData` (one page) | Read by the kernel during entry validation and transition | Exact page extent is now available; release only after the consumer proves all state fields are consumed |
| EFI file-info buffer | `AllocatePool`, `EfiLoaderData` | Freed inside `LoadFileIntoRAM` before handoff | Not a live handoff resource |
| Temporary/replaced memory-map and region buffers | `AllocatePool`, `EfiLoaderData` | Old buffers are freed if map capacity grows | Only final live allocations matter; untracked pool backing remains reserved |
| Resource descriptor array | `AllocatePages`, `EfiLoaderData` (16-entry capacity) | Built and validated by the EFI producer, but not passed through the active v3 header | Its own complete backing pages are described exactly once; v3 remains active until a v4-aware kernel exists |

## 3. Key findings

1. The current producer has five page-allocation families relevant to the handoff: kernel image, raw kernel staging buffer, bootstrap arena, dedicated stack plus guards, and the separate 128-page page-table allocation.
2. The final EFI memory-map buffer remains pool-backed and untracked. The boot-info object, memory-region array, and architecture-state block have now been moved to exact page-backed allocations. This provides physical extent identity without changing the v3 ABI. The resource descriptor array is not yet implemented.
3. The raw kernel staging buffer is only needed until `PrepareWinOSX64Handoff` has finished using the PE section table. It is not mapped into the final address space. Freeing it before the final memory-map query is a viable way to avoid carrying it as a live v4 resource, provided the implementation confirms no later use of `KernelRaw` or `Section`.
4. The dedicated stack allocation physically contains guard pages, but only the inner 16 pages are mapped. The resource descriptors must split the physical allocation into lower guard, usable stack, and upper guard extents.
5. The active provider root is allocated from the bootstrap arena's page-table pool. The separate 128-page allocation is additional provider page-table storage; these are distinct resources and must never be conflated.
6. EFI pool allocations not explicitly tracked remain reserved. The v4 producer must not promote broad `EfiLoaderData` ranges to reclaimable merely because some known allocations inside them are described.

## 4. Required v4 allocation strategy

For resources that the kernel must identify precisely, use page-backed allocations with recorded physical base and page count:

- Boot-info object (now page-backed in the current v3 producer; the v3 structure remains unchanged)
- WinOS memory-region array (now page-backed, including its capacity growth path)
- Architecture-state block (now page-backed)
- Resource descriptor array (not yet implemented)

The producer must retain each allocation's exact page extent. Capacity calculations, page rounding, and byte-to-page conversion must be overflow-checked.

The EFI memory-map scratch buffer may remain pool-backed and untracked in the first implementation. Its pages remain reserved. Temporary pool objects freed before handoff do not appear in the resource array.

The resource descriptor array is allocated before the final memory-map / `ExitBootServices` attempt. Its backing extent is recorded before descriptors are serialized, and the descriptor array describes its own backing pages exactly once.

## 5. v4 memory-map translation policy

The existing v3 `TranslateEfiMemoryType` and `TranslateEfiMemoryMap` behavior must remain unchanged.

A separate v4 translation path is required. It must:

- Keep `EfiLoaderCode` kernel-image pages reserved.
- Keep all untracked `EfiLoaderData` pages reserved.
- Split EFI memory descriptors at tracked resource boundaries where necessary.
- Mark only fully tracked, producer-owned extents with a defined future release gate as `WINOS_MEMORY_BOOTLOADER_RECLAIMABLE`.
- Keep kernel-owned, shared-read-only, never-automatic, and otherwise non-reclaimable extents reserved.
- Preserve MMIO, bad, ACPI, and conventional-memory classifications.
- Ensure output capacity accounts for descriptor splitting and all arithmetic is checked.

A resource descriptor never overrides an incompatible EFI memory classification. The memory map remains authoritative for broad physical availability.

## 6. ExitBootServices sequencing

The final v4 resource array, v4 boot-info, memory-region storage, architecture-state storage, and all backing allocations must exist before the final memory-map acquisition.

The final loop must preserve the current EFI rule: after a successful final `GetMemoryMap`, perform only local memory operations and assignments before `ExitBootServices`. No allocation, freeing, logging, or other Boot Services calls may occur in that interval.

If the map buffer is too small before the first `ExitBootServices` attempt, grow required buffers and restart the map acquisition. If a failure occurs after an `ExitBootServices` attempt, do not call allocation or other Boot Services to recover.

All v4 descriptor bytes, including reserved fields and extension bytes, must be initialized deterministically before the final handoff.

## 7. Compatibility gate

The current kernel entry, PMM, and VMM accept protocol v3 only. Therefore:

- Do not switch the EFI producer to v4 until a kernel v4-aware dispatcher and consumer are implemented and tested.
- Keep the v3 producer and translator behavior unchanged during producer development.
- Do not send a v4 magic/version to the current v3-only kernel.
- Do not reclaim any producer allocation as part of the producer implementation.
- A future v4-aware kernel must validate the complete resource array and cross-check it against the memory map before using any release condition.

## 8. Implementation sequence

### Phase 1.3.5a — Allocation inventory
Complete. Source audit recorded in this document. No runtime changes.

### Phase 1.3.5b — Page-backed protocol storage
In progress. The boot-info object, memory-region array (including growth), and architecture-state block now use page-backed allocations. The v3 ABI, v3 magic/version, EFI memory-map translation, and kernel consumer remain unchanged. The resource descriptor array is still pending.

### Phase 1.3.5c — Resource descriptor construction
Build and validate non-overlapping descriptors for exact tracked allocations, including the descriptor array's own backing pages and the three-part stack allocation.

### Phase 1.3.5d — v4 memory-map translation
Add a separate v4 translator that splits EFI descriptors and leaves all untracked loader memory reserved. Do not modify v3 translation.

### Phase 1.3.5e — Final handoff sequencing
Integrate resource construction before the final map query, validate map capacity and retry behavior, and keep v4 emission disabled until kernel support is ready.

### Phase 1.3.5f — Producer validation
Add producer-side structural checks and diagnostic markers. Test the v4 producer metadata in a non-booting or explicitly gated path before enabling v4 handoff.

## 8.1 Current producer-side descriptor construction

Phase 1.3.5c adds a page-backed resource array with capacity for 16 descriptors. The EFI producer maps that array into the prepared x86-64 address space, emits its self-descriptor, and validates every entry before the final memory-map / `ExitBootServices` loop.

The current inventory describes:

1. Loaded kernel image.
2. Raw PE staging buffer.
3. Active firmware transition stack.
4. Lower kernel-stack guard page.
5. Usable dedicated kernel stack.
6. Upper kernel-stack guard page.
7. Separate producer page-table storage.
8. Boot-info allocation.
9. WinOS memory-region array allocation.
10. Architecture-state allocation.
11. Bootstrap arena.
12. Resource descriptor array backing pages (self-description).

The producer validates page alignment, nonzero sizes, physical-address bounds, canonical virtual ranges, known kind/ownership/release values, zero reserved fields, and pairwise physical/virtual non-overlap. Unmapped guard pages and the raw staging buffer use `VirtualBase = 0`.

The resource array is currently an internal producer-side validation artifact. The active boot-info header remains v3 and does not expose its address or count. The v3 memory-map translator is unchanged, and no resource is reclaimed. This deliberate gate prevents the current v3-only kernel from receiving a v4 handoff it cannot parse.

## 9. Non-goals

This phase does not:

- Change the current v3 EFI handoff or v3 memory-map translation.
- Add kernel v4 dispatch or resource consumption.
- Reclaim the separate 128-page provider page-table allocation.
- Change PMM policy or free pages based on producer declarations.
- Expose EFI memory descriptors, pool allocator internals, or firmware protocol pointers to the kernel.
- Change the current PE image format, x86-64 entry convention, or framebuffer requirement.
