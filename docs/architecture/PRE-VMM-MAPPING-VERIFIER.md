# Pre-VMM Mapping Verifier — Design Contract

**Status:** design only; no live page-table walker is implemented.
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

The producer stores both `PageTableRootPhysicalAddress` and `PageTableRootVirtualAddress` in the architecture state. The root virtual address is derived from the bootstrap arena's virtual base plus its page-table-pool offset.

The resource-map allocation is created after the initial handoff preparation. EFI then explicitly maps it read/write and NX and verifies those permissions before constructing the inventory. Its current producer entry uses an identity virtual base for the boot-info, memory map, architecture state, resource array, and page-table pool. This is a producer implementation detail that must become an explicit versioned ABI guarantee before a consumer relies on it.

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

1. Verify the current paging-mode preconditions (four-level paging; no LA57 or PCID) using CPU control registers.
2. Install the producer CR3 while retaining the current firmware stack.
3. This firmware stack is an explicit trusted bridge: the v3 producer contract requires it to remain mapped and writable during the transition. Do not claim the kernel has independently verified it before executing on it.
4. Verify that active CR3 matches the independently supplied root scalar and that the expected recursive slot is present and points back to that root.
5. Use a small read-only pre-VMM walker. It must not allocate, call firmware, invoke initialized PMM/VMM, mutate page tables, or dereference boot metadata before its containing range is proven.

### Phase C — verify metadata and dedicated kernel stack

1. Verify the complete boot-info byte range page by page. Require canonical, overflow-safe, present/readable mappings and exact backing under the current producer identity-mapping contract. Only then read boot-info fields.
2. Validate the architecture-state pointer and size fields structurally, then verify the complete architecture-state range page by page before reading any architecture-state field.
3. Compare the architecture state's root physical address, recursive index, and computed kernel-stack top against the independent register values.
4. Verify the full dedicated kernel-stack range page by page, including present, writable, supervisor, NX effective permissions and exact producer backing. Only after this proof may the kernel switch RSP to that stack.
5. Verify the memory-map range before consuming its entries. The resource array remains v4-only and is not part of the active v3 handoff path.
6. Continue normal v3 initialization only after the transition and metadata checks succeed. Fail closed on every mismatch.

For recursive slot `R`, the four-level aliases are formed from these index tuples, then sign-extended from bit 47:

- PML4 page: `[R, R, R, R]`
- PDPT page for PML4 index `i`: `[R, R, R, i]`
- PD page for indices `i, j`: `[R, R, i, j]`
- PT page for indices `i, j, k`: `[R, i, j, k]`

The PTE is then read at the final PT index. Do not copy the abbreviated formula from the second-architect review; its index placement was incomplete. Cover all four tuples and canonical sign extension with tests.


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
- The physical page-table pages themselves must be accessible through a proven mechanism. The initial candidate is the active recursive mapping after CR3 activation; this must be tested against the producer's actual recursive-slot construction before implementation.
- The verifier must not mutate page tables or change CR3.

## 6. Preconditions that must be proven before implementation

Before implementation, prove and test all of the following:

1. EFI's recursive mapping slot is stable, is 510 in the current producer, and matches the independent register argument and architecture-state field.
2. The active CR3 equals the independently supplied root physical address after the transition.
3. The recursive mapping exposes all four levels without initialized VMM state and uses correct canonical sign extension.
4. The firmware stack remains mapped/writable across CR3 activation, as the v3 producer contract requires; this is the trusted transition bridge.
5. Boot-info and architecture-state identity mappings are present in the final producer hierarchy and remain unchanged through verification.
6. The dedicated kernel stack is fully mapped with writable, supervisor, NX effective permissions and is verified before RSP switches to it.
7. The memory-map identity mapping remains present before the kernel consumes it.
8. The current EFI identity-mapping behavior is promoted to an explicit producer/consumer ABI guarantee, or replaced by an equally non-circular trusted bootstrap contract.

If any precondition fails, do not add a speculative physical-pointer dereference or live walker. Keep v4 validation-only.

## 7. Test plan

No new page-table translation arithmetic or live walker is introduced by this design note, so no new executable arithmetic tests are appropriate in this task. Before implementation, add isolated tests for:

- page-index extraction at all four levels and boundary addresses;
- page-aligned range iteration, including unaligned byte starts/ends and overflow;
- effective Present/Writable/User/NX accumulation;
- 4 KiB leaf translation and rejection of unsupported large-page entries;
- physical-extent equality across multi-page and non-contiguous mappings.

Then add synthetic page-table hierarchy tests that exercise the verifier without dereferencing arbitrary physical addresses. Finally test the live verifier in QEMU before considering v4 dispatch. These tests must not alter the active v3 path.

## 8. Activation boundary

This document is a design contract, not authorization to activate v4. Protocol v3 remains active. Do not route production dispatch through v4, pass v4 metadata to PMM, free bootloader-reclaimable resources based on v4 descriptors, or enable automatic reclamation until the verifier, producer contract, consumer, and independent review are complete.
