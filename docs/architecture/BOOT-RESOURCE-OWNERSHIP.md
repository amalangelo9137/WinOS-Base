# WinOS Boot-Producer Resource Ownership Contract

Status: architecture contract draft for the next boot-protocol revision. This document does not change protocol v3, the current EFI handoff, or the kernel ABI. Protocol-v3 behavior remains the compatibility baseline until a separately reviewed versioned extension is implemented.

## 1. Purpose

The boot producer temporarily allocates memory to load and enter the kernel. The kernel must be able to identify those allocations, understand which components still depend on them, and reclaim only the ranges whose release conditions have been satisfied.

The contract is producer-neutral. EFI is one producer; a future chainloader, firmware-independent loader, or test harness must describe resources using the same generic semantics. The kernel must not interpret EFI memory types, handles, protocols, or descriptor layouts.

The contract solves two separate questions:

1. **Classification:** What allocation is this, and who currently owns it?
2. **Lifetime:** What kernel milestone must be reached before the allocation can be released?

A memory-map type alone is not sufficient to answer both questions. In particular, `WINOS_MEMORY_BOOTLOADER_RECLAIMABLE` says that a range may become reclaimable, but does not identify the allocation or prove that its last consumer has stopped using it.

## 2. Ownership model

Every described resource has exactly one ownership state at handoff:

- **Producer-owned:** The producer allocated or controls the resource. The kernel may read or use it as specified, but must not repurpose it before its release condition.
- **Kernel-owned:** Ownership has been transferred to the kernel. The producer must no longer access or modify it.
- **Shared-read-only:** Both sides may read it during the documented handoff window; neither may mutate it after the handoff is finalized.

Ownership is not inferred from the physical memory-map type. The resource descriptor is authoritative for ownership, while the memory map remains authoritative for physical availability and broad memory classification.

The producer must not describe a range as kernel-owned unless it has relinquished all producer-side references to it.

## 3. Resource descriptor semantics

The next protocol revision should expose a bounded array of fixed-width, naturally aligned resource descriptors. The common descriptor must contain:

| Field | Meaning |
|---|---|
| Physical base | Start of the resource's physical backing |
| Virtual base | Handoff virtual address, or zero if it is not mapped |
| Size | Byte length of the resource |
| Resource kind | Generic purpose from the common enum |
| Ownership | Producer-owned, kernel-owned, or shared-read-only |
| Release condition | The earliest named kernel milestone after which release may be considered |
| Flags | Defined generic attributes; reserved bits must be zero |

All address and size arithmetic must be overflow-checked. Physical ranges must be page-aligned and lie within the described physical-memory map. Virtual ranges must be canonical and mapped when a nonzero virtual base is supplied. Descriptors must not overlap unless a future explicitly defined shared/subrange rule permits it.

The array itself must remain readable for as long as the kernel needs to validate and consume it. Its address, count, stride, version and total span must be validated before any descriptor is dereferenced.

The descriptor array is metadata, not permission to free memory. A release condition is a necessary condition, not an instruction to reclaim immediately.

## 4. Initial generic resource kinds

The initial common resource-kind set should cover:

- Kernel image
- Producer transition stack
- Producer page-table storage
- Boot information
- Memory-map array
- Architecture-state block
- Bootstrap memory arena
- Producer metadata
- Other explicitly identified producer allocation

Kinds describe purpose, not architecture-specific representation. For example, the x86-64 producer page-table storage kind does not expose PML4/PDP/PD/PT formats to the common protocol. Those details remain in architecture-specific state when required.

Unknown resource kinds must be rejected by a consumer that requires a complete ownership audit. They must never be treated as automatically reclaimable.

## 5. Release conditions and dependency gates

The common release-condition set should include:

- **Never automatic:** Keep reserved until an explicit kernel policy releases it.
- **After handoff data consumed:** The kernel has validated and copied every field it needs from the resource and no live pointer refers to it.
- **After stack transition:** The kernel is no longer executing on, or referencing, the producer transition stack.
- **After address-space transition:** The kernel has activated its own address-space root and no longer uses the producer's page-table hierarchy or its backing pages.
- **After explicit kernel release:** The kernel has made a resource-specific decision and completed all required teardown.

The kernel must verify the relevant condition itself. It must not trust a producer's claim that a milestone has occurred, and it must not reclaim a range while any live mapping, pointer, stack frame, page-table entry, DMA operation, or subsystem still depends on it.

