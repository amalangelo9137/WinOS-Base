# Second-Architect Review — Phase 1.3.5e

**Review supplied:** 2026-12-06  
**Reviewer:** local second-architect agent (Claude)  
**Baseline:** Claude could not establish an exact commit SHA or local dirty state because Git was unavailable. Review content reflects its local project snapshot; exact synchronization with GitHub was not proven.

## Findings and cross-check

### Confirmed: PMM bitmap single-region restriction

- **Location:** `Kernel/Memory/PhysicalMemoryManager.cpp`, previous bitmap reservation check.
- **Evidence:** old code accepted the bitmap only if one non-USABLE region contained the entire range.
- **Impact:** false PMM initialization failure when adjacent non-USABLE entries split the bitmap backing.
- **Decision:** fix narrowly by checking continuous coverage across entries and rejecting gaps/USABLE segments.
- **Implementation:** commits `aa91c7aff6f6a68bcf6b05337984068803885dc3` and `a3fdf08dfa17aafa6c445fb5c98887f901e3ae20`.

### Confirmed by source cross-check: Phase 1.3.5e unmap ordering

- Old identity mappings are verified and cleared before the old physical pages are freed.
- Replacement pages are mapped and permission-checked before metadata publication and resource-map rebuild.
- Provider tables are inactive in CR3 during this EFI path, so no TLB invalidation is needed.
- Claude's report incorrectly claimed the helper executes `invlpg`; it does not.
- Claude also repeated an obsolete dangling-mapping finding later in the report, contradicting its own Focus A assessment. Treat that duplicate as stale.

### Rejected: v4 region-capacity finding

For this algorithm, each non-overlapping resource contributes at most two split boundaries. `DescriptorCapacity + 2 * ResourceCapacity` is a conservative bound for the current split strategy. The reported capacity failure was not demonstrated.

### Unproven: EFI descriptor type concern

The claim that an actively allocated resource extent may validly be described as `EfiConventionalMemory` was not supported with specification evidence. Keep coverage validation strict; do not weaken it based on this report alone.

### Known limitation, not a current bug: reclaimable memory

PMM currently frees only `WINOS_MEMORY_USABLE`. No v4 handoff or reclamation is active. Do not enable reclamation until kernel ownership/lifetime validation exists.

## Validation still required

- Build the current kernel and run the PMM preflight cases.
- Confirm the adjacent-non-USABLE test passes.
- Confirm the gap and USABLE-interior tests fail initialization as intended.
- Separately force EFI memory-map growth to validate the Phase 1.3.5e path; normal six-pixel boot does not prove that branch ran.

## Review limitations

Claude's report included several old findings from an earlier review and could not establish its exact local baseline. ChatGPT cross-checked the relevant source against GitHub `main`. No claim is made that Claude tested the newly added PMM cases.
