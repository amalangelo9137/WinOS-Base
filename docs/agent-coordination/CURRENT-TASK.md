# Current Second-Architect Assignment

## Assignment

Perform a focused, independent review of the current Phase 1.3.5e memory-map growth lifecycle. This is review-only; ChatGPT is implementing the source change.

## Baseline

- Repository: `amalangelo9137/WinOS-Base`
- Branch: `main`
- Active boot handoff: protocol v3.
- Current task: Phase 1.3.5e — eliminate stale page-table mappings when the EFI memory-region array is replaced during memory-map buffer growth.
- Review the actual current HEAD SHA and report it. Do not rely on the SHA below.
- The user has confirmed the previous non-fatal v4-validation change boots and displays all six pixels.

## Read first

1. `docs/agent-coordination/ARCHITECTURE.md`
2. `docs/architecture/BOOT-RESOURCE-OWNERSHIP.md`
3. `docs/architecture/EFI-BOOT-PRODUCER-INVENTORY.md`
4. `EFI/main.c`
5. `EFI/X64Paging.h`
6. `Kernel/Memory/PhysicalMemoryManager.cpp`
7. `Kernel/Boot/KernelEntryV2.cpp`

## Focus A — stale mapping correction

Inspect the EFI memory-map growth path and independently assess this proposed safe ordering:

1. Allocate replacement map buffer and replacement page-backed region array.
2. Remove the old region-array identity mapping from the provider page tables, verifying the mapping being removed is the expected identity mapping and the extent is page-aligned.
3. Only after successful unmapping, free the old region-array pages.
4. Install and verify the replacement region-array identity mapping.
5. Update resource descriptors to refer only to the replacement allocation.
6. Continue to the next GetMemoryMap attempt; do not call ExitBootServices with stale metadata.

Check:
- Whether the old mapping can overlap the replacement allocation or any other live mapping.
- Whether page-table intermediate tables may safely remain allocated after clearing leaf PTEs.
- Whether unmapping should verify each leaf maps the expected physical page before clearing it.
- Whether TLB invalidation is relevant (this is pre-ExitBootServices, with provider page tables not yet active via CR3; inspect actual execution context).
- Failure ordering and whether any partial state can be used after a failed unmap/map.
- Whether the descriptor array rebuild remains valid and self-consistent.

Do not implement this proposal; recommend corrections if needed.

## Focus B — PMM bitmap boundary assumption

Independently inspect bootstrap arena bitmap placement and PMM initialization. Determine whether the bitmap's physical backing can straddle adjacent memory-map entries and whether PMM currently assumes the bitmap lies entirely within one non-USABLE region. State whether this is a real current failure, merely a validation limitation, or already handled. Recommend the smallest safe remedy; do not broaden into a PMM redesign.

## Required output

Write findings to `docs/agent-coordination/CLAUDE-REVIEW.md` or return the complete review text.

For each finding include severity, exact function/file, code evidence, failure scenario, smallest correction, confidence, and whether a test is needed.

Also include:
- Exact HEAD SHA reviewed.
- Files inspected.
- Positive confirmations.
- Open questions.
- A short targeted test plan.

## Scope limits

- Review only. Do not edit source, commit, push, or change branches.
- Do not modify protocol v3/v4 ABI, enable v4 handoff, or add reclamation.
- Do not redesign PMM/VMM.
- Do not expand into ARM64, graphics drivers, or Editor work.
