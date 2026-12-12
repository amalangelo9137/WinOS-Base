# Pre-VMM Mapping Verifier — Design Contract

**Status:** first implementation committed; owner-confirmed QEMU/OVMF smoke validation passed on 2026-12-12. Synthetic hierarchy harness and real-hardware validation remain pending.
**Date:** 2026-12-12
**Scope:** x86-64 four-level paging, 4 KiB leaf pages, current EFI producer contract.
**Active boot protocol:** v3. The v4 resource inventory remains validation-only.

## 1. Problem

The v4 metadata validator checks canonical ranges, arithmetic bounds, virtual-range disjointness, resource physical extents, and memory-map coverage. It does not prove that a metadata virtual address is present/readable in the incoming address space or that it resolves to the physical extent claimed by its resource descriptor.

The ordinary `VirtualMemoryManager::Translate` API is not an early-boot solution: it requires `m_initialized`, and its table access uses the VMM recursive mapping. The v4 synthetic preflight currently runs before VMM initialization. Calling that API there must continue to fail closed.

## 2. What the producer currently guarantees

The EFI producer builds a separate four-level hierarchy in the bootstrap arena. `PrepareWinOSX64Handoff` maps and verifies:

- the kernel image with section-specific permissions;
- the bootstrap arena and page-table pool;
- the v3 boot-info structure;
- the x86-64 architecture-state structure;
- the memory-region array;
- the active firmware stack and the kernel stack, with guard pages;
- the framebuffer.

The producer stores both `PageTableRootPhysicalAddress` and `PageTableRootVirtualAddress` in the architecture state. The root virtual address is derived from the bootstrap arena's virtual base plus its page-table-pool offset. The current v3 transition contract now explicitly requires this root page to be identity-mapped at its physical address; this is the single trusted physical-pointer bridge used to bootstrap inspection of the active root before metadata is read.

The resource-map allocation is created after the initial handoff preparation. EFI then explicitly maps it read/write and NX and verifies those permissions before constructing the inventory. The active v3 producer uses identity virtual addresses for boot-info, memory map, architecture state, bootstrap arena, firmware stack, dedicated kernel stack, and framebuffer. The v4 resource array remains validation-only and is not consumed by this transition.

Producer-side verification proves what EFI built at that moment. It does not replace kernel-side verification of the active hierarchy.

## 3. Required bootstrap sequence

The C-01 transition fix applies to the active v3 handoff as well as any future v4 consumer. It separates trusted transition scalars from metadata and removes the current pre-CR3 metadata dereference.

### Phase A — private trusted entry envelope

The EFI-to-PE-entry call uses four Microsoft x64 register arguments:

1. RCX: boot-info virtual address;
2. RDX: producer page-table root physical address;
3. R8: dedicated kernel-stack top;
4. R9: recursive mapping index.

These are private transition parameters, not a change to the v3 in-memory structure ABI. EFI obtains them from its producer-side locals after successful `ExitBootServices`. The kernel PE entry must not read the boot-info pointer before CR3 installation.

Validate only scalar properties before changing CR3: root alignment and physical-address bounds, canonical stack-top form/alignment, and recursive-index bounds. Do not derive any transition value by dereferencing boot-info or architecture state.

### Phase B — activate producer root while retaining the firmware stack

1. Validate the scalar envelope without dereferencing boot-info: canonical/aligned boot-info address, page-aligned root within the CPU physical limit, canonical 16-byte-aligned stack top, and recursive index 1..511.
2. Require CR0.PG and CR0.WP, EFER.LMA and EFER.NXE; reject CR4.LA57, PCIDE, PKE, CET and PKS because this bootstrap path does not implement them.
3. Disable interrupts, flush global translations by temporarily clearing CR4.PGE when set, install the producer CR3, then restore PGE.
4. Retain the firmware stack. It is the explicit trusted bridge: the v3 producer contract requires it to remain mapped and writable during transition. The kernel checks the current stack marker lies inside the mapped firmware-stack range later, but cannot independently prove that stack before executing on it.
5. The root physical address is the one trusted identity pointer: EFI maps the root page identity through the bootstrap arena. Read its recursive entry through that identity mapping and require present, writable, supervisor, NX, non-large, and pointing back to the supplied root.
6. Use the read-only pre-VMM walker through the recursive aliases. It must not allocate, call firmware, invoke initialized PMM/VMM, mutate page tables, or dereference boot metadata before its containing range is proven.

