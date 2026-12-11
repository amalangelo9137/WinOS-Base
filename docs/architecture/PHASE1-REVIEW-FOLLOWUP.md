# Phase 1 Second-Architect Review — Source Cross-Check

**Date:** 2026-12-12  
**Reviewed report:** `docs/architecture/PHASE1-SECOND-ARCHITECT-REVIEW.md`  
**Source of truth:** current GitHub `main`  
**Disposition:** accept the early-handoff trust concern; correct several stale or mislocated findings before implementation.

## 1. Findings that remain valid

### C-01 / S-01 — early handoff pointer trust

**Status: CONFIRMED, with scope clarification.**

`ValidateBootTransitionInputs` validates the boot-info pointer's alignment/canonical range and validates the architecture-state pointer's alignment, size, canonical range, and overflow. It then dereferences the architecture-state pointer to obtain the root physical address and kernel stack range.

It does not independently prove that the architecture-state virtual range is mapped to the intended physical backing before that dereference. Nor does it prove the backing identity of the boot-info pointer itself. The EFI producer currently maps the boot-info and architecture-state buffers identity-mapped, and the v3 ABI comment says the architecture data must be readable throughout the initial handoff. That is a producer contract, not an independent kernel proof of the active mapping.

The review's suggested rule that all sub-pointers must fall inside `BootstrapMemory` is not correct for the current producer: boot info, architecture state, memory-region array, and bootstrap arena are separate allocations. EFI maps them separately. A fix must validate against the actual producer allocation/mapping contract, not incorrectly force every allocation inside the arena.

**Required direction:** define a non-circular trusted transition envelope and stage validation. The root/stack values needed to activate the producer hierarchy cannot safely be obtained by dereferencing an unverified sub-pointer. A post-CR3 verifier can prove mappings only after the kernel has a trusted means to install the root. This bootstrap trust assumption must be explicit and bounded; do not claim a pre-CR3 live mapping proof that does not exist.

### Root provenance and bootstrap-pool identity

**Status: retain as an explicit prerequisite.**

The state contains root physical and virtual addresses. The current VMM checks the root recursive entry after initialization, but the early transition path does not independently inspect the producer page tables before loading CR3. Preserve the design-note requirements around root provenance, identity-mapped page-table pool, and post-transition verification.

## 2. Findings corrected or rejected

### C-02 — missing resource count

**Status: REJECTED as written.**

`Boot/WinOSBootProtocol.h` defines `WINOS_BOOT_INFO_V4::ResourceMapCount` and `ResourceDescriptorSize`. `ValidateBootInfoV4Metadata` rejects zero counts, counts above 64, wrong descriptor sizes, and multiplication overflow, then iterates exactly `ResourceMapCount` descriptors.

EFI's current `BuildBootResourceMap` emits a fixed inventory of 12 resource entries and returns the actual `ResourceCount`. This is a fixed producer inventory, not a missing protocol count. Future growth may require updating the producer capacity/inventory, but it is not the claimed kernel out-of-bounds condition. Do not change the ABI merely to add a count field that already exists.

### C-05 — framebuffer flag mismatch

**Status: REJECTED as written; retain a cache-policy test only if desired.**

EFI defines `ReadWrite = 0x3 | (1ULL << 63)`, so it includes Present, Writable, and NX. The framebuffer mapping adds `(1ULL << 4)`, the x86 PCD bit. It does not add PWT (bit 3).

The kernel's `RunMemoryRegionPermissionAudit` calls `QueryEffectivePageFlags`, which intentionally returns only effective Present/Writable/User/NoExecute permissions; it does not compare cache bits. The separate `RunKernelOwnedAddressSpaceSmokeTests` checks Present, Writable, PCD, and NX for the framebuffer. Those expectations match the current EFI mapping.

The report attributes the cache-policy mismatch to `RunMemoryRegionPermissionAudit` and calls the EFI bit combination WriteThrough/WriteCombining. That attribution and flag description do not match the current source. No change to framebuffer flags is justified by this finding.

