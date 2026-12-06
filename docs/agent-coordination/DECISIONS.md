# Architecture Review Decisions

Record accepted decisions after comparing proposals, independent reviews, repository evidence, and human owner direction.

## Decision log

### 2026-12-06 — Second-architect review cadence

- **Decision:** Claude performs a consolidated independent review after every three completed logical implementation tasks, rather than after every task or small commit.
- **Counting:** Count meaningful implementation tasks, not commits. Documentation-only updates and small fixes within a task do not count separately.
- **Exceptions:** An immediate review may be requested for a major architectural decision or potentially serious correctness issue. The human owner may request one at any time.
- **Review scope:** Focus on changes since the last reviewed baseline and directly relevant dependencies. Keep the assignment concise; use stable architecture docs as references rather than duplicating them into the prompt.
- **Tracking:** `STATUS.md` lists the completed tasks and next review point; `CURRENT-TASK.md` contains only the active assignment.
- **Status:** Accepted by the human owner.

### 2026-12-06 — Keep validation-only v4 translation non-fatal

- **Finding:** EFI halted if `TranslateEfiMemoryMapV4` failed, although v3 remained the active handoff and the v4 result was discarded.
- **Decision:** A v4 validation failure must not prevent an otherwise valid v3 boot.
- **Implementation:** Commit `7d2d446bfb112b6a7b07ea448fcaa1c859c14b31`. The producer records a local diagnostic flag and continues to unchanged v3 translation. No logging occurs between final `GetMemoryMap` and `ExitBootServices`.
- **Constraints:** v4 validation still runs; v3 translation failures remain fatal. No v4 handoff or reclamation is enabled.
- **Validation:** User confirmed the normal QEMU boot and six-pixel output.

### 2026-12-06 — Phase 1.3.5e stale region-array mapping fix

- **Decision:** Remove and verify the old identity mapping before freeing replaced region-array pages; map and verify replacement storage before publishing it and rebuilding the resource inventory.
- **Implementation:** Commits `61a0f40e689762c88f4d86a825494e1f980d874e`, `e3a405e1e2e1afacb5b93dab38d79796d08d90bd`, and `3064b3114f6287063c520f98fd6df3ad0c8c33c8`.
- **Validation:** User confirmed the normal QEMU boot and six pixels. A forced memory-map growth test remains outstanding.
- **Status:** Implementation present; independent review and targeted growth-path validation pending.

### Pending

- Reassess the PMM bitmap single-region containment assumption after the focused second-architect review.
- Do not enable v4 handoff or resource reclamation until producer and kernel consumer validation is complete.
