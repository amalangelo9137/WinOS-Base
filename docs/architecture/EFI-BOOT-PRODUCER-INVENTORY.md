# EFI Boot Producer — Allocation Inventory and v4 Implementation Plan

Status: page-backed protocol storage, producer-side resource descriptors, and a separate v4 memory-map translator are implemented as internal validation behind the existing v3 handoff. The v3 ABI, magic/version, v3 translator, and kernel consumer remain unchanged.

## 1. Purpose

Protocol v4 resource descriptors must describe exact page-backed physical extents. The EFI producer must not infer allocation ownership from arbitrary pointers, treat pool objects as independent page allocations, or mark untracked EFI loader memory reclaimable.

This document records the current x86-64 EFI producer allocation inventory and the implementation sequence for Phase 1.3.5.

## 2. Current allocation inventory

The inventory below is based on `EFI/main.c` and `EFI/X64Paging.h` on `main`.

| Allocation | EFI allocation method/type | Current lifetime / use | v4 treatment |
|---|---|---|---|
| Kernel PE image | `AllocatePages`, `EfiLoaderCode` | Remains the executing kernel image | Exact image extent; kernel-owned; never automatic; reserved |
| Kernel raw-file staging buffer | `AllocatePages`, `EfiLoaderData` | Supplies PE sections and section headers through `PrepareWinOSX64Handoff`; freed immediately after successful handoff preparation | Not included in the live resource inventory; its pages return to firmware before final memory-map acquisition |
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
2. The final EFI memory-map buffer remains pool-backed and untracked. The boot-info object, memory-region array, architecture-state block, and resource descriptor array use exact page-backed allocations. The v3 ABI remains unchanged.
3. The raw kernel staging buffer is only needed until `PrepareWinOSX64Handoff` has finished using the PE section table and copying/relocating the image. It is freed immediately after successful handoff preparation, before resource inventory construction and the final memory-map query. No later code uses `KernelRaw` or the section-table pointer.
4. The dedicated stack allocation physically contains guard pages, but only the inner 16 pages are mapped. The resource descriptors must split the physical allocation into lower guard, usable stack, and upper guard extents.
5. The active provider root is allocated from the bootstrap arena's page-table pool. The separate 128-page allocation is additional provider page-table storage; these are distinct resources and must never be conflated.
6. EFI pool allocations not explicitly tracked remain reserved. The v4 producer must not promote broad `EfiLoaderData` ranges to reclaimable merely because some known allocations inside them are described.

## 4. Required v4 allocation strategy

For resources that the kernel must identify precisely, use page-backed allocations with recorded physical base and page count:

- Boot-info object (now page-backed in the current v3 producer; the v3 structure remains unchanged)
- WinOS memory-region array (now page-backed, including its capacity growth path)
- Architecture-state block (now page-backed)
- Resource descriptor array (implemented as a page-backed, self-described 16-entry array)

The producer must retain each allocation's exact page extent. Capacity calculations, page rounding, and byte-to-page conversion must be overflow-checked.

The EFI memory-map scratch buffer may remain pool-backed and untracked in the first implementation. Its pages remain reserved. Temporary pool objects freed before handoff do not appear in the resource array.

The resource descriptor array is allocated before the final memory-map / `ExitBootServices` attempt. Its backing extent is recorded before descriptors are serialized, and the descriptor array describes its own backing pages exactly once.

## 5. v4 memory-map translation policy

The existing v3 `TranslateEfiMemoryType` and `TranslateEfiMemoryMap` behavior remains unchanged.

A separate `TranslateEfiMemoryMapV4` path is implemented for internal validation. It:

- Keep `EfiLoaderCode` kernel-image pages reserved.
- Keep all untracked `EfiLoaderData` pages reserved.
- Split EFI memory descriptors at tracked resource boundaries where necessary.
- Mark exact tracked producer-owned extents with a defined release gate as `WINOS_MEMORY_BOOTLOADER_RECLAIMABLE` when their EFI type is loader data or boot-services code/data.
- Keep kernel-owned, shared-read-only, never-automatic, and otherwise non-reclaimable resource extents reserved, including when they sit inside a generally reclaimable EFI range.
- Preserve MMIO, bad, ACPI, and conventional-memory classifications.
- Ensure output capacity accounts for at most two additional segments per resource descriptor, and check all arithmetic.

The translator validates sorted, non-overlapping EFI descriptors and complete coverage of every resource extent. The final boot loop runs this translator against the current map, then immediately runs the unchanged v3 translator over the same output buffer before constructing the active v3 handoff. Thus v4 policy is exercised without changing the memory map seen by the current kernel.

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
Complete. Boot info, the memory-region array (including growth), architecture state, and the resource descriptor array use page-backed allocations. The v3 ABI, v3 magic/version, v3 translator, and kernel consumer remain unchanged.

