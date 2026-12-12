# Phase 1 Second-Architect Review — Source Cross-Check

**Date:** 2026-12-12  
**Reviewed report:** `docs/architecture/PHASE1-SECOND-ARCHITECT-REVIEW.md`  
**Source of truth:** current GitHub `main`  
**Disposition:** accept the early-handoff trust concern; correct several stale or mislocated findings before implementation.

## 1. Findings that remain valid

### C-01 / S-01 — early handoff pointer trust

**Status: CONFIRMED, with scope clarification.**

`ValidateBootTransitionInputs` validates the boot-info pointer's alignment/canonical range and validates the architecture-state pointer's alignment, size, canonical range, and overflow. It then dereferences the architecture-state pointer to obtain the root physical address and kernel stack range.

It does not independently prove that the architecture-state virtual range is mapped to the intended physical backing before that dereference. Nor does it prove the backing identity of the boot-info pointer itself. The EFI producer currently maps the boot-info and architecture-state buffers identity-mapped, and the v3 ABI comment says the architecture data must be readable throughout the initial handoff. That is a producer contract, not an independent kernel proof of the active mapping.

The review's suggested rule that all sub-pointers must fall inside `BootstrapMemory` is not correct for the current producer: boot info, architecture state, memory-region array, and bootstrap arena are separate allocations. EFI maps them separately. A fix must validate against the actual producer allocation/mapping contract, not incorrectly force every allocation inside the arena.

**Required direction:** define a non-circular trusted transition envelope and stage validation. The root/stack values needed to activate the producer hierarchy cannot safely be obtained by dereferencing an unverified sub-pointer. A post-CR3 verifier can prove mappings only after the kernel has a trusted means to install the root. This bootstrap trust assumption must be explicit and bounded; do not claim a pre-CR3 live mapping proof that does not exist.

### Root provenance and bootstrap-pool identity

**Status: retain as an explicit prerequisite.**

The state contains root physical and virtual addresses. The current VMM checks the root recursive entry after initialization, but the early transition path does not independently inspect the producer page tables before loading CR3. Preserve the design-note requirements around root provenance, identity-mapped page-table pool, and post-transition verification.

## 2. Findings corrected or rejected

### C-02 — missing resource count

**Status: REJECTED as written.**

`Boot/WinOSBootProtocol.h` defines `WINOS_BOOT_INFO_V4::ResourceMapCount` and `ResourceDescriptorSize`. `ValidateBootInfoV4Metadata` rejects zero counts, counts above 64, wrong descriptor sizes, and multiplication overflow, then iterates exactly `ResourceMapCount` descriptors.

EFI's current `BuildBootResourceMap` emits a fixed inventory of 12 resource entries and returns the actual `ResourceCount`. This is a fixed producer inventory, not a missing protocol count. Future growth may require updating the producer capacity/inventory, but it is not the claimed kernel out-of-bounds condition. Do not change the ABI merely to add a count field that already exists.

### C-05 — framebuffer flag mismatch

**Status: REJECTED as written; retain a cache-policy test only if desired.**

EFI defines `ReadWrite = 0x3 | (1ULL << 63)`, so it includes Present, Writable, and NX. The framebuffer mapping adds `(1ULL << 4)`, the x86 PCD bit. It does not add PWT (bit 3).

The kernel's `RunMemoryRegionPermissionAudit` calls `QueryEffectivePageFlags`, which intentionally returns only effective Present/Writable/User/NoExecute permissions; it does not compare cache bits. The separate `RunKernelOwnedAddressSpaceSmokeTests` checks Present, Writable, PCD, and NX for the framebuffer. Those expectations match the current EFI mapping.

The report attributes the cache-policy mismatch to `RunMemoryRegionPermissionAudit` and calls the EFI bit combination WriteThrough/WriteCombining. That attribution and flag description do not match the current source. No change to framebuffer flags is justified by this finding.

### C-03 — source recursive slot not checked

**Status: NOT DEMONSTRATED.**

`BuildKernelOwnedAddressSpace` deep-clones `m_root` into `candidate_root` before selecting a new recursive slot. It skips the old recursive index and selects only a zero entry in the clone. Since the clone represents the source hierarchy at that point, this also establishes that the selected source slot was empty. An additional source-root check would be redundant unless clone semantics change.