### Phase C — verify metadata and dedicated kernel stack

1. Verify the complete boot-info byte range page by page. Require canonical, overflow-safe, present/readable mappings and exact backing under the current producer identity-mapping contract. Only then read boot-info fields.
2. Validate the architecture-state pointer and size fields structurally, then verify the complete architecture-state range page by page before reading any architecture-state field.
3. Compare the architecture state's root physical and virtual addresses, recursive index, and computed kernel-stack top against the independent register values; root virtual must equal root physical for this v3 transition.
4. Verify the complete firmware-stack and dedicated-kernel-stack ranges page by page with identity backing, writable, supervisor, NX effective permissions. Confirm a local stack marker lies within the firmware-stack range.
5. Verify the complete bootstrap arena, memory-map buffer, and framebuffer. The framebuffer must be identity-backed, writable, supervisor, NX and PCD.
6. Only after the dedicated kernel stack is proven does the existing assembly shim switch RSP and call `KernelMainV2`. Fail closed on every mismatch.

For recursive slot `R`, the four-level aliases are formed from these index tuples, then sign-extended from bit 47:

- PML4 page: `[R, R, R, R]`
- PDPT page for PML4 index `i`: `[R, R, R, i]`
- PD page for indices `i, j`: `[R, R, i, j]`
- PT page for indices `i, j, k`: `[R, i, j, k]`

The PTE is then read at the final PT index. The source implements these tuples and sign extension in `MakeRecursiveAddress`; `RunPreVmmAddressPreflightTests` checks the four slot-510 aliases and canonical-range edge cases.


## 4. Physical backing and self-description rule

The resource array cannot prove its own mapping merely by containing a descriptor for itself: reading that descriptor already assumes the array is accessible. The first access therefore needs a non-circular bootstrap rule.

For the current producer, the viable candidate is an explicit identity-mapped metadata contract: the boot-info, resource-array, memory-map, architecture-state, and page-table-pool virtual addresses equal their physical addresses. After CR3 activation, the pre-VMM walker can verify that each virtual page actually translates to that same physical page before dereferencing the corresponding buffer. The resource descriptors then provide a second cross-check for complete extents and ownership.

Do not silently infer identity mapping from a canonical pointer or from `VirtualBase == PhysicalBase` in an untrusted descriptor. The producer ABI must guarantee the identity mapping, and the active page tables must independently confirm it.

If future bootloaders need non-identity mappings, v4 must carry an independently trusted bootstrap mapping description or use a separate trusted handoff envelope. A self-describing resource array alone is insufficient.

## 5. Page-walker requirements

- Support exactly the paging modes the producer declares. Initially: four-level x86-64 paging, 4 KiB leaves, no LA57, no PCID, and no large-page leaves unless explicitly added and tested.
- Reject non-canonical addresses, recursive-slot targets, non-present entries, reserved address bits, invalid table-page physical addresses, and arithmetic overflow.
- Accumulate effective permissions across all levels. Metadata must be readable; writable policy is decided by resource kind and ownership, not by a permissive default.
- Walk every page intersecting a byte range, including the first and last partial pages. Check byte-range overflow before rounding.
- Compare page translations against the producer-declared physical extent, not merely against any mapped physical page.
- Do not allocate memory, call EFI, initialize PMM/VMM, or trust metadata fields before their containing pages pass the relevant checks.
- The root page itself is accessed through the producer-guaranteed identity mapping. Lower page-table levels are accessed through the active recursive mapping after the root self-reference is checked.
- The verifier must not mutate page tables or change CR3.

## 6. Implementation assumptions and remaining validation

The source implementation now depends on the following explicit contracts; the local build and live QEMU run must validate them:

1. EFI's recursive mapping slot is stable, is 510 in the current producer, and matches the independent register argument and architecture-state field.
2. The active CR3 equals the independently supplied root physical address after the transition.
3. The recursive mapping exposes all four levels without initialized VMM state and uses correct canonical sign extension.
4. The firmware stack remains mapped/writable across CR3 activation, as the v3 producer contract requires; this is the trusted transition bridge.
5. Boot-info and architecture-state identity mappings are present in the final producer hierarchy and remain unchanged through verification.
6. The dedicated kernel stack is fully mapped with writable, supervisor, NX effective permissions and is verified before RSP switches to it.
7. The memory-map identity mapping remains present before the kernel consumes it.
8. The current EFI identity-mapping behavior is promoted to an explicit producer/consumer ABI guarantee, or replaced by an equally non-circular trusted bootstrap contract.