### Phase 1.3.5c — Resource descriptor construction
Complete. The producer builds and validates 11 non-overlapping descriptors for exact tracked allocations, including the descriptor array's own backing pages and the three-part stack allocation. The consumed raw PE staging allocation is freed before inventory construction and is not described.

### Phase 1.3.5d — v4 memory-map translation
Implementation complete; pending local build and QEMU validation. A separate v4 translator splits EFI descriptors at resource boundaries, preserves non-reclaimable resource extents as reserved, and leaves untracked loader data reserved. The unchanged v3 translator remains the active handoff path.

### Phase 1.3.5e — Final handoff sequencing
Integrate resource construction before the final map query, validate map capacity and retry behavior, and keep v4 emission disabled until kernel support is ready.

### Phase 1.3.5f — Producer validation
Complete (runtime preflight passed). Added an isolated EFI-startup preflight for `TranslateEfiMemoryMapV4` using synthetic descriptors and resource metadata; the active v3 handoff is not modified. The suite checks exact resource-boundary splitting, producer/kernel ownership classification, preservation of untracked loader-data reservations, and `NEVER_AUTOMATIC` handling. Negative cases cover map gaps, overlapping and unsorted descriptors, incompatible conventional-memory coverage, insufficient output capacity, and nonzero reserved resource metadata. Each case emits a named PASS/FAIL marker and the suite emits COMPLETE/FAILED. Source commit: `02e9c5dca34061b9d70fc86d472d95e0d3c51742`. Owner's QEMU log confirms all eight named PASS markers and the suite COMPLETE marker. The separate six-pixel framebuffer result was not included in the report.

## 8.1 Current producer-side descriptor construction

Phase 1.3.5c adds a page-backed resource array with capacity for 16 descriptors. The EFI producer maps that array into the prepared x86-64 address space, emits its self-descriptor, and validates every entry before the final memory-map / `ExitBootServices` loop. The final loop also rebuilds the inventory if memory-map growth replaces the page-backed memory-region array.

The current inventory describes 11 allocations:

1. Loaded kernel image.
2. Active firmware transition stack.
3. Lower kernel-stack guard page.
4. Usable dedicated kernel stack.
5. Upper kernel-stack guard page.
6. Separate producer page-table storage.
7. Boot-info allocation.
8. WinOS memory-region array allocation.
9. Architecture-state allocation.
10. Bootstrap arena.
11. Resource descriptor array backing pages (self-description).

The raw PE staging allocation is freed after `PrepareWinOSX64Handoff` succeeds, so it is absent from the final resource inventory.

The producer validates page alignment, nonzero sizes, physical-address bounds, canonical virtual ranges, known kind/ownership/release values, zero reserved fields, and pairwise physical/virtual non-overlap. Only the two unmapped guard pages use `VirtualBase = 0`; the raw staging allocation is freed before descriptor construction.

The resource array and v4-translated memory map are currently internal producer-side validation artifacts. The active boot-info header remains v3 and does not expose the resource-array address or count. The v4 translation result is overwritten by the unchanged v3 translation before the active handoff is built. No resource is reclaimed. This deliberate gate prevents the current v3-only kernel from receiving a v4 handoff it cannot parse.


## 8.2 Memory-region array growth mapping lifetime

The EFI map-growth path now removes the old page-backed region-array identity mapping before returning its physical pages to firmware. The unmap helper validates the complete range first, requiring every 4 KiB leaf to be present and to map the same physical page as its virtual address. Only after the full-range validation succeeds are the leaf entries cleared. Intermediate page-table pages are retained; they remain part of the provider's page-table allocation and are harmlessly unused until the kernel later clones the hierarchy.

The provider page tables are constructed but are not active in CR3 during this EFI growth path. Therefore editing their leaf entries does not require a TLB invalidation. The replacement region array is allocated and mapped/permission-verified while the old array is still mapped and allocated. Only after the replacement mapping is proven does the producer remove the old identity mapping and free its pages; it then frees the old memory-map scratch pool, publishes the replacement pointers/capacities, and rebuilds the resource descriptor array. This keeps the previous metadata backing intact if replacement mapping fails. Any unmap, free, map, or verification failure halts the loader rather than continuing with inconsistent metadata.

The old memory-map scratch pool is freed after the replacement region-array mapping is verified. The active v3 handoff, v3 memory-map translation, v4 validation-only policy, and reclamation policy are unchanged.

## 9. Non-goals

This phase does not:

- Change the current v3 EFI handoff or v3 memory-map translation.
- Add kernel v4 dispatch or resource consumption.
- Reclaim the separate 128-page provider page-table allocation.
- Change PMM policy or free pages based on producer declarations.
- Expose EFI memory descriptors, pool allocator internals, or firmware protocol pointers to the kernel.
- Change the current PE image format, x86-64 entry convention, or framebuffer requirement.


## 10. Kernel-side v4 validation gate