A resource may have dependencies beyond its nominal release milestone. The kernel's dependency check takes precedence. For example, a producer page-table allocation is not releasable merely because CR3 changed if the kernel retained a pointer into those tables or is still using a mapping that depends on a table page being edited in place.

## 6. Current x86-64 EFI producer inventory

The current EFI implementation provides the following relevant allocations:

| Resource | Current backing / purpose | Current safe treatment |
|---|---|---|
| Kernel image | Relocated PE image allocated as EFI loader code | Keep; it is the running kernel image |
| Producer page-table storage | 128 pages allocated separately by `WinOSX64InitializePageTables` | Candidate for release after the kernel-owned CR3 transition and dependency audit |
| Bootstrap arena | Contiguous arena containing the PMM bitmap and kernel page-table pool | Kernel-owned; retain |
| Dedicated kernel stack | 64 KiB usable stack, with guard pages in its surrounding allocation | Kernel-owned after stack transition; retain while active |
| Boot-info object | Protocol-v3 handoff structure | Retain until all required fields have been copied or are no longer referenced |
| Memory-map array | Translated WinOS memory-region entries | Retain until PMM and later consumers no longer reference it |
| x86-64 state | Architecture-specific handoff state | Retain until all transition fields have been consumed |
| EFI memory-map buffer and other loader allocations | Producer-side temporary metadata | Keep reserved unless individually identified and proven unused |

The 128-page producer page-table storage is distinct from the bootstrap arena's page-table pool. The active producer root is in the bootstrap pool; the separately allocated 128-page region contains additional live provider-created tables. The kernel clones the mappings into a new hierarchy allocated from the bootstrap pool, activates the new root, and currently retains the old allocation.

The current protocol-v3 memory map conservatively classifies EFI boot-services allocations as `WINOS_MEMORY_BOOTLOADER_RECLAIMABLE`. The PMM does not automatically reclaim that type. This is intentional: v3 does not identify each allocation or encode its precise release gate.

## 7. Proposed treatment of the current page-table allocation

For the current x86-64 path, the future descriptor for the separate 128-page allocation should identify:

- Kind: producer page-table storage
- Ownership at handoff: producer-owned
- Physical base and size: exact allocation returned by the EFI page allocator
- Virtual base: the mapping actually used by the producer, if retained in the final address space
- Release condition: after address-space transition

The kernel may release this range only after all of the following are true:

1. The kernel-owned root is active in CR3.
2. The kernel confirms its active root and recursive mapping refer to the kernel-owned hierarchy.
3. Post-switch mapping and permission tests pass.
4. No kernel data structure retains a pointer to the old producer tables.
5. The kernel's page-table-management code no longer reads or writes the old allocation.
6. The range is still classified as bootloader-reclaimable in the physical memory map and is not covered by another reservation.

The current QEMU test log demonstrates successful activation and post-switch VMM regression tests. It does not, by itself, prove that every old-table pointer has been discarded or authorize freeing the allocation. Therefore v3 continues to retain it.

## 8. Validation requirements for the kernel

Before accepting a future descriptor array, the kernel must validate:

- Protocol version, descriptor-array address, count, stride, alignment and complete byte span.
- Defined resource kinds, ownership values, release conditions and flags.
- Nonzero sizes and non-overflowing physical and virtual ranges.
- Physical alignment and containment within the supplied physical-memory coverage.
- Virtual canonicality and mapping when a virtual address is supplied.
- Descriptor overlap and conflicts with the kernel image, bootstrap arena, active stack, boot info, memory map, architecture state and framebuffer.
- Consistency between resource ownership and broad memory-map classification.
- Required resources for the selected architecture and boot path.
- That no resource marked producer-owned or shared is simultaneously advertised as general usable RAM.

Malformed or ambiguous descriptors must fail closed: keep the affected memory reserved and reject the handoff if a required resource cannot be validated. Never guess an allocation's size or infer it from a nearby memory-map entry.

## 9. Compatibility and migration

- Protocol v3 remains unchanged and supported as the current baseline.
- Do not append fields to the v3 structures or reinterpret existing reserved fields.
- The resource-descriptor array belongs in a new, explicitly versioned protocol revision with a new magic/version and updated ABI size/offset assertions.
- A v4 producer must still provide the existing v3-equivalent boot information and architecture state unless a separately reviewed v4 change explicitly replaces them.
- The kernel must keep the v3 conservative behavior: no automatic reclamation of producer allocations that cannot be identified and proven unused.
- EFI-specific translation stays inside the EFI producer. The kernel consumes only generic resource descriptors and generic memory classifications.

