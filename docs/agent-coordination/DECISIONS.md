# Architecture Review Decisions

Record accepted decisions after comparing proposals, independent reviews, repository evidence, and human owner direction.

## Accepted decisions

### 2026-12-06 — Second-architect review cadence

- Claude performs a consolidated independent review after every three completed logical implementation tasks.
- Commits, documentation-only updates, and tiny fixes within one task do not count separately.
- Immediate review is reserved for major architecture decisions or potentially serious correctness issues; the human owner may request one at any time.
- Reviews focus on changes since the last checkpoint and directly relevant dependencies.

### 2026-12-06 — Git-independent local workflow

- The human owner does not have Git installed locally.
- GitHub `main` is the shared source of truth. Do not require local Git commands or pretend local commit/dirty-state metadata is available.
- Claude reports files inspected and local edits; if it cannot establish a GitHub SHA, it says so.
- ChatGPT cross-checks findings against live GitHub source.

### 2026-12-06 — Keep validation-only v4 translation non-fatal

- A v4 validation failure must not prevent an otherwise valid v3 boot.
- Implemented in commit `7d2d446bfb112b6a7b07ea448fcaa1c859c14b31`.
- v3 translation failures remain fatal. No v4 handoff or reclamation is enabled.
- User confirmed the normal QEMU boot and six-pixel output.

### 2026-12-06 — Phase 1.3.5e stale region-array mapping fix

- Remove and verify the old identity mapping before freeing replaced region-array pages; map and verify replacement storage before publishing it and rebuilding the resource inventory.
- Implemented in commits `61a0f40e689762c88f4d86a825494e1f980d874e`, `e3a405e1e2e1afacb5b93dab38d79796d08d90bd`, and `3064b3114f6287063c520f98fd6df3ad0c8c33c8`.
- User confirmed normal QEMU boot and six pixels. Forced memory-map growth test remains outstanding.

### 2026-12-06 — PMM bitmap backing may span adjacent non-USABLE regions

- **Finding:** PMM previously required the complete bitmap page range to fit inside one non-USABLE memory-map entry, rejecting a valid range split across adjacent reserved/reclaimable entries.
- **Decision:** Accept continuous coverage across multiple non-USABLE entries, regardless of entry ordering. Reject any gap or any USABLE segment.
- **Implementation:** `PhysicalMemoryManager::Initialize` now advances a coverage cursor across disjoint entries. Kernel preflight cases were added for adjacent non-USABLE entries, a gap, and a USABLE segment.
- **Commits:** `aa91c7aff6f6a68bcf6b05337984068803885dc3`, `a3fdf08dfa17aafa6c445fb5c98887f901e3ae20`.
- **Status:** Source committed; local build/QEMU validation pending.

### 2026-12-11 — Test EFI memory-map growth without changing normal boots

- Add a one-shot compile-time test hook that makes a successful pre-exit map query enter the existing `EFI_BUFFER_TOO_SMALL` growth path once.
- Discard the old map key and require a fresh `GetMemoryMap` on the next loop iteration after allocations/remapping.
- Enable only with `WinOSEfiForceMemoryMapGrowth=true`; ordinary builds retain firmware-driven behavior.
- Completion marker: `TEST: EFI memory-map growth cycle completed.`
- Implementation commits: `ea30b6c6a7676b8a9ceda90d9f8c3bd905e2cc3f`, `8bd83a0c3d8789aac926b8a7469087aecf53bdf1`.
- **Status:** source committed; forced-build/QEMU validation pending.


### 2026-12-11 — Shared EFI memory-map descriptor validation

- Apply identical base descriptor checks in the active v3 translator and validation-only v4 translator: nonzero page count, page-aligned physical start, overflow-safe extent, and CPU physical-address limit.
- This prevents v3 from silently emitting zero-length regions that the kernel PMM later rejects.
- Added EFI startup preflight cases for a valid extent, zero pages, unaligned base, overflowing extent, and beyond-limit extent.
- Commits: `daeeb6e52157afde3e3cede046d53784e0ad7a4a`, `603a3a57a9e32b8ba9af87275a255403b7402b7c`.
- Status: source committed; local build/QEMU validation pending.


### 2026-12-11 — EFI descriptor preflight logging fix

- `DEBUG_PRINT` requires a literal level token; conditional expressions cannot be passed as its first argument because the macro concatenates string literals.
- Use explicit `if/else` branches with literal `INFO` and `ERROR` arguments in EFI preflight tests.
- Commit: `501f1710593ad447e07c071344ab4e0a68f67132`.
- Build/QEMU validation remains pending.

### 2026-12-11 — Approve three-task EFI/PMM enhancement cycle

- Claude reviewed the PMM bitmap coverage change, EFI memory-map growth injection, and shared EFI descriptor validation. All three tasks were APPROVED; final verdict APPROVED.
- ChatGPT independently cross-checked current GitHub `main`: PMM cursor coverage and tests align; the growth injection enters the actual growth/reallocation/remapping path and obtains a fresh map key; both EFI translators use the shared descriptor validator.
- No blocking defect was identified.
- Validation boundary: the growth injection exercises the loader's recovery branch but does not prove compatibility with every firmware's genuine `EFI_BUFFER_TOO_SMALL` behaviour.
- Keep protocol v3 active. Do not enable v4 handoff or resource reclamation.
- Next scheduled Claude review follows three additional logical implementation tasks.
