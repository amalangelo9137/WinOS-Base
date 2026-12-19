# EFI-Alt Framebuffer Handoff Integration Audit

**Date:** 2026-12-19  
**Scope:** 11F-3M-2 — source-level review before owner Debug/Release and QEMU validation.

## Contract preserved

The existing protocol-v3 `WINOS_FRAMEBUFFER` structure is unchanged. EFI-Alt now fills the existing fields from a copied GOP mode snapshot:

- Physical and virtual addresses are the GOP framebuffer base (identity mapping).
- Size is the exact GOP framebuffer byte span.
- Width, height, pixel stride, format and four pixel masks are copied from the validated snapshot.
- Flags are `PRESENT | MAPPED | WRITABLE`; reserved remains zero.

The mapping extent is separately page-rounded. This avoids changing the protocol's byte-size meaning merely to satisfy page-table alignment.

## Memory-map and ownership proof

`WinOSAltValidateFramebufferMemoryMap` validates the complete page-rounded extent against the exact EFI memory-map snapshot supplied to the EBS callback.

- The framebuffer must be fully covered, without gaps, by one or more `EfiMemoryMappedIO` descriptors.
- Every descriptor overlapping the framebuffer must be MMIO; invalid/overflowing descriptors fail closed.
- The complete page-rounded framebuffer extent must be disjoint from the map buffer, transition stack, kernel image, producer image, boot-info page, architecture-state page, final WinOS memory-map allocation, dedicated kernel-stack allocation, bootstrap arena and external page-table store.
- The proof is rerun for the initial EBS attempt and every stale-key retry, using that attempt's exact snapshot.

The framebuffer is not an EFI-Alt allocation, so it is not added to the eight typed `EfiLoaderData/EfiLoaderCode` owned-allocation records. Its MMIO descriptor coverage and page-level disjointness are validated separately.

## Mapping and cache policy

The page-rounded framebuffer extent is added as one identity mapping with:

`PRESENT | WRITABLE | NX | PCD`

PCD is x86 PTE bit 4. PWT is not set. This matches the existing EFI producer's framebuffer mapping and the current kernel pre-VMM contract. The mapping analyzer accepts PCD, rejects user mappings and writable-executable mappings, and rejects physical aliases with different leaf flags. The independent page-table verifier checks the resulting hierarchy against the exact mapping plan.

The mapping inventory requires exactly one framebuffer range with the exact physical/virtual base, page-rounded length and leaf flags. The actual v3 descriptor retains the unrounded GOP byte size.

## Validation added

- `Tests/FramebufferMapValidation`: exact/containing/adjacent MMIO coverage, missing coverage, wrong descriptor type, forbidden-range overlap and adjacency, invalid snapshot/map input.
- `Tests/HandoffPopulationValidation`: framebuffer physical/virtual address, byte size, dimensions, stride, pixel format, masks and flags.
- Existing `Tests/FramebufferSnapshotValidation` continues to validate GOP snapshot format and arithmetic boundaries.

## Acceptance boundary

**Source integration is implemented; owner validation is pending.** The required Debug/Release harnesses, EFI-Alt Debug/Release builds, original EFI SHA-256 check and disposable QEMU/OVMF run are tracked in `docs/agent-coordination/CURRENT-TASK.md`.

No CR3 switch or kernel entry has been added. Successful EBS remains only the current producer checkpoint; it does not prove kernel consumption of this framebuffer descriptor.
