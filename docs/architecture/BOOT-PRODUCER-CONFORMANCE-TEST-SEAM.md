# Independent Boot Producer Conformance Test Seam

Status: Synthetic fixture implementation approved and owner Debug/Release QEMU-validated. No independent non-current producer has been implemented or tested; that remains a separate Phase 1 compatibility gate.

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

## Implemented synthetic fixture

The Debug-only `SyntheticBootProducerFixture` now contains:

1. A synthetic four-level page-table hierarchy and recursive PML4 entry.
2. A bounded virtual-memory image containing the v3 boot-info object, x86-64 state, memory-region array, bootstrap arena, transition stack, dedicated kernel stack, and framebuffer backing.
3. Two explicit reader interfaces:
   - A page-table-entry reader for synthetic and live page-table walks. The core must obtain the recursive root entry through this reader too; it must not directly dereference the synthetic root.
   - A metadata reader that copies a requested, already-validated object into a caller-provided local snapshot. The synthetic implementation rejects reads outside explicitly populated fixture pages. The live implementation performs the copy only after the core has proved the complete backing range and required permissions.
4. A valid baseline layout in which boot-info, architecture state, and memory-map storage are separate from the bootstrap arena, but each is identity-backed, permission-checked, and page-isolated. This is intentional: the fixture must prove that the current valid producer layout is accepted without blanket arena containment.
5. Mutation helpers that alter exactly one property per negative case.

The live verifier remains a thin production wrapper. The shared core should accept a boot-info address, the page-table reader, and the metadata reader; it should not accept a native boot-info pointer that it dereferences internally. The production wrapper checks that the supplied root matches active CR3, constructs live readers, captures the current transition-stack probe address, and calls the core. The core receives that probe address as a scalar so the synthetic fixture can validate a fixture-owned transition stack without pretending the test's real C++ stack is mapped in the synthetic hierarchy. The core obtains the recursive root entry through the page-table reader, proves the boot-info backing, then copies boot-info into a local snapshot through the metadata reader. It repeats this proof-then-copy sequence for architecture state before consuming state fields. It proves the complete memory-map backing before returning to later consumers.

The current PRE_VMM_PAGE_TABLE_READER only abstracts page-table-entry reads. It does not abstract metadata loads, and the current verifier directly reads the recursive root entry, boot-info fields, and architecture-state fields. Therefore, adding only the page-table reader parameter is insufficient for a safe synthetic fixture; a distinct metadata reader is required.

Do not use one global volatile read counter. Page-table reads are expected during backing proof, and later validation failures legitimately occur after earlier objects have been read. Instead, let the synthetic metadata-reader context maintain per-object read counters (at minimum boot-info, architecture-state, and memory-map). Assert zero boot-info reads when boot-info backing fails; assert zero architecture-state reads when architecture-state backing fails while allowing the already-proven boot-info snapshot read; and assert that no memory-map contents are read before its complete backing is proven. Keep this instrumentation inside the Debug fixture context, not as a global production counter.

The fixture must also verify the root/recursive-slot proof through the injected page-table reader. The production wrapper alone performs the active-CR3 equality check; synthetic tests must not execute privileged CR3 operations.

## Required fixture cases

### Positive baseline

- Accept a complete producer envelope with external metadata allocations outside the bootstrap arena.
- Accept page-aligned, identity-backed, writable, supervisor-only, NX metadata and stack ranges.
- Accept the documented framebuffer mapping policy.
- Accept the current producer's conservative memory classifications. The fixture's producer model must keep every still-live producer-owned allocation out of WINOS_MEMORY_USABLE; this is checked by the fixture's producer-conformance oracle, not by the shared kernel verifier.

### Negative mutations

