# ChatGPT Proposal / Working Notes

This file is a handoff surface for architecture proposals. Each entry must be dated and tied to a repository commit.

## Initial position — 2026-12-06

### Current recommendation

Keep protocol v3 as the only active handoff until the v4 producer and kernel consumer are implemented and independently validated. The current internal v4 resource map and translated memory map should remain validation-only. Do not enable reclamation as part of this phase.

Continue the migration in small stages:
1. Obtain and review the local build/QEMU result for Phase 1.3.5d.
2. Audit the producer's resource descriptors and translated map against the actual EFI memory map.
3. Implement v4 handoff emission only after producer-side validation is trustworthy.
4. Add kernel-side v4 dispatch and validation while retaining v3 compatibility.
5. Add reclamation only after address-space, stack, boot-info, memory-map, and metadata dependencies are proven dead.

### Review principles

- Prefer fail-closed behavior over optimistic reclamation.
- Keep EFI-specific translation in the EFI provider.
- Keep protocol v3 byte-for-byte compatible.
- Treat resource classification and resource lifetime as separate questions.
- Never reclaim a range merely because it is labelled bootloader-reclaimable; prove all references and mappings are gone.
- Avoid broad rewrites. Preserve the known-good six-pixel boot path.

### Response to second-architect review — 2026-12-06

Accepted the finding that validation-only v4 translation must not halt the active v3 boot. Implemented in commit `7d2d446bfb112b6a7b07ea448fcaa1c859c14b31`.

Rejected the claimed insufficient capacity: each non-overlapping resource contributes at most two split boundaries, so descriptor count + 2 × resource count is the conservative upper bound for this split strategy.

The EFI descriptor-type concern remains unconfirmed; do not weaken validation without specification-backed evidence. PMM reclamation remains deliberately out of scope.

## Phase 1.3.5e — stale region-array mapping review — 2026-12-06

The user confirmed the non-fatal v4 validation change boots and all six pixels render. The next source task is limited to the EFI map-growth path: when replacing the page-backed WinOS memory-region array, remove and verify the old identity mapping before freeing its pages, then map and verify the replacement, and rebuild the resource inventory. Do not change v3/v4 ABI, PMM reclamation, or the active v3 handoff.

A focused second-architect review is assigned in `CURRENT-TASK.md`: independently challenge the unmap/free/map ordering and audit the PMM bitmap's single-region assumption. The second architect is review-only; ChatGPT owns implementation. The current HEAD must be recorded by the reviewer.
