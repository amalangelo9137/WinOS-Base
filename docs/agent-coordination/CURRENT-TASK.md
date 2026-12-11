# Current Task — C-01 Trusted Entry Transition

**Repository:** `amalangelo9137/WinOS-Base`
**Branch:** `main`
**Phase:** Hydrogen Phase 1 — Boot Architecture
**Status:** second-architect review reconciled; narrow implementation is next.

## Direction and scope

C-01 remains directly aligned with Phase 1:
- refine the UEFI-to-kernel handoff;
- stabilize kernel entry and initialization;
- establish reliable boot testing;
- ensure the kernel takes ownership of its execution environment.

The preceding v4 validation-only cycle is closed. Do not expand v4 validation, dispatch, PMM integration, resource reclamation, or automatic release as part of C-01.

## Review outcome

Claude returned **APPROVE WITH CONDITIONS** for the four-register private entry envelope and pre-VMM mapping verification. The review was cross-checked against current `main`.

Confirmed:
- EFI currently calls the PE entry with one argument.
- `KernelMain` reads the boot magic before the producer CR3 is installed.
- `KernelStartV2` dereferences boot-info and architecture state to obtain CR3 and stack values before the transition.
- EFI currently constructs a four-level hierarchy with recursive slot 510 and maps boot-info, architecture state, memory map, the active firmware stack, and the dedicated kernel stack.

## Reconciled transition sequence

Use a private four-argument Microsoft x64 entry contract:
- RCX: boot-info virtual address;
- RDX: producer page-table root physical address;
- R8: dedicated kernel stack top;
- R9: recursive mapping index.

The v3 in-memory structures remain byte-for-byte unchanged.

Important refinement to Claude's suggested order:
1. EFI supplies the four values from its trusted producer-side locals after `ExitBootServices`.
2. `KernelMain` performs no boot-info dereference; it forwards the four arguments.
3. Kernel entry validates scalar form only, including root alignment/physical bounds, canonical stack top, and recursive-index bounds.
4. Install the producer CR3 while retaining the current firmware stack. This is an explicit producer trust boundary: v3 already requires the firmware stack to remain mapped and writable during transition.
5. Verify CR3, paging-mode assumptions, and recursive mapping. Use a minimal read-only pre-VMM walker; do not call initialized PMM/VMM or dereference metadata first.
6. Verify the boot-info range using the current producer identity-mapping contract before reading any field.
7. Verify the architecture-state range before reading it. Compare its root, stack top, and recursive index against the independent register values.
8. Verify the complete dedicated kernel-stack range and permissions, then switch to it.
9. Only then enter normal kernel initialization and consume the remaining v3 metadata through the existing path.

Do not claim the kernel independently verified the firmware stack before executing on it: the firmware stack is necessarily the trusted bridge across CR3 installation. Its mapping is guaranteed by the EFI producer contract and is independently inspectable only after the switch.

The recursive-address formula in the Claude report is not implementation-ready as written: it omits explicit canonical sign extension and does not fully describe the level-specific table-address construction. Derive and test the four-level recursive walk against the actual slot-510 hierarchy in `EFI/X64Paging.h`; do not copy the abbreviated formula verbatim.

## Implementation guardrails

- Keep Boot Protocol v3 as the only active handoff; preserve all v3 structure sizes, offsets, and semantics.
- Keep v4 validation-only; no v4 dispatch, PMM consumption, or reclamation.
- Do not force metadata allocations inside BootstrapMemory.
- The pre-VMM walker must be read-only, allocation-free, firmware-independent, and independent of initialized PMM/VMM.
- Verify every page intersecting each metadata range, with overflow-safe range arithmetic and effective permissions accumulated across all paging levels.
- The initial producer uses four-level paging, 4 KiB leaves, no LA57, no PCID, and no large-page leaves in the mappings being verified. Reject unsupported assumptions.
- Verify metadata physical backing against the current explicit identity-mapping producer contract. Do not infer identity from pointer shape alone.
- No metadata-derived diagnostic strings or fields before the relevant range is proven.
- Continue on `main`; no new branch by default.
- The owner runs local builds and QEMU tests. Never report those as passed until the owner supplies results.

## Focused validation gates

- Pure arithmetic/index/range tests for all four levels, canonical boundaries, page-range iteration, overflow, and permission accumulation.
- Synthetic page-table tests for 4 KiB mappings, absent entries, invalid parent permissions, unsupported large pages, and wrong physical backing.
- Live QEMU smoke test after the transition change; preserve the existing expected kernel markers and six-pixel output.
- No real-hardware CR3 transition claim without an actual hardware test.

## Current technical state

- Phase 0 visible-pixel boot path is complete.
- Phase 1 uses EFI-produced four-level x86-64 page tables; the kernel later builds and activates its own hierarchy.
- The v3 handoff is active.
- v4 ABI/resource inventory and validators remain validation-only.
- The previous five-task cycle and its independent review are complete.
- C-01 is now the active implementation task; no source changes for C-01 have been made yet.