- Reject a boot-info object whose second backing page is unmapped or maps to the wrong physical page.
- Reject architecture-state and memory-map backing failures before reading their contents.
- Reject user-accessible, read-only, or executable metadata pages where writable supervisor NX is required.
- Reject shared backing pages between any two independently owned handoff ranges.
- Reject malformed recursive mapping and non-identity root backing.
- Reject empty memory maps, short strides, and count/stride multiplication overflow before attempting backing traversal. The shared pre-VMM verifier proves the complete map-storage backing but does not consume map entries; the existing PMM input-validation suite remains responsible for entry-level checks such as alignment, overlap, reserved fields, and unknown memory types.
- Producer-conformance oracle (outside the shared kernel verifier): detect a synthetic producer map that classifies any fixture-known still-live image, stack, page-table, metadata, or arena pages as WINOS_MEMORY_USABLE. This is a producer-fixture assertion only; do not expect PreVmmVerifyBootHandoffWithReaders or the generic v3 kernel path to reject it. v3 does not expose a general kernel-image extent, and adding loader-specific PE parsing to the pre-VMM trust path is explicitly out of scope.
- Reject invalid stack ranges, arena layout, and framebuffer policy.

Every negative test must prove rejection occurs before the affected metadata bytes are consumed. The test should expose read counters or equivalent instrumentation so this ordering is observable.

## Producer memory-classification obligation

The producer is responsible for ensuring that every physical page still owned by a live handoff allocation is classified as non-usable in the memory map. This includes the loaded kernel image, producer page tables, transition and kernel stacks, boot-info, architecture state, memory-map storage, bootstrap arena, and any other live producer-owned allocation. Such pages must not be advertised as WINOS_MEMORY_USABLE until ownership has explicitly transferred and the protocol defines a safe release point.

The current v3 shared pre-VMM verifier proves the memory-map array's identity backing and required mapping permissions before later consumers read it; it does not parse the map entries to cross-check every live producer allocation. The PMM validates map structure and bitmap backing, then allocates only WINOS_MEMORY_USABLE pages. Because v3 has no general kernel-image extent, this fixture's producer-conformance oracle uses its own known synthetic layout to detect incorrect classifications. That oracle must be reported separately from kernel-verifier results and must not be described as a runtime kernel rejection.

Do not add loader-specific PE parsing or an incomplete live-range check to the generic pre-VMM trust path to satisfy this fixture assertion. v4 descriptors remain validation-only and do not authorize reclamation.

## Design constraints

- v3 remains the only active handoff protocol.
- v4 remains validation-only. No v4 descriptor may authorize reclamation.
- Do not add a blanket rule that all metadata must reside inside BootstrapMemory.
- Do not change the RCX/RDX/R8/R9 entry envelope, PE entry ABI, public v3 structure layout, or live EFI allocation strategy.
- Keep the fixture Debug-only and ensure Release output contains no synthetic producer path.
- Keep physical reclamation disabled for WINOS_MEMORY_BOOTLOADER_RECLAIMABLE and WINOS_MEMORY_ACPI_RECLAIMABLE; the PMM currently allocates only WINOS_MEMORY_USABLE.
- Do not describe the synthetic fixture as an independent producer or as cross-loader compatibility proof.

## Acceptance sequence

1. Review the revised two-reader factoring design before modifying the live verifier.
2. Factor the core with page-table and metadata readers; keep active-CR3 validation in the live wrapper and preserve production validation order.
3. Implement the Debug-only fixture and mutation cases without changing production behavior. **Implemented on `main`; source review and owner validation are pending.**
4. Owner runs Debug x64 build and QEMU/OVMF; all fixture cases and the established full boot path must pass.
5. Owner runs Release x64 build and QEMU/OVMF; synthetic fixture markers must be absent while the normal boot path succeeds.
6. Obtain second-architect review of the fixture implementation.
7. Keep a real independent producer boot as a separate Phase 1 compatibility acceptance item. Do not close Phase 1 based on the synthetic fixture alone.

## Current status