### S-02 — resource descriptor overlap

**Status: REJECTED as written.**

`BuildBootResourceMap` appends each descriptor through `AppendBootResource` and returns `ValidateBootResourceMap(Resources, *ResourceCount)`. The validator checks physical extent overlap and overlapping nonzero virtual extents. The report's claim that the resulting resource descriptors are not checked for overlap overlooks this validation path.

## 3. Correct next work

Do not implement the report's three listed conditions verbatim. The next task should focus on C-01 only:

1. Document which initial values are trusted by the current EFI-to-kernel call contract and why.
2. Separate validation that can occur before CR3 activation from mapping/backing validation that can occur only after the producer root is active.
3. Establish the minimum transition envelope needed to activate the producer root without first trusting the architecture-state pointer.
4. After activation, verify boot-info, architecture-state, memory-map, framebuffer, bootstrap-arena, and resource-array mappings against their expected physical backing before consuming them.
5. Add synthetic tests for the pure range/contract logic and a QEMU test for the live post-transition verifier.
6. Keep protocol v3 active until the contract is implemented, tested, and reviewed. Do not enable v4 dispatch or reclamation.

No source-code fix is authorized by this audit note alone. The next implementation design must resolve the bootstrap circularity rather than paper over it with canonical-address checks or an incorrect assumption that every buffer lies inside the bootstrap arena.


## 4. Current entry call chain and a candidate non-circular envelope

A further source trace establishes the exact current path:

- `EFI/main.c` declares `KERNEL_ENTRY` as `void (*)(void*)` and calls `KernelStart(WinOSBootInfo)`.
- The PE entry is `Kernel/main.cpp::KernelMain(void*)`. It checks the boot pointer's basic address form, then dereferences its first 64-bit word to check the v3 magic before calling `KernelStartV2(boot_info)`.
- `KernelStartV2` then validates the architecture-state pointer and dereferences it to obtain the CR3 root and kernel stack top before writing CR3.
- The EFI producer already has the independent local values `X64State->PageTableRootPhysicalAddress`, `X64State->KernelStackBase + X64State->KernelStackSize`, and `X64State->RecursiveMappingIndex` before calling the kernel.

This identified the candidate that was subsequently reviewed by the independent second architect. Claude returned **APPROVE WITH CONDITIONS**. The implementation follows the four-register private entry envelope but refines the transition order: the kernel retains the firmware stack after installing CR3, verifies the boot-info and architecture-state mappings, verifies the full dedicated kernel-stack mapping, and only then switches RSP.

The root remains a trusted producer input. The current v3 contract now explicitly requires the root page to be identity-mapped at its physical address; this is the bootstrap trust anchor used to inspect the root self-reference. Lower table levels are accessed through the active recursive mapping. The verifier uses the current EFI producer's slot-510 four-level hierarchy and checks page-by-page identity backing and effective permissions before consuming metadata.

**Implementation status (2026-12-12):** source changes are committed on `main`:
- `9b8384ffaaa6400fdd3c673d213ba57b197f52c5` — EFI passes the four register arguments.
- `a741ca16b2ef6820c77801fcd8aa473541120105` — PE entry forwards them without boot-info dereference.
- `f1c1685edc5c51770b72a9feb05c1e0bc9767bf7` and follow-up commits — CR3 transition and pre-VMM mapping verifier.
- `f76e2768137fbd3bc153b703f66a08db1fcf1f18` — v3 root identity trust contract documented without changing structure layout.

The v3 in-memory structures remain unchanged. The private EFI-to-kernel call convention changed; the public v3 structure ABI did not. Local build and QEMU/OVMF validation of this implementation are still pending. Keep v4 dispatch, PMM integration, and resource reclamation disabled.


## Follow-up — disjoint ownership of boot handoff ranges

A further source hardening step addresses a gap not covered by mapping-backing proofs alone: two independently-owned handoff objects could otherwise alias the same identity-mapped pages. The live pre-VMM verifier now checks pairwise disjointness of boot-info, architecture state, memory-map storage, bootstrap arena, firmware stack, dedicated kernel stack, and framebuffer ranges. It uses inclusive last-byte arithmetic with overflow rejection, accepts adjacency, and rejects zero-sized ranges. This does not impose bootstrap-arena containment on separately allocated metadata or framebuffer MMIO.

