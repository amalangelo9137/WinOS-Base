# Architecture Review Decisions

Record decisions made after comparing the primary architecture proposal, second-architect review, repository evidence, and human project-owner direction.

Do not treat an unreviewed proposal as an accepted decision.

## Decision log

### 2026-12-06 — Establish second-architect review workflow

- **Decision:** Use the local coding agent as an independent architecture reviewer, not an automatic implementation authority.
- **Reason:** Independent criticism is valuable, while source changes must remain controlled and reviewable.
- **Accepted constraints:** The agent may inspect the local working tree and write its review document, but this initial assignment is review-only. No source edits, commits, pushes, or branch changes.
- **Status:** Accepted as the coordination workflow.

### Pending — Phase 1 boot architecture review

Await the independent review in `CLAUDE-REVIEW.md`. Each substantive finding will be accepted, rejected, or deferred here with a short rationale.