The existing component-level tests and current EFI producer's QEMU path are validated by owner-provided logs. The integrated synthetic fixture is now implemented in `Kernel/Boot/KernelEntryV2.cpp` behind `WINOS_DEBUG_RUN_STARTUP_PREFLIGHT_TESTS`. It calls the shared `PreVmmVerifyBootHandoffWithReaders` core with a synthetic four-level hierarchy and bounded metadata reader; it does not install synthetic tables into CR3 or invoke privileged CR3 operations. Per-object counters assert boot-info and architecture-state proof-before-read ordering and that the shared core never consumes memory-map contents. The producer-only oracle separately checks that fixture-known live allocations are not classified `WINOS_MEMORY_USABLE`.

Source commits: `e20cfb4967e26a95e2fb4d32df4c2746643c7606` (fixture), `d59eebd0ab21e4a98063d7a956270500842d45d4` (framebuffer fields and map cases), `b2a322523d5ed2a72d8443fc2dc7c1f33d903fa1` and `3fcba70447c7effa47df486ebf62ab9176378744` (reader hardening and overflow guard). Documentation commits: `af3db2778a93129267b6297fa56bba7f909e2aff` (producer-classification decision), `1c16c9d9513d1ec595db9d5ebc044411683fe296` (map validation boundary).

**Validation status:** no build or QEMU/OVMF run has been performed for the fixture commits. Owner Debug x64 build/QEMU validation is the next gate; then Release x64 must confirm that fixture code/markers are absent. A real independent producer boot remains separate and outstanding.


## Reader factoring implementation checkpoint

The two-reader design received Claude APPROVE. Implemented the first source step in `Kernel/Boot/KernelEntryV2.cpp`: `PreVmmVerifyBootHandoffWithReaders` now accepts the boot-info address, injected page-table and metadata readers, and a transition-stack probe address. The production wrapper retains active-CR3 equality validation and supplies the live readers. The core reads the recursive root slot through the page-table reader, copies boot-info and architecture state into local snapshots only after their complete backing/permission proofs, and proves the complete memory-map array before any content iteration (the core does not consume memory-map entries).

The transition-stack probe address is injected as a scalar because the synthetic fixture's transition stack is distinct from the actual C++ test call stack. No v3 structure layout, entry register ABI, v3 dispatch, v4 validation-only status, PMM policy, or reclamation behavior changed.

Commits: `2cd08a86ff4c57d64f56707b6d53ed06b1f353ab` (dual-reader verifier core), `e89a7da578848e3cd1fcd02b601f457baa3bf739` (inject transition-stack probe).

**Validation status:** the dual-reader source refactor and Debug-only synthetic producer fixture are implemented. No Debug/Release build or QEMU/OVMF run has been performed for these fixture commits. The owner must run Debug x64/QEMU first, then Release x64/QEMU to verify the fixture is absent from production output.


## Memory-map ownership decision — second-architect review

The second architect returned **APPROVE WITH CONDITIONS** and explicitly chose to keep live-allocation memory classification as a producer-conformance obligation, not a generic v3 pre-VMM kernel rejection. v3 has no general kernel-image extent; loader-specific PE parsing and incomplete range checks remain out of the pre-VMM trust path. The fixture therefore uses its known synthetic physical layout in a separate producer-conformance oracle. This oracle is not reported as shared-core enforcement.

The producer must classify all still-live handoff allocations (kernel image, page tables, stacks, boot-info, architecture state, memory-map storage, bootstrap arena, framebuffer, and other producer-owned allocations) as non-usable until the protocol defines a safe ownership-transfer/release point. v4 resource descriptors remain validation-only and do not authorize reclamation. No production code change was required for this architecture decision.


## Final fixture validation — 2026-12-13

The second architect approved the corrected fixture, including the effective-NX test expectation. Owner Debug x64/QEMU validation passed all 20 named fixture assertions and the established full boot path through CPU fault-test completion and six-pixel framebuffer output. Owner Release x64/QEMU validation also succeeded and displayed all six expected pixels. The fixture remains Debug-only and introduces no Release execution path.

This document's fixture goal is complete. The fixture is not an independent bootloader and is not cross-producer compatibility evidence. The next work item is a separately implemented x86-64 producer that boots the same kernel under the existing v3 contract.
