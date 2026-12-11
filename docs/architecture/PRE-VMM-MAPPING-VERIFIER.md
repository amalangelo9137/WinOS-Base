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

A future v4 consumer should use two phases:

### Phase A — trusted transition envelope

1. Enter through the existing, known v3-compatible entry contract.
2. Validate the minimal transition envelope while still executing under the firmware address space. This is the existing trust boundary; do not claim it proves arbitrary v4 metadata mappings.
3. Use only the validated architecture-state fields needed to install the producer's page-table root and kernel stack.
4. Switch to the producer-built CR3 and kernel stack using the existing transition mechanism.

The v4 resource array, memory map, and architecture-specific payload must not be consumed in this phase.

### Phase B — active-root verification, before v4 metadata dereference

1. Obtain the active CR3 and verify that it matches the validated root physical address. Verify paging mode assumptions (four-level paging; no unsupported LA57/PCID mode) and the expected recursive slot.
2. Use the now-active recursive mapping to inspect the active hierarchy. The verifier must be a small pre-VMM routine with no allocator, no PMM dependency, no firmware calls, and no untrusted-pointer dereferences.
3. First verify the boot-info virtual range itself as present, readable, canonical, non-overflowing, and backed by the producer-contract physical address. Only then read its v4 header fields.
4. Verify the full memory-map, architecture-state, and resource-array virtual ranges page by page. Require present/readable mappings and compare each translated physical page against the physical extent described by the producer's resource contract.
5. Only after the resource-array range is independently shown accessible may its descriptors be read. Validate descriptor arithmetic and ensure every page's observed translation matches the declared physical base plus page offset.
6. Require the memory map and architecture payload to pass the same page-by-page check before reading them. Then run the existing structural, overlap, ownership, and memory-map semantic validators.
7. On any mismatch, halt the v4 path closed. Do not fall back to interpreting partially validated v4 data. The active v3 path remains unchanged until a separate v4 consumer is deliberately introduced and reviewed.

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

## 6. Preconditions that remain open

Before implementation, prove and test all of the following:

1. The EFI producer's recursive mapping slot is stable and matches `RecursiveMappingIndex` in the architecture state.
2. The active CR3 equals `PageTableRootPhysicalAddress` after the transition.
3. The recursive mapping exposes all four levels without depending on VMM initialization.
4. The resource-array identity mapping is included in the final producer hierarchy and remains present after CR3 activation.
5. The mapping and backing extents remain unchanged from producer verification through the kernel's verification.
6. The boot-info envelope needed to reach Phase B remains safely accessible across the CR3/stack transition.
7. The current EFI identity-mapping behavior is promoted to a documented ABI guarantee, or replaced by an equally non-circular trusted bootstrap contract.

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
