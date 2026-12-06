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

## Immediate next action

Run the independent architecture audit described in `CURRENT-TASK.md`. Record the exact HEAD SHA first. Do not edit source files during the review.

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