Synthetic Debug preflight cases cover adjacency, partial overlap, containment, zero-sized range, and arithmetic overflow. Commits: `f11f7ae5f54cd0fad5298f6e8eba8595b7179936` and `d928dc4e9bb20bd2d0a33afe24bc42cc164a1921`. Owner Debug/QEMU validation is pending; no assistant build/runtime test has been run. v3 remains active and v4 validation-only.

## Review follow-up — C-01 trust boundary and shared bootstrap layout

Current source cross-check confirms the highest-level C-01 bootstrap trust concern was addressed by the private four-register EFI-to-kernel transition envelope. EFI passes boot-info pointer, root physical address, kernel-stack top, and recursive index independently. PE entry forwards without dereferencing boot-info. KernelStartV2 installs producer CR3 while retaining the firmware stack, proves the boot-info object's identity backing before reading it, then proves architecture-state backing before reading it, and validates stack, arena, memory-map, and framebuffer ranges before stack transition.

The proposal to require every metadata pointer to reside inside BootstrapMemory is rejected: the current EFI producer separately allocates/maps boot-info, architecture state, and memory-map storage. Their legitimacy is established through page-table backing verification, not arena containment.

The review's missing ResourceMapCount condition is stale: v4 already contains ResourceMapCount and ResourceDescriptorSize, and the v4 validator bounds count, stride, and multiplication. The framebuffer cache-flag mismatch is also not supported by current code: EFI uses Present/Writable/NX plus PCD, and kernel checks those properties.

A real maintainability issue was found: pre-VMM, PMM, and VMM independently validated overlapping bootstrap-arena layout fields. A shared structural contract was added in `Kernel/Memory/BootstrapMemoryLayout.h`, with eight synthetic tests. Mapping identity, page permissions, bitmap memory-map coverage, and root recursive semantics remain separate caller responsibilities.

Implementation is committed on main; owner Debug/QEMU validation is pending. Do not activate v4 dispatch or reclaim producer page tables.


## Follow-up — page-granular handoff backing separation

The byte-range disjointness check was strengthened to compare page-rounded inclusive backing extents. This closes the case where two logically disjoint metadata objects occupy different byte intervals within the same mapped page, and the case where ranges cross different page boundaries but share one backing page. The verifier validates nonzero ranges and overflow-safe inclusive byte ends before rounding outward with the page mask; using inclusive page ends avoids a potentially overflowing align-up operation. It accepts adjacency only when the next range begins on the following page.

The live check covers boot-info, architecture state, memory-map storage, bootstrap arena, firmware stack, dedicated kernel stack, and framebuffer after each range's identity backing and policy have been verified. It does not require metadata or framebuffer to be inside BootstrapMemory. The EFI producer allocates boot-info, architecture state, and the region array as page-backed allocations; the EFI memory-map buffer is a pool allocation whose actual used extent is checked. v3 structures and layout remain unchanged. The v3 producer contract now documents page-level isolation; v3 remains active and v4 validation-only.

Synthetic cases added: same-page byte-disjoint rejection, cross-page backing alias rejection, page-boundary adjacency acceptance, and separation across the canonical low/high halves. Existing overlap/containment/zero/overflow tests remain. Implementation commit: `a726df31429a8dda2e20884c1b4dbb3567cfc17a`. Owner Debug x64/QEMU validation is pending; no assistant build or runtime execution has been performed.


## Synthetic producer fixture — final implementation review and validation — 2026-12-13

The second architect approved the integrated Debug-only synthetic producer fixture, including the corrected effective-NX test expectation. The fixture tests the shared pre-VMM verifier through injected page-table and metadata readers; it does not install synthetic tables into CR3 or perform privileged CR3 operations. Its producer memory-classification oracle remains separate from shared-kernel-verifier assertions.

Owner validation is complete:
- Debug x64/QEMU: all 20 fixture assertions passed.
- The full Debug boot continued through PMM/VMM, active address-space ownership audit, memory permissions, framebuffer, six-pixel output, and CPU fault-test completion.
- Release x64/QEMU: successful boot and all six expected framebuffer pixels confirmed; the fixture is Debug-only.