If any live check fails, halt before metadata consumption. Keep v4 validation-only.

## 7. Test plan and synthetic harness

The address preflight asserts all four slot-510 recursive alias tuples, including nonzero indices, plus canonical low/high ranges, noncanonical addresses, cross-half ranges, overflow, and alignment.

The live walker and synthetic harness share `PreVmmTranslatePageWithReader` and `PreVmmValidateIdentityRangeWithReader`. A reader callback is the only injected dependency:
- the production adapter reads the root through its identity-mapped physical address and lower levels through the recursive aliases;
- the synthetic adapter reads isolated PML4/PDPT/PD/PT arrays by their assigned physical addresses.

The startup synthetic suite currently covers:
- valid four-level hierarchy and nonzero indices at every level;
- non-present entries at PML4, PDPT, PD, and PT;
- large-page rejection at PML4, PDPT, and PD;
- invalid recursive-root self-reference;
- zero, out-of-range, and unresolvable intermediate table addresses;
- leaf physical-address-limit rejection;
- recursive-slot target rejection;
- effective Writable/User/NX aggregation across levels;
- identity backing over a two-page range;
- rejection of backing mismatch, read-only, user-accessible, or executable identity ranges;
- complete boot-info object backing before header-field reads, including page-boundary crossing, second-page mismatch, unmapped-page, and undersized-object cases;
- complete strided memory-map backing before descriptor iteration, including page-boundary crossing, second-page mismatch, unmapped-page, count-overflow, invalid-stride, and empty-array cases;
- framebuffer PCD requirement.

The live v3 handoff uses the same reader-backed boot-info and memory-map helpers. It validates the boot-info range before reading its fields, then uses the now-trusted count and stride to validate the complete memory-map array before downstream consumers iterate it. The helpers are not connected to the v4 metadata validator or v4 dispatch: the v4 suite still operates on synthetic structures, and v4 remains validation-only.

The structural intermediate-entry check deliberately allows RW/US/NX bits to be accumulated into the effective result. Boot metadata policy is applied separately by the identity-range verifier, which requires writable, supervisor, NX mappings and optionally PCD.

Expected synthetic markers: `KM:BOOTVMM:TABLETEST:BEFORE`, named `KM:BOOTVMM:TABLETEST:PASS ...` assertions, and `KM:BOOTVMM:TABLETEST:COMPLETE`. The owner's first Release x64/QEMU/OVMF run passed 23 assertions; `effective-executable-only-when-all-levels-allow` failed because the fixture cleared NX only in PD and PT while PML4 and PDPT still had NX set. Effective NX is the OR across all four levels, so the walker correctly returned NX. The fixture was corrected to clear NX in PML4, PDPT, PD, and PT (commit `6bc9704a7166115e7c8541396d99eaeb35748553`). The subsequent owner Release x64/QEMU/OVMF run passed all 24 assertions and emitted `KM:BOOTVMM:TABLETEST:COMPLETE`.

The owner previously supplied a QEMU/OVMF serial log containing `KM:BOOTVMM:PREFLIGHT:COMPLETE`, `KM:BOOTVMM:VERIFIED`, and subsequent kernel/VMM/framebuffer success markers, and confirmed all six expected framebuffer pixels were visible. This validates the C-01 smoke path and the corrected synthetic hierarchy suite in QEMU, not real-hardware behavior. `KM:CPU:FAULTTEST:SKIPPED:NOT_ENABLED` confirms that the optional CPU fault-test suite was not enabled in that run.

## 8. Activation boundary

This document is a design contract, not authorization to activate v4. Protocol v3 remains active. Do not route production dispatch through v4, pass v4 metadata to PMM, free bootloader-reclaimable resources based on v4 descriptors, or enable automatic reclamation until the verifier, producer contract, consumer, and independent review are complete.


The corrected synthetic run continued through `KM:BOOTVMM:VERIFIED`, the complete downstream kernel/VMM ownership and permission test suites, framebuffer checks, and `KM:PIXEL:AFTER`. The optional CPU fault-test suite remained skipped (`KM:CPU:FAULTTEST:SKIPPED:NOT_ENABLED`). Real-hardware transition validation remains a separate outstanding gate.
