# Independent Boot Producer Conformance Test Seam

Status: design plan only. No second producer exists or is claimed to have been tested. The active x86-64 v3 ABI, live handoff path, and v4 validation-only status remain unchanged.

## Goal

Add a repeatable kernel-side synthetic conformance fixture that exercises the same pre-VMM handoff contract expected from any producer, without installing synthetic page tables into CR3 and without changing the production entry ABI.

This fixture is a kernel-consumer contract test. It is not proof that an independent bootloader can load the PE image, establish the required CPU state, or invoke the entry point. That requires a separate producer and an actual QEMU/OVMF run.

## Existing coverage to preserve

The current Debug startup-preflight suites already cover important pieces:

- RunPreVmmSyntheticHierarchyTests: four-level page-table walks, recursive mapping, effective permissions, identity backing, and rejection of malformed page-table entries.
- Boot-info, memory-map, and resource-map backing cases within the synthetic hierarchy suite: full-span backing proof, page-boundary crossing, unmapped pages, mismatched physical backing, invalid count/stride.
- RunBootstrapMemoryLayoutTests: arena arithmetic, canonicality, bitmap/pool separation, physical limits, and root-in-pool.
- RunBootHandoffRangeSeparationTests: byte-range overflow and page-granular backing separation for the seven v3 handoff ranges.
- Existing live QEMU path: validates the actual EFI producer's CR3, metadata, stack, arena, framebuffer, and downstream PMM/VMM behavior.

Do not duplicate these tests or weaken their existing assertions.

## Proposed synthetic fixture

Create a Debug-only SyntheticBootProducerFixture containing:

1. A synthetic four-level page-table hierarchy and recursive PML4 entry.
2. A bounded virtual-memory image containing the v3 boot-info object, x86-64 state, memory-region array, bootstrap arena, transition stack, dedicated kernel stack, and framebuffer backing.
3. A page-table reader and a bounded metadata reader. The metadata reader must reject reads outside explicitly populated fixture pages.
4. A valid baseline layout in which boot-info, architecture state, and memory-map storage are separate from the bootstrap arena, but each is identity-backed, permission-checked, and page-isolated. This is intentional: the fixture must prove that the current valid producer layout is accepted without blanket arena containment.
5. Mutation helpers that alter exactly one property per negative case.

The live verifier should remain the production wrapper. If factoring is required, factor the proof/validation core behind injected readers; do not let the synthetic fixture call live CR3 operations or dereference synthetic addresses as native pointers.

## Required fixture cases

### Positive baseline

- Accept a complete producer envelope with external metadata allocations outside the bootstrap arena.
- Accept page-aligned, identity-backed, writable, supervisor-only, NX metadata and stack ranges.
- Accept the documented framebuffer mapping policy.
- Accept the current producer's conservative memory classifications, with live producer allocations never marked WINOS_MEMORY_USABLE.

### Negative mutations

- Reject a boot-info object whose second backing page is unmapped or maps to the wrong physical page.
- Reject architecture-state and memory-map backing failures before reading their contents.
- Reject user-accessible, read-only, or executable metadata pages where writable supervisor NX is required.
- Reject shared backing pages between any two independently owned handoff ranges.
- Reject malformed recursive mapping and non-identity root backing.
- Reject invalid memory-map count, stride, overflow, overlap, or unknown memory types.
- Reject a producer map that classifies still-live image, stack, page tables, metadata, or arena pages as WINOS_MEMORY_USABLE.
- Reject invalid stack ranges, arena layout, and framebuffer policy.

Every negative test must prove rejection occurs before the affected metadata bytes are consumed. The test should expose read counters or equivalent instrumentation so this ordering is observable.

## Design constraints

- v3 remains the only active handoff protocol.
- v4 remains validation-only. No v4 descriptor may authorize reclamation.
- Do not add a blanket rule that all metadata must reside inside BootstrapMemory.
- Do not change the RCX/RDX/R8/R9 entry envelope, PE entry ABI, public v3 structure layout, or live EFI allocation strategy.
- Keep the fixture Debug-only and ensure Release output contains no synthetic producer path.
- Keep physical reclamation disabled for WINOS_MEMORY_BOOTLOADER_RECLAIMABLE and WINOS_MEMORY_ACPI_RECLAIMABLE; the PMM currently allocates only WINOS_MEMORY_USABLE.
- Do not describe the synthetic fixture as an independent producer or as cross-loader compatibility proof.

## Acceptance sequence

1. Review the factoring design before modifying the live verifier.
2. Implement the fixture and mutation cases without changing production behavior.
3. Owner runs Debug x64 build and QEMU/OVMF; all fixture cases and the established full boot path must pass.
4. Owner runs Release x64 build and QEMU/OVMF; synthetic fixture markers must be absent while the normal boot path succeeds.
5. Obtain second-architect review of the fixture design and implementation.
6. Keep a real independent producer boot as a separate Phase 1 compatibility acceptance item. Do not close Phase 1 based on the synthetic fixture alone.

## Current status

The existing component-level tests and the current EFI producer's QEMU path are validated by owner-provided logs. The integrated synthetic fixture described here is not implemented. No source behavior or ABI is changed by this plan.
