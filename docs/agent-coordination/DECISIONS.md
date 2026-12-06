# Architecture Review Decisions

Record decisions made after comparing the primary architecture proposal, second-architect review, repository evidence, and human project-owner direction.

Do not treat an unreviewed proposal as an accepted decision.

## Decision log

### 2026-12-06 — Establish second-architect review workflow

- **Decision:** Use the local coding agent as an independent architecture reviewer, not an automatic implementation authority.
- **Reason:** Independent criticism is valuable, while source changes must remain controlled and reviewable.
- **Accepted constraints:** The agent may inspect the local working tree and write its review document, but this initial assignment is review-only. No source edits, commits, pushes, or branch changes.
- **Status:** Accepted as the coordination workflow.

### 2026-12-06 — Keep validation-only v4 translation non-fatal

- **Finding:** EFI halted if `TranslateEfiMemoryMapV4` failed, although v3 remained the active handoff and the v4 result was discarded.
- **Decision:** Accepted. A v4 validation failure must not prevent an otherwise valid v3 boot.
- **Implementation:** Commit `7d2d446bfb112b6a7b07ea448fcaa1c859c14b31`. The producer records a volatile local diagnostic flag and continues to unchanged v3 translation. No logging occurs between final `GetMemoryMap` and `ExitBootServices`.
- **Constraints:** v4 validation still runs; v3 translation failures remain fatal. No v4 handoff or reclamation is enabled.
- **Validation:** Source change committed; local compile and QEMU test pending.

### Pending — Remaining Phase 1 boot architecture findings

Capacity-bound concern is rejected; conventional-memory coverage requires evidence; PMM bitmap coverage and stale mapping findings need targeted review.