## 10. Non-goals

This contract does not:
- Reclaim the current 128-page allocation in protocol v3.
- Change the current PMM reclaim policy.
- Require an immediate protocol-v4 implementation.
- Expose EFI descriptors or firmware handles to the kernel.
- Define DMA/IOMMU ownership, device hot-plug, runtime firmware services, or ACPI table lifetime beyond the existing memory-map classification.
- Change the current x86-64 entry ABI, PE image format, or framebuffer requirement.

## 11. Source basis

The current allocation and handoff behavior was checked against:

- `Boot/WinOSBootProtocol.h`
- `EFI/main.c`
- `EFI/X64Paging.h`
- `Kernel/Memory/PhysicalMemoryManager.cpp`
- `Kernel/Architecture/x86_64/VirtualMemoryManager.cpp`
- `Kernel/Boot/KernelEntryV2.cpp`
- `WINOS_BOOTLOADER_CONFORMANCE_X64.md`

This document is a proposed architecture contract. It must be reviewed alongside the next protocol revision before being treated as a normative ABI specification.


## 12. Kernel-owned hierarchy post-switch audit checkpoint

After `ActivateKernelOwnedAddressSpace()` changes CR3, the kernel now calls `ValidateActiveKernelOwnedAddressSpace()` before its existing post-switch mapping tests. The audit confirms that the active CR3, VMM root, and kernel-owned root agree; the root page and its virtual alias lie within the kernel's bootstrap page-table pool; the recursive slot is the exact present+writable+NX self-reference; and a full recursive traversal finds every present intermediate table page backed by that pool. The traversal also verifies the mapped leaf count still matches the pre-switch clone-validation count. This establishes that the active hierarchy's page-table pages are kernel-pool-backed rather than shared with the producer's separately allocated page-table storage. It does not prove that no other subsystem retains references to producer storage, and it does not authorize freeing or unmapping that storage. v3 remains active; no v4 dispatch or reclamation.


## 13. Source-audited producer page-table lifetime — 2026-12-12

The separate 128-page allocation is created by `WinOSX64InitializePageTables` with `AllocatePages(EfiLoaderData)`. The producer maps its complete physical range identity-mapped, read/write, and NX in `PrepareWinOSX64Handoff`, and verifies those leaf permissions before handoff. Its resource descriptor is producer-owned with release condition `AFTER_ADDRESS_SPACE_TRANSITION`, but that descriptor is only built for the v4 diagnostic inventory; the active boot-info and memory map remain v3.

Kernel source trace:
- `VirtualMemoryManager::Initialize` stores the active producer root pointer, physical root, recursive index, and the separate bootstrap-arena pool. The root itself is in the arena pool, not in the separate 128-page allocation.
- `CloneTable` traverses the producer hierarchy through recursive aliases and allocates every destination intermediate table from the bootstrap pool. It copies leaf entries, including the identity mappings for the producer's 128-page allocation.
- `CompareTables` validates the cloned tree and checks every destination intermediate table is backed by the bootstrap pool.
- `ActivateKernelOwnedAddressSpace` changes CR3 and then replaces `m_root`, `m_root_physical`, and `m_recursive_index` with the kernel-owned hierarchy. The VMM object has no separate field retaining a pointer to the old producer hierarchy or its 128-page allocation.
- `ValidateActiveKernelOwnedAddressSpace` re-walks the active hierarchy and confirms its intermediate tables are pool-backed. The existing post-switch VMM tests use the new root.

Conclusion, limited to the audited source paths: no persistent VMM pointer to the old producer page-table allocation is retained after the switch. This is not yet a complete reclamation proof. The cloned hierarchy still contains the old allocation's identity mapping because the leaf mapping was copied. A future release path must first verify and remove that mapping from the active kernel hierarchy, prove no other subsystem or asynchronous actor retains a reference, and only then make the physical pages allocatable.

The active v3 translator maps `EfiLoaderData` through the default `RESERVED` case. The v4 translator can classify the exact producer-owned resource as `BOOTLOADER_RECLAIMABLE`, but that translation is diagnostic-only and is not consumed by the active kernel. The PMM currently initializes pages as reserved, frees only `USABLE` regions, and `FreePage` refuses pages outside `USABLE` regions. Therefore there is no active v3 path that can safely return this allocation to the PMM.