### C-03 — source recursive slot not checked

**Status: NOT DEMONSTRATED.**

`BuildKernelOwnedAddressSpace` deep-clones `m_root` into `candidate_root` before selecting a new recursive slot. It skips the old recursive index and selects only a zero entry in the clone. Since the clone represents the source hierarchy at that point, this also establishes that the selected source slot was empty. An additional source-root check would be redundant unless clone semantics change.

### S-02 — resource descriptor overlap

**Status: REJECTED as written.**

`BuildBootResourceMap` appends each descriptor through `AppendBootResource` and returns `ValidateBootResourceMap(Resources, *ResourceCount)`. The validator checks physical extent overlap and overlapping nonzero virtual extents. The report's claim that the resulting resource descriptors are not checked for overlap overlooks this validation path.

## 3. Correct next work

Do not implement the report's three listed conditions verbatim. The next task should focus on C-01 only:

1. Document which initial values are trusted by the current EFI-to-kernel call contract and why.
2. Separate validation that can occur before CR3 activation from mapping/backing validation that can occur only after the producer root is active.
3. Establish the minimum transition envelope needed to activate the producer root without first trusting the architecture-state pointer.
4. After activation, verify boot-info, architecture-state, memory-map, framebuffer, bootstrap-arena, and resource-array mappings against their expected physical backing before consuming them.
5. Add synthetic tests for the pure range/contract logic and a QEMU test for the live post-transition verifier.
6. Keep protocol v3 active until the contract is implemented, tested, and reviewed. Do not enable v4 dispatch or reclamation.

No source-code fix is authorized by this audit note alone. The next implementation design must resolve the bootstrap circularity rather than paper over it with canonical-address checks or an incorrect assumption that every buffer lies inside the bootstrap arena.


## 4. Current entry call chain and a candidate non-circular envelope

A further source trace establishes the exact current path:

- `EFI/main.c` declares `KERNEL_ENTRY` as `void (*)(void*)` and calls `KernelStart(WinOSBootInfo)`.
- The PE entry is `Kernel/main.cpp::KernelMain(void*)`. It checks the boot pointer's basic address form, then dereferences its first 64-bit word to check the v3 magic before calling `KernelStartV2(boot_info)`.
- `KernelStartV2` then validates the architecture-state pointer and dereferences it to obtain the CR3 root and kernel stack top before writing CR3.
- The EFI producer already has the independent local values `X64State->PageTableRootPhysicalAddress`, `X64State->KernelStackBase + X64State->KernelStackSize`, and `X64State->RecursiveMappingIndex` before calling the kernel.

This identifies a concrete candidate for removing the circular dependency: extend the private EFI-to-kernel entry calling convention so EFI passes the boot-info pointer plus the producer root physical address, kernel stack top, and recursive mapping index as direct register arguments (the first four Microsoft x64 integer/pointer argument registers). The kernel entry would validate the scalar arguments without dereferencing boot-info, check supported CR4 mode and physical-address bounds, install the producer CR3, and switch to the supplied kernel stack. Only after the switch would it read and validate the boot-info header and nested pointers, then run a pre-VMM recursive-map verifier using the directly supplied recursive index.

This is a candidate, not yet an approved ABI change. Before implementation, verify the exact compiler/PE entry calling convention, ensure the EFI function-pointer type and exported `KernelMain` signature agree, and define failure behavior for an invalid root/stack/index. The root remains a trusted producer input: no kernel can safely prove that arbitrary CR3 page-table pages are mapped before activating that root without another independently trusted physical-access mechanism. The security contract must therefore state that EFI is the trusted boot producer for this first transition; the kernel then verifies the active hierarchy and all metadata before consuming them.

The existing v3 on-memory structure remains unchanged if this private entry-call extension is used. It changes the EFI-to-kernel entry calling convention, not the v3 structure layout. This distinction needs explicit documentation and compatibility review.

No code has been changed for this candidate. Keep it subject to architecture review before implementation.
