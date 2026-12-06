# Agent Coordination Status

Last updated: 2026-12-06

## Roles

- Human project owner: priorities, local builds/tests, final decisions.
- ChatGPT: architecture planning, repository audits, integration, implementation and review.
- Local second-architect agent: independent design challenge and review.

## Current repository baseline

- Repository: `amalangelo9137/WinOS-Base`
- Working branch: `main`
- Active boot handoff: protocol v3.
- v4 ABI declarations: present.
- EFI internal v4 resource inventory: implemented.
- EFI v4 memory-map translator: implemented as validation-only.
- Kernel v4 consumer: not implemented.
- v4 handoff emission: not enabled.
- Resource reclamation: not implemented.
- Latest Phase 1.3.5d local build/QEMU result: awaiting user report.

## Latest implementation

- Commit: `7d2d446bfb112b6a7b07ea448fcaa1c859c14b31`
- v4 memory-map translation failure is now non-fatal while v3 remains active.
- Failure is retained in a volatile local diagnostic flag; no firmware logging occurs between final GetMemoryMap and ExitBootServices.
- v3 translation failure remains fatal.
- Local compile and QEMU boot test are pending.

## Immediate next action

Build WinOS-EFI and boot QEMU. Confirm the existing six-pixel test still passes. Then proceed to stale mapping and PMM bitmap findings.

## Workflow

1. Human owner updates local repository from `main`.
2. Local second architect reads the task and architecture documents.
3. Local agent writes findings to `CLAUDE-REVIEW.md`.
4. Human owner shares the review with ChatGPT (or syncs the coordination file to GitHub).
5. ChatGPT checks each finding against the live repository and records a response.
6. Human owner accepts/rejects/defer decisions in `DECISIONS.md`.
7. Only then do we implement approved changes.

## Synchronization warning

The local working tree and GitHub `main` may differ. Every review must name the exact commit SHA and mention uncommitted local changes. Do not combine findings from different baselines without saying so.