The kernel now contains a separate validation-only v4 metadata validator and synthetic preflight suite in `Kernel/Boot/KernelEntryV2.cpp`. It checks the v4 header, metadata ranges, descriptor sizing, resource enums, page alignment, physical limits, canonical virtual ranges, overlap, reserved fields, and ownership/release consistency. This code runs as a preflight before the unchanged v3 transition validation; it does not enable v4 dispatch, use v4 regions for PMM, or reclaim any resource. The validator now rejects overlapping virtual ranges among the four independently referenced metadata buffers, validates memory-map entry ordering, disjointness, page alignment, type, reserved fields, and physical bounds, and requires every resource extent to be fully covered by memory-map regions with the classification implied by its ownership/release contract. Synthetic tests cover aliases, malformed map entries, classification mismatches, and coverage gaps. Implementation commits: `0f71153a8a3996bc67f2d4d30fabfb588b8a64dd`, `1481e0e19cc92ef5b10d1a5cebc1714672380bb6`, `56e9bb4409c887c1dd78d8118ccabea65b00e958`. Local build and runtime confirmation pending. Earlier metadata preflight commits: `78fbc4410da5fd7f27efc568d865fe1386f57b3a`, `35c7d65f57094d090e6637e27e77a9aa8cf616e9`, `8bae1382116066e278bc9684955bc468c5d5b761`. Owner supplied all 29 named `KM:BOOTV4:PREFLIGHT:PASS` markers and `KM:BOOTV4:PREFLIGHT:COMPLETE`; kernel-side metadata preflight passed at runtime. The submitted log did not include framebuffer pixel markers. This remains validation-only; v3 dispatch is active and no v4 resource reclamation is enabled.


## 9. Kernel-side metadata backing-identity prerequisite — 2026-12-12

The v4 kernel validator currently proves canonicality, arithmetic safety, pairwise virtual-range disjointness, physical resource non-overlap, and complete resource coverage by the translated memory map. It does **not** prove that a metadata virtual address is mapped, readable, or translated to the physical extent named by its resource descriptor.

This cannot safely be added by calling the current VirtualMemoryManager from the existing v4 preflight:

- KernelStartV2 runs RunBootProtocolV4MetadataPreflightTests before VirtualMemoryManager::Initialize; Translate explicitly returns false until initialization.
- The active production entry path is still protocol v3. The v4 validator is exercised with synthetic structures and is not an active v4 dispatcher.
- The validator must not dereference a v4 memory-map/resource pointer until the backing pages have been proven accessible. Using the current VMM to prove those same pointers would therefore be circular.
- The producer's resource descriptors contain physical and virtual bases, but descriptor metadata alone is not evidence that the active CR3 maps the virtual range to that physical range.

A future v4 consumer needs an explicit, independently validated early-boot mapping verifier. It must be able to safely inspect the active page-table hierarchy and translate the boot-info, memory-map, architecture-state, and resource-array ranges before dereferencing them. That likely requires a narrowly scoped pre-VMM page-table walker with a trusted root and safe physical access strategy, or an earlier producer/kernel contract that supplies independently verifiable mapping evidence. Do not treat identity-mapping assumptions or canonical virtual addresses as proof.

Until that prerequisite exists, keep v4 validation-only, keep v3 dispatch active, and do not reclaim resources. The existing 40-case suite remains the safe isolated coverage for arithmetic, canonicality, virtual alias rejection, resource extent validation, and memory-map coverage; it does not claim to test live page-table backing identity.


## 11. Source-audited page-table allocation lifetime — 2026-12-12

The separate 128-page EFI page-table allocation is identity-mapped read/write/NX by `PrepareWinOSX64Handoff` and described in the v4 diagnostic resource array as producer-owned, releasable after address-space transition. The kernel's `CloneTable` deep-copies all intermediate tables into the bootstrap arena's page-table pool; leaf mappings are copied unchanged. `CompareTables` validates the new hierarchy, and the active audit proves its intermediate table pages are pool-backed. After CR3 activation, the VMM state points to the kernel-owned root/pool and has no field retaining the old allocation pointer.

Important limitation: because the old allocation's identity mapping is a leaf mapping, it is preserved in the cloned kernel hierarchy. It is no longer used as paging structures, but it remains mapped. No unmap/reclaim code has been added.

The active v3 translator maps `EfiLoaderData` to `RESERVED` (the default case), not `BOOTLOADER_RECLAIMABLE`. The v4 translator's exact resource classification is diagnostic-only. The current PMM frees only `USABLE` pages and `FreePage` rejects non-USABLE pages. Thus v3 cannot reclaim this allocation today.

Disposition: retain it. Before any future reclamation, the kernel must prove all references are gone, verify and remove the old identity mapping from the active root, consume a versioned resource descriptor, and add a tested PMM policy for the relevant memory class. No v3 ABI or reclaim behavior changed.
