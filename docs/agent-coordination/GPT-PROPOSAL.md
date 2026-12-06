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

### Awaiting second-architect review

No second-architect findings have been received yet. Add the reviewed commit SHA and respond to each finding in `DECISIONS.md`.