**Disposition:** retain the 128-page allocation. Do not unmap or free it in this task. Required future gates: active mapping removal with a range-level preflight, proof that no consumers retain references, a versioned resource handoff consumed by the kernel, and an explicit PMM reclaim policy with tests. QEMU success of the current ownership audit does not satisfy these gates.


## 14. Transactional range-unmap primitive — implementation checkpoint

The x86-64 VMM now exposes `UnmapRange(virtual_base, physical_base, size)`. It accepts only page-aligned, non-overflowing canonical ranges whose virtual pages map one-to-one to the supplied contiguous physical range. It requires the expected active CR3 and supported four-level paging mode, and rejects recursive-slot coverage, overlap with the kernel page-table pool (virtual or physical), the current stack page, and the caller's return address.

The operation disables local interrupts while preserving the caller's original IF state. It performs a complete read-only translation preflight over every page before clearing any leaf PTE; only after all pages match does it clear the leaves and execute `INVLPG` for each page. The VMM remains an early single-core, externally serialized component; this is not an SMP shootdown or locking implementation.

The primitive does **not** free physical frames, reclaim intermediate page-table pages, alter PMM classifications, consume v4 resources, or automatically target the old EFI table allocation. Callers must still prove that no other code, data, device, or asynchronous consumer references the range.

Synthetic/live VMM regression coverage was added to run both before and after the kernel-owned CR3 switch. It checks wrong-physical and missing-page rejection, all-or-nothing behavior, alignment/zero-size rejection, current-stack and recursive-slot protection, successful single-page removal, post-unmap translation failure, double-removal rejection, and frame release by the test harness only after unmapping. Expected markers:
- `KM:VMMTEST:RANGEUNMAP:BEFORE`
- named `KM:VMMTEST:PASS range-unmap-...` assertions
- `KM:VMMTEST:RANGEUNMAP:COMPLETE`
- `KM:VMM:OWNERSHIP:POSTSWITCH:RANGEUNMAP:BEFORE`
- `KM:VMM:OWNERSHIP:POSTSWITCH:RANGEUNMAP:OK`

Implementation commits: `234636900dd247bd78e91732833bc2d60acea98d`, `7c733f76c9d504899e25fa781434f94df93e48d3`, `ddeaab72c7f4fb47d5f8d8ed14fb5c5284d1e785`, `08804da15afed452f278183e9f7b56f2df5dea2e`. A 1024-page maximum bounds local interrupt-disabled latency; the regression suite also checks rejection above this limit. Owner Release x64 build and QEMU/OVMF validation are pending. This primitive is not authorization to reclaim the EFI page-table allocation.


## 15. Range-unmap continuation guard hardening

A follow-up source review found that checking only the caller's return address protects the caller continuation, but does not explicitly protect the instruction stream inside `UnmapRange` itself. The implementation now obtains a continuation address inside the method through a small `__declspec(noinline)` helper and rejects a target range containing that address as well. The caller continuation and current stack checks remain in place.

Implementation commit: `07a66fc4e0a0a647eacb15201513727f25048704`. This hardening has not yet received owner build/QEMU validation. It does not change the no-reclamation disposition.


## 16. Successful multi-page range-unmap regression

The VMM regression suite now exercises a successful two-page `UnmapRange` transaction, not only a one-page success and a multi-page preflight failure. It uses a page-aligned two-page writable kernel-data object, first verifies that its two backing pages translate to contiguous physical pages, maps temporary aliases with matching RW/NX policy, and removes both aliases in one range transaction. The backing pages remain owned by the kernel image and are never returned to PMM. The test verifies both aliases stop translating and a repeated range-unmap is rejected. If setup or the transaction fails, the test attempts to remove any aliases it successfully created.

Implementation commits: `7a4cf98a49f267900c5266325c27754f900b0ded`, `da438ff80575e3f26b3c2c5c7292023f2473a66b`. Expected new assertions: `range-unmap-multipage-backing-contiguous`, `range-unmap-multipage-first-map`, `range-unmap-multipage-second-map`, `range-unmap-multipage-translations`, `range-unmap-multipage-accepted`, `range-unmap-multipage-both-removed`, and `range-unmap-multipage-double-remove-rejected`. This follow-up requires owner Release x64 build/QEMU validation.