**Disposition:** close the synthetic fixture task. Do not treat it as an independent boot producer or cross-loader proof.

## Remaining compatibility acceptance — independent producer

Phase 1 still requires a separately implemented producer to boot the same x86-64 kernel under the current v3 contract. The existing EFI producer remains the known-good implementation; the synthetic fixture validates kernel-side acceptance logic only.

The next design must state the independence boundary precisely. Sharing protocol definitions and generic validation utilities is acceptable; reusing the current EFI producer's PE loading, page-table construction, allocation/classification, or handoff-construction implementation would undermine the test. The candidate must preserve the current private Microsoft x64 four-register entry envelope and public v3 structures. No v4 dispatch, resource reclamation, or kernel ABI changes are authorized by this work item.

Acceptance requires a separate producer binary/path, QEMU/OVMF boot of the existing kernel, successful established kernel/VMM/framebuffer markers, and all six pixels. Physical-machine validation remains a separate gate.


## Independent producer design — second-architect conditions — 2026-12-13

The initial proposal received **APPROVE WITH CONDITIONS**. The second architect accepted the standalone UEFI producer strategy but blocked implementation pending C-01…C-11. Required topics included complete CPU/paging/stack/memory-map/ExitBootServices/PE/framebuffer requirements, strict independence auditing, safe isolated packaging, and acceptance tests that exercise non-happy paths.

The revised design is in `docs/architecture/INDEPENDENT-BOOT-PRODUCER-DESIGN.md`, commit `c0ff3168695d49afab03f39339e1550569324e4e`. It incorporates all 11 requested condition groups. A key design decision is to allocate and switch to a separate transition stack before final memory-map acquisition, rather than cloning the existing producer's firmware-stack discovery algorithm. It also requires forced PE relocation, malformed-image negatives, pre-attempt map-buffer growth, an EFI_INVALID_PARAMETER retry, exact kernel markers, identical kernel SHA-256 across producers, unchanged default EFI artifact hash, disposable OVMF NVRAM, and six-pixel screendump/readback in Debug and Release.

**Disposition:** revised design only; implementation remains blocked pending focused second-architect re-review. No EFI-Alt project/source has been created. Existing v3 ABI, current EFI producer, v4 validation-only status, and PMM reclamation policy remain unchanged.

## Independent producer design — second focused re-review — 2026-12-13

The second focused review accepted all original C-01…C-11 amendments but identified B-New-1 and ambiguities A-1/A-2. The design was amended in commit `5f56a25e0aa5bca9c850e29c048deffc5d4bdeed` before any producer implementation:

- **Owned-stack UEFI ABI:** every Boot Services call after the stack switch must satisfy Microsoft x64 ABI. RSP is 16-byte aligned at the CALL instruction; the callee sees 8 mod 16 after the return-address push. Caller allocates 32-byte shadow space and stack arguments. Nonvolatiles RBX/RBP/RDI/RSI/R12–R15, trampoline save/restore, frame/unwind behavior, and all GetMemoryMap/ExitBootServices retry call sites require explicit review. An isolated UEFI Shell trampoline test calls AllocatePages and GetMemoryMap from the owned stack.
- **Transition-stack sizing:** 256 KiB usable minimum, plus one unmapped guard page at each end. Compiler stack-usage and maximum reachable call-path analysis must prove no more than 128 KiB consumption, leaving a 100% margin. If that bound is exceeded, capacity must be at least twice the analyzed maximum. The actual compiler report remains a required implementation-review artifact.
- **Page-table capacity:** derive distinct paging-structure-page demand from the alternate mapping plan, then add at least 25% reserve (minimum four pages). Reject arithmetic overflow and halt on exhaustion. The implementation review must show the calculation, not just a chosen constant.
- **Recursive index audit:** verify index 509 in the PML4 recursive entry, `WINOS_BOOT_X86_64_STATE.RecursiveMappingIndex`, and R9.

Optional near-guard stress is deferred. The isolated trampoline test and compiler sizing evidence are mandatory. The revised design is awaiting focused second-architect re-review; no alternate producer code is authorized or present. Existing producer and v3/v4/PMM guardrails remain unchanged.
