# Current Task — C-01 Trusted Entry Transition

**Repository:** `amalangelo9137/WinOS-Base`
**Branch:** `main`
**Phase:** Hydrogen Phase 1 — Boot Architecture
**Status:** awaiting independent second-architect review; no source implementation started.

## Direction check

The current work remains aligned with Phase 1's stated core-foundation roadmap:
- refine the UEFI-to-kernel handoff;
- stabilize kernel entry and initialization;
- establish reliable QEMU/OVMF boot testing;
- ensure the kernel can take ownership of its execution environment.

C-01 is directly in scope: current kernel entry code consumes boot metadata before independently proving the relevant mappings. The fix must be limited to the transition contract and pre-VMM metadata verification.

The preceding five-task cycle included substantial v4 validation-only work. That work is now closed. Do not continue expanding v4 validation unless a concrete C-01 dependency requires it. v4 dispatch, PMM integration, resource reclamation, and automatic release remain deferred.

## Active assignment

Claude is asked to challenge the proposed C-01 transition design only. See:
`docs/agent-coordination/CLAUDE-ASSIGNMENT-C01-TRANSITION.md`.

Review requirements:
- verify the real EFI/PE/MS x64 call chain and assembly stack transition;
- challenge whether the root and stack can be activated before metadata verification;
- validate the proposed non-circular pre-VMM page-table walk;
- verify the actual producer mapping contract;
- recommend the smallest safe implementation and focused tests;
- explicitly assess Phase 1 scope alignment.

Claude is reviewer only; no concurrent source edits. The owner makes the final architecture decision.

## Implementation guardrails

- Keep Boot Protocol v3 as the only active handoff and preserve its in-memory ABI.
- Keep v4 validation-only; no v4 dispatch, PMM consumption, or reclamation.
- Do not force all metadata allocations inside BootstrapMemory.
- Do not call initialized VMM/PMM APIs from the pre-VMM verifier.
- Do not dereference boot-info or nested metadata until the active hierarchy proves the relevant mapping and backing.
- Continue on `main`; no new branch by default.
- The owner runs local builds and QEMU tests. Never report those as passed until the owner supplies results.
- Keep changes narrowly scoped; no unrelated editor, SDK, driver, or application work.

## Current technical state

- Phase 0 visible-pixel boot path is complete.
- Phase 1 currently uses EFI-produced four-level x86-64 page tables; the kernel later builds and activates its own hierarchy.
- v3 is the active EFI-to-kernel protocol.
- v4 ABI/resource inventory and validators remain validation-only.
- The latest five-task cycle and its Claude review are complete. ChatGPT cross-checked the review and confirmed C-01/S-01 as the remaining real early-entry trust gap; several other reported findings were inaccurate or not demonstrated.
- Candidate four-argument private entry envelope is a proposal only. It must pass independent review before implementation.

## Next gate

Do not implement the transition change until the second-architect review returns and its findings are reconciled. Then implement only the approved minimal design, add focused synthetic tests, and request owner-run build/QEMU validation.
