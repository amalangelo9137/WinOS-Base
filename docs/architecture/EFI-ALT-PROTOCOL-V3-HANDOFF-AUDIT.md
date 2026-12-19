# EFI-Alt Protocol-v3 Handoff Consistency Audit

**Date:** 2026-12-19  
**Branch:** `main`  
**Scope:** 11F-3L-6 — source-level review of the populated v3 handoff, mapping inventory, and exact EFI memory-map snapshot flow.

## Disposition

**Source consistency: PASS, with the framebuffer requirement explicitly outstanding.**

The current EFI-Alt population code is internally consistent for the six currently mapped handoff ranges and the v3 fields it populates. This is not end-to-end kernel acceptance: EFI-Alt still halts after successful ExitBootServices, and the current kernel requires a valid framebuffer. No CR3 activation or kernel entry has been authorized or performed.

## 1. Metadata-to-allocation consistency

The population routine derives its metadata from persistent, owned allocation records:

- `WINOS_BOOT_INFO` is written to the one-page boot-info allocation.
- `WINOS_BOOT_X86_64_STATE` is written to the one-page architecture-state allocation.
- `WINOS_MEMORY_REGION[]` is written to the dedicated memory-map allocation, sized from the planned EFI descriptor capacity.
- `MemoryMapAddress` is the identity address of that allocation; `MemoryMapCount` is the descriptor count from the supplied snapshot; `MemoryMapEntrySize` is `sizeof(WINOS_MEMORY_REGION)`.
- `BootstrapMemory` fields are copied from the validated arena plan and physical base.
- The root physical and virtual addresses are the selected root page in the arena pool; the root is identity-addressed.
- `StackBase/StackSize` describe the 64-page usable producer transition stack, excluding both guard pages.
- `KernelStackBase/KernelStackSize` describe the 64-page usable dedicated kernel stack, excluding both guard pages.
- Recursive index is the producer's selected index 509; flags and reserved fields are zeroed.

The public protocol-v3 structures and constants are not modified.

## 2. Mapping inventory consistency

The final mapping inventory requires exactly one identity RW/NX mapping for each of:

1. Boot-info page.
2. Architecture-state page.
3. Complete allocated memory-map storage.
4. Usable dedicated kernel stack.
5. Complete bootstrap arena, including the root page.
6. Usable producer transition stack.

The page-table verifier independently checks actual translations, leaf flags, parent permissions, recursive slot, external table ownership and accounting, and all four guard pages are forbidden/unmapped. The external page-table store remains separate and is not added as an ordinary leaf mapping.

This establishes source-level consistency between the populated metadata addresses and the intended mapping plan. The current QEMU checkpoint proves the producer reaches successful EBS with the population marker; it does not prove that the kernel has consumed the handoff.

## 3. Exact memory-map snapshot coherence

For every initial EBS attempt and stale-key retry, the orchestration path:

1. Acquires a fresh EFI memory-map snapshot and key into the same frozen, preallocated buffer.
2. Validates descriptor sizing and capacity against the handoff memory-map allocation.
3. Revalidates the exact owned allocations and page-table hierarchy against that snapshot.
4. Calls `WinOSAltPopulateProtocolV3Handoff` with that same snapshot.
5. Performs the corresponding `ExitBootServices` attempt using its key.

A stale-key retry therefore rebuilds the translated WinOS region array from the new snapshot rather than reusing the previous array. The producer performs no allocation or firmware call in the population routine.

## 4. Classification and reserved-field policy

The EFI-to-v3 translation remains:

- Conventional memory → `WINOS_MEMORY_USABLE`.
- Boot Services code/data → `WINOS_MEMORY_BOOTLOADER_RECLAIMABLE`.
- ACPI reclaim memory → `WINOS_MEMORY_ACPI_RECLAIMABLE`.
- MMIO and MMIO port space → `WINOS_MEMORY_MMIO`.
- Unusable memory → `WINOS_MEMORY_BAD`.
- Other EFI types → `WINOS_MEMORY_RESERVED`.

Each output region's `Reserved` and `Attributes` fields are zero. This preserves the current v3 classification policy; v4 remains validation-only and no resource reclamation is enabled.

## 5. Blocking follow-up: framebuffer

The population routine intentionally leaves all framebuffer fields zero. That is a valid representation of “unavailable” in the v3 structure, but it is **not accepted by the current kernel boot path**.

The current kernel's pre-VMM handoff verifier requires a framebuffer that is present, identity-mapped, writable, and mapped with cache-disable policy. `KernelMainV2` also validates and initializes the framebuffer unconditionally. Therefore, EFI-Alt cannot safely proceed to CR3/kernel entry with the current zero framebuffer fields.

The next implementation must independently discover and validate GOP, snapshot the framebuffer's physical extent, dimensions, pixel format/masks and stride, add the required framebuffer mapping with the expected cache policy, and populate the v3 framebuffer descriptor. The framebuffer must also be included in page-granular handoff disjointness and final memory-map/ownership checks where applicable. No change to the existing EFI producer or v3 ABI is implied.

## 6. Acceptance boundary

Evidence currently available:

- Owner-reported Debug and Release handoff-population harness pass.
- Owner-reported EFI-Alt Debug and Release build pass.
- Owner-reported QEMU/OVMF population marker and successful EBS marker.
- Owner-reported unchanged original EFI SHA-256.

Not yet proven:

- Kernel consumption of the EFI-Alt v3 handoff.
- Framebuffer-backed end-to-end boot through kernel/VMM and six-pixel output.
- CR3 activation and kernel entry from EFI-Alt.
- Physical-machine compatibility.

**Conclusion:** close the source-level handoff consistency review. Keep CR3 activation and kernel entry blocked until framebuffer integration and its independent validation are complete.
