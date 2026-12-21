# Agent Coordination Status

Last updated: 2026-12-21

## Repository baseline

- Repository: `amalangelo9137/WinOS-Base`, shared branch `main`.
- Active handoff: protocol v3; v3 ABI/behavior unchanged.
- EFI-side v4 resource inventory and translation are validation-only.
- Kernel v4 consumer, v4 handoff emission, and resource reclamation are not implemented.
- Human owner has no Git CLI; GitHub `main` is the shared source of truth.

## Current Phase 1 checkpoint — 2026-12-21

- 11F-3M-2 framebuffer MMIO coverage/mapping/v3 descriptor population: **CLOSED**. Owner Debug/Release host harnesses and integrated QEMU runtime passed; independent source review found no blocker.
- 11F-3M-3 post-EBS kernel PE entry: **CLOSED** for owner Debug/Release builds and the checked-in QEMU/OVMF run. Debugcon proves EBS success and kernel transfer; serial proves CR3/handoff, kernel/VMM, PMM, ownership/permission, framebuffer/pixel, and CPU fault-test completion.
- Original EFI SHA-256 investigation: **RESOLVED**. Commit `d3a78229525c599ef7ef8a03e799c42ce214e778` updates generated EFI outputs. Its build records show the MSVC toolset moving from 14.51.36231 to 14.52.37025; the current tracked binary hash matches the owner's local `1066B52A...` hash. `EFI/WinOS-EFI.vcxproj` has a post-build copy into the default virtual-drive path, so a full solution build can replace that artifact. The isolated `Build-AltEFI.cmd` retains a before/after hash guard.
- EFI-Alt controlled map-growth injection: implemented in `WinOSAltRefreshMemoryMap`, guarded by `WinOSAltForceMemoryMapGrowth=true`. It deliberately discards one successful map snapshot/key, executes the existing buffer-growth branch, then requires a fresh successful `GetMemoryMap`. Both markers and the validation boundary are documented in `docs/architecture/PHASE1-MEMORY-MAP-GROWTH-VALIDATION.md`. Source/build commits: `ed5cb87f2ea9bf97fb166467892a46ea98c03a00`, `b65050af54c6e7fe0aa6bb7fe12fc259be995851`, `07a0e2214d8f95cc1f92c3172ddfcdf2198e9d95`, `58d0e4a2e71eb5bae24aa12d07163f249b7462f4`, `3167054e6d86e0f28914e6209e6136a1f6409592`, `6de4a6b04bcc29982bd0d2e4f4500f4b6282eab2`.
- Overall independent-producer design acceptance remains **OPEN**: the owner-confirmed Release QEMU boot and six-pixel readback are recorded; EFI-Alt now has an opt-in one-shot pre-EBS map-buffer growth injection (`Build-AltEFI.cmd Debug GrowthTest` / `Release GrowthTest`), but its forced Debug/Release QEMU validation is pending. The live `EFI_INVALID_PARAMETER` EBS retry, runtime relocation trace, justified bootstrap-pool and external-store capacity worksheets, recorded QEMU/OVMF and same-kernel-hash evidence, resolution of the trampoline launch-method deviation, and final evidence-complete second-architect review remain open. Physical-machine validation is also outstanding.
- Preserve protocol v3, v4 validation-only, and current PMM policy. No physical-machine test is authorized by this checkpoint.

## Independent producer design approval and source audit — 2026-12-13

- Claude's focused second-architect re-review returned **APPROVE** for design commit `fea0ac39d21810f9bb41e9d6d9ddf4a2f09c88ae`. Gemini's four blockers (page-granular handoff isolation, separate page-table budgets, ExitBootServices latch/retry rules, and CPU-state fail-closed checks) are closed.
- The source/build audit is recorded in `docs/architecture/INDEPENDENT-PRODUCER-SOURCE-AUDIT.md` (commit `f645e29eb212e750383b316db45da58af0af13bd`).
- Tracked GitHub artifact baselines:
  - EFI `Build/VirtualDrive/EFI/BOOT/BOOTX64.EFI`: current tracked SHA-256 `1066b52ab5917315749d888914cd83ef82d1dd4bb3353a3395073199bed6af32`.
  - Previous tracked version at parent `bd60bdae0d3d07d00920bf2cac9d1849a8de1674`: SHA-256 `8b3f6cd38099eb1b224947091efce8d3ce00aa938882947d0c659232d380c83c`.
  - Kernel `Build/VirtualDrive/KERNEL`: current tracked SHA-256 `b4d58d97abfb1c407d774770226203e354809f045d86ff3c3645977f78e08968`.
  - The owner's local EFI hash `1066B52A...` matches the current tracked artifact. The former `33DD7104...` baseline was stale.
- Build-isolation finding: the current EFI project imports `WinOS.props`, which sets shared output/intermediate paths, adds the `vshacks.h` forced include and inherited EFI libraries, and the project post-build copies over `Build/VirtualDrive/EFI/BOOT/BOOTX64.EFI`. The alternate test/project must not import `WinOS.props` or reuse that post-build flow.
- Kernel source audit reconfirmed the PE entry `KernelMain`, the four-register private envelope, 4 KiB page size, CPUID physical-address policy, CR0/CR4/EFER checks, page-rounded seven-range disjointness, and framebuffer cache-disable requirement.
- No `EFI-Alt/` implementation has begun. Existing EFI producer, kernel source, v3 ABI, PMM policy, and v4 validation-only gate remain unchanged.
- The isolated UEFI Shell trampoline harness is now committed under `Tests/UEFIStackTrampoline/`; build project: `UEFIStackTrampolineTest.vcxproj`; build command: `Build-StackTrampoline-Test.cmd`; post-run isolation check: `Verify-StackTrampoline-DefaultEFI.cmd`.
- The harness allocates a 256 KiB owned stack, switches RSP, calls `AllocatePages` and `GetMemoryMap` through explicit Microsoft x64 assembly wrappers, records each caller RSP, checks 16-byte call-site alignment, 32-byte shadow space, GetMemoryMap's fifth stack argument, wrapper/trampoline local slots, and the pushed return-address slot, and checks nonvolatile sentinels for RBX/RBP/RDI/RSI/R12–R15. It prints stack bounds, call-site RSPs, statuses, descriptor metadata, and sentinel masks. The test returns to the original firmware stack and does not call ExitBootServices.
- The isolated project does not import `WinOS.props`; it uses separate output/intermediate/package paths. The build script hashes the local default EFI artifact before and after the build; a separate verifier checks the same baseline after UEFI Shell execution. `dumpbin /DISASM` output is generated when available.
- Owner build, generated listing/disassembly review, UEFI Shell runtime test, and printed diagnostics are **pending**. No assistant-side MSBuild or QEMU run is claimed.
- Next gate: owner runs the build command, reviews the generated C listing and linked disassembly, then launches the packaged app from UEFI Shell on a separate FAT test disk with disposable OVMF variables. Send the build log and runtime diagnostics for source/ABI review.

## Latest implementation/review checkpoint — APPROVED

Three logical tasks completed and tested by the project owner:

1. **PMM bitmap backing coverage:** continuous coverage across adjacent non-USABLE entries; gaps and USABLE segments rejected. User confirmed preflight markers and six-pixel QEMU output. Commits: `aa91c7aff6f6a68bcf6b05337984068803885dc3`, `a3fdf08dfa17aafa6c445fb5c98887f901e3ae20`.
2. **EFI memory-map growth fault injection:** compile-time one-shot injection exercises the existing growth branch, discards the stale map key, and obtains a fresh map/key after reallocation/remapping. User confirmed growth marker and six-pixel boot. Commits: `ea30b6c6a7676b8a9ceda90d9f8c3bd905e2cc3f`, `8bd83a0c3d8789aac926b8a7469087aecf53bdf1`.
3. **EFI descriptor validation consistency:** shared validation in v3/v4 for nonzero pages, alignment, overflow-safe extent, and CPU physical limit; five startup preflight cases. User confirmed all markers and six-pixel boot. Commits: `daeeb6e52157afde3e3cede046d53784e0ad7a4a`, `603a3a57a9e32b8ba9af87275a255403b7402b7c`, `501f1710593ad447e07c071344ab4e0a68f67132`.

### Second-architect review

- Claude reviewed the three tasks and marked each APPROVED; final verdict APPROVED.
- ChatGPT independently cross-checked the current GitHub `main` source and found no blocking defect.
- Task 2's controlled injection validates the loader's growth branch; it does not replace testing against additional real firmware implementations.
- Keep v4 handoff and resource reclamation disabled.

## Current cycle — all 5 tasks complete; second-architect review completed

**Task 1 — EFI v4 memory-map translator preflight — passed.** Commit: `02e9c5dca34061b9d70fc86d472d95e0d3c51742`.
- Synthetic success case verifies exact splitting around two resources, producer reclaimability, kernel ownership, and reserved untracked loader-data segments.
- Negative cases cover resource coverage gaps, overlapping/unsorted EFI descriptors, a resource inside conventional memory, insufficient output capacity, and nonzero reserved metadata.
- Producer-owned resources with `NEVER_AUTOMATIC` are explicitly verified to remain reserved.
- The preflight is wired into EFI startup. Protocol v3 remains active; v4 handoff emission and reclamation remain disabled.
- Owner confirmed all eight named PASS markers and `EFI v4 translator preflight: COMPLETE` from QEMU. The six-pixel framebuffer result was not included in that report.

 
**Task 2 — kernel-side v4 metadata validation, validation-only — passed.**
- Added a separate v4 metadata validator and 29 preflight cases in `Kernel/Boot/KernelEntryV2.cpp`.
- Covers header identity/flags, memory-map and resource-array ranges, count/stride bounds, resource kind/ownership/release enums, page alignment, physical limit, canonical virtual ranges, physical/virtual overlap, reserved fields, and non-producer automatic-release rejection.
- Commits: `78fbc4410da5fd7f27efc568d865fe1386f57b3a`, `35c7d65f57094d090e6637e27e77a9aa8cf616e9`, `8bae1382116066e278bc9684955bc468c5d5b761`.
- Existing v3 dispatch remains unchanged. No v4 consumer activation or resource reclamation.
- Owner supplied all 29 named `KM:BOOTV4:PREFLIGHT:PASS` markers and `KM:BOOTV4:PREFLIGHT:COMPLETE`; runtime preflight passed.
- The submitted log did not include framebuffer pixel markers, so no new six-pixel confirmation is recorded for this task.

**Task 3 — V4 metadata range isolation and memory-map semantic validation — passed.** Added pairwise virtual-range isolation among boot info, memory map, architecture state, and resource descriptors; validated memory-map alignment, ordering, non-overlap, type/reserved fields, physical bounds, and complete resource coverage/classification. Added 11 cases, bringing the suite to 40. Owner supplied all 40 named `KM:BOOTV4:PREFLIGHT:PASS` markers and `KM:BOOTV4:PREFLIGHT:COMPLETE`. Commits: `0f71153a8a3996bc67f2d4d30fabfb588b8a64dd`, `1481e0e19cc92ef5b10d1a5cebc1714672380bb6`, `56e9bb4409c887c1dd78d8118ccabea65b00e958`. The log did not include framebuffer pixel markers; no new six-pixel confirmation is recorded. v3 dispatch remains active; no v4 reclamation.

**Task 4 — V4 metadata backing-identity audit — complete (prerequisite documented; no unsafe code added).** The current VMM Translate API is unavailable before VMM initialization, while v4 metadata pointers cannot be dereferenced until their backing mappings are proven. Resource descriptors alone do not establish live CR3 mappings. Documented the circular-trust boundary and required early-boot mapping-verifier prerequisite in `docs/architecture/EFI-BOOT-PRODUCER-INVENTORY.md` (commit `de2e005cb9c80886889571f0cba8fc1813d82647`). Existing 40-case suite covers safe arithmetic, canonicality, virtual aliases, resource extents, and map coverage, but not live page-table backing identity. v3 remains active; no v4 dispatch or reclamation.

**Task 5 — Pre-VMM page-table inspection design — complete (design-only).** Audited EFI's four-level producer hierarchy, metadata mappings, page-table pool, root fields, and later resource-array mapping. Added `docs/architecture/PRE-VMM-MAPPING-VERIFIER.md` (commit `09af6dad6cb124a16e077c69729d3148810386a2`) defining a two-phase transition/active-root verification design, page-by-page backing and permission checks, the identity-mapping bootstrap rule, and unresolved preconditions. No live walker or new arithmetic helper was introduced, so no executable arithmetic tests were applicable; a focused test matrix is specified in the design note. v3 remains active; no v4 dispatch, PMM integration, or reclamation.

**Review checkpoint — completed.** Claude verdict: APPROVED WITH CONDITIONS. Report: `docs/architecture/PHASE1-SECOND-ARCHITECT-REVIEW.md`. ChatGPT's source cross-check: `docs/architecture/PHASE1-REVIEW-FOLLOWUP.md`, commit `483be37fa59509835f1bd5d0b72b2cb064935af7`. C-01/S-01 is confirmed as an early-handoff backing-trust gap. C-02 (resource count), C-05 (framebuffer flags), C-03 (recursive slot), and S-02 (resource overlap) are inaccurate or not demonstrated as written. Do not apply those proposed fixes verbatim.

## Completed task — C-01 trusted entry transition

Claude's **APPROVE WITH CONDITIONS** review was reconciled. The implementation is committed on `main`; the owner confirmed Release x64 + QEMU/OVMF smoke validation on 2026-12-12, including all six expected framebuffer pixels.

Implemented:
- EFI passes boot-info pointer, root physical address, kernel-stack top, and recursive index in RCX/RDX/R8/R9.
- Kernel PE entry forwards these values without dereferencing boot-info.
- Kernel validates scalar preconditions, installs producer CR3 while retaining the firmware stack, then verifies the active recursive root and metadata mappings before reading their contents.
- The pre-VMM walker checks page-by-page identity backing and effective permissions for boot-info, architecture state, firmware stack, dedicated kernel stack, bootstrap arena, memory map, and framebuffer. It checks framebuffer PCD and verifies the dedicated stack before switching to it.
- v3 structures remain unchanged. The root page's identity mapping is now an explicit v3 transition trust contract. v4 remains validation-only.

Key implementation commits:
- EFI entry envelope: `9b8384ffaaa6400fdd3c673d213ba57b197f52c5`
- Kernel PE forwarding: `a741ca16b2ef6820c77801fcd8aa473541120105`
- Initial verifier/CR3 transition: `f1c1685edc5c51770b72a9feb05c1e0bc9767bf7`
- Recursive alias preflight: `0ea1daba22f112df0052e5b2e1f90d76b5a2faf9`
- Corrected recursive alias order: `e05e6d72c162005b87fbc8236c625bb1a1c1f47b`
- Compiler barriers: `4ba022e813951219c9575e9a31a5c4c9b5ee383f`
- Updated conformance/current-task documentation: `fcd32e1012e5658175f7e0612c07ce2156a00947`, `b0980a9c5c756a3d71815e393a7a1a0273088c59`.

Validation outcome and remaining gates:
- Owner supplied the QEMU/OVMF serial log; `KM:BOOTVMM:PREFLIGHT:COMPLETE` and `KM:BOOTVMM:VERIFIED` were present.
- All subsequent listed kernel/VMM/framebuffer success markers were present, and the owner confirmed all six expected framebuffer pixels.
- `KM:CPU:FAULTTEST:SKIPPED:NOT_ENABLED`: fault-test suite remains unenabled and untested.
- Synthetic pre-VMM page-table hierarchy harness passed all 24 assertions in the owner's corrected Release x64 QEMU/OVMF run on 2026-12-12; `KM:BOOTVMM:TABLETEST:COMPLETE` and `KM:BOOTVMM:VERIFIED` were present.
- Real-hardware transition validation remains outstanding; QEMU success must not be generalized to physical hardware.

The previous five-task review checkpoint is complete. Claude review is not immediately due again unless a serious correctness issue or major architecture decision appears; the normal cadence is every five completed logical implementation tasks.

## Working rules

- Human owner runs local builds/tests and makes final scope/architecture decisions.
- ChatGPT owns implementation unless the human explicitly delegates a bounded task.
- Claude is an independent reviewer by default, not a concurrent source editor.
- Keep coordination docs short.
- Do not assume Git is installed locally. Report unavailable metadata honestly.
- No new branches by default; continue on `main`.


## Current implementation — synthetic pre-VMM page-table hierarchy harness

Implemented on `main` in `Kernel/Boot/KernelEntryV2.cpp`; owner Release x64 build and QEMU/OVMF validation passed on 2026-12-12 (24/24 assertions). The walker now uses a shared translation/validation path with a pluggable read-entry adapter. Production continues to read the live root and recursive aliases; the synthetic adapter reads four isolated 512-entry tables. This does not alter the v3 handoff ABI, CR3 transition, or v4 activation state.

The startup test suite covers valid and nonzero-index hierarchies; non-present entries at PML4/PDPT/PD/PT; large-page rejection at PML4/PDPT/PD; malformed recursive-root self-reference; zero, out-of-range, and unresolvable intermediate table addresses; physical-limit rejection; recursive-slot targets; effective RW/US/NX aggregation; two-page identity backing; and identity-range policy including framebuffer PCD.

Observed markers: `KM:BOOTVMM:TABLETEST:BEFORE`, all 24 named `KM:BOOTVMM:TABLETEST:PASS ...` assertions, `KM:BOOTVMM:TABLETEST:COMPLETE`, and `KM:BOOTVMM:VERIFIED`. The complete downstream QEMU smoke path also passed through `KM:PIXEL:AFTER`. Keep v3 active, preserve fail-closed behavior, and do not enable v4 dispatch or resource reclamation.

Implementation commits: `eeae074910c2270258d124bbb6b4dc889f751b81`, `16f99ca0ee9f57b74807f74cba1c3f09953f2440`, `2c56ebb8409f2efc4781dd2ca7ff20a897b0d470`, `a093014702a38b292531cb60e9ab66c1fdefaafe`, `546106ba01d15bb6c38197a3ab64fde016058dcb`.


## Synthetic harness validation result — 2026-12-12

The first owner run had 23/24 assertions pass; the only failure was a test-fixture NX setup error. The fixture correction cleared NX at all four hierarchy levels (commit `6bc9704a7166115e7c8541396d99eaeb35748553`). The subsequent owner Release x64 QEMU/OVMF run passed all 24 assertions, then `KM:BOOTVMM:VERIFIED`, the full downstream VMM ownership/permission tests, framebuffer checks, and `KM:PIXEL:AFTER`. The optional CPU fault-test suite remains disabled/skipped. Real-hardware validation remains outstanding.


## Current task — active kernel page-table ownership audit

The kernel now runs `VirtualMemoryManager::ValidateActiveKernelOwnedAddressSpace()` immediately after the kernel-owned CR3 switch and before post-switch smoke tests. It checks active CR3/CR4 state, VMM root/index state, root physical and virtual membership in the bootstrap page-table pool, exact recursive self-reference, and a recursive walk proving every present intermediate table page is pool-backed and the mapped leaf count matches the pre-switch validated count. Markers: `KM:VMM:OWNERSHIP:ACTIVEAUDIT:BEFORE` and `KM:VMM:OWNERSHIP:ACTIVEAUDIT:PASS`. Source commits: `be1fb75804fec25d0cf6652748c37440dd5f4935`, `690bb187304b89c4de92f1f826b462b583d26396`, `45ce0fa4fa2d3c25ed9253c0edebaf5f1263ee3e`. Owner Release x64/QEMU validation is pending. This audit does not authorize producer page-table reclamation; v3 remains active and v4 validation-only.


## Producer page-table lifetime audit — 2026-12-12

Source audit only; no code/ABI changes. EFI's separate 128-page `EfiLoaderData` page-table allocation is mapped identity/read-write/NX. Kernel `CloneTable` deep-copies all intermediate tables into the bootstrap pool but preserves leaf mappings, so the old allocation remains identity-mapped in the new hierarchy. After CR3 activation, VMM state references the kernel-owned root/pool and retains no direct pointer to the old allocation. This does not prove that all other consumers are gone.

Active v3 translation classifies `EfiLoaderData` as `RESERVED`; the v4 reclaimable classification remains diagnostic-only. PMM frees only `USABLE` pages. The allocation must remain reserved. Future gates: prove no references remain, remove its active identity mapping, consume a versioned resource descriptor, and add a tested PMM reclaim path. No code/ABI change was made.


## Transactional range-unmap implementation — 2026-12-12

Added the VMM contiguous-range unmap primitive and regression suite on `main`. It validates the entire virtual-to-physical range before changing PTEs, then clears leaves and invalidates each page. It requires the active CR3 and supported four-level paging mode, and protects the kernel page-table pool, current stack page, caller continuation, and recursive slot. Local interrupts are disabled during preflight/commit and restored only if originally enabled.

Expected pre-switch markers: `KM:VMMTEST:RANGEUNMAP:BEFORE`, 16 named assertions, `KM:VMMTEST:RANGEUNMAP:COMPLETE`. Expected post-switch markers: `KM:VMM:OWNERSHIP:POSTSWITCH:RANGEUNMAP:BEFORE` and `KM:VMM:OWNERSHIP:POSTSWITCH:RANGEUNMAP:OK`.

Owner Release x64 build and QEMU/OVMF run pending. No physical frames are freed by the primitive; no PMM policy, v3 ABI, v4 dispatch, or EFI resource reclamation changes. The old 128-page EFI table allocation remains reserved.


## Range-unmap validation update — 2026-12-12

Owner supplied the post-switch QEMU/OVMF markers: all 16 then-existing range-unmap assertions passed and `KM:VMM:OWNERSHIP:POSTSWITCH:RANGEUNMAP:OK` was emitted. The supplied excerpt did not include pre-switch or framebuffer/pixel markers. A follow-up commit (`ec6eb4b70241a52d498395cf2a7536ad4a21eff6`) adds a 17th assertion for rejection of the caller-continuation page; that new test still needs owner Release x64/QEMU validation. No EFI resource release is enabled; the old producer page-table allocation remains reserved.

Continuation-guard test hardening: commit `70275b4f1b7cb8e058f0408970a981a8769f69d1` adds a volatile post-call marker so the compiler cannot turn the test call into a tail call; this keeps the tested return continuation inside the helper's code page. The updated assertion still awaits owner build/runtime validation.


## Owner validation — 2026-12-12

Range-unmap validation is now confirmed by the owner's full Release x64 QEMU/OVMF log: all 16 named assertions passed in both pre-switch and post-switch runs, including the caller-continuation guard. The complete run passed the boot, metadata, synthetic page-table, PMM/VMM, alias, large-page, nonpresent, permission, ownership, framebuffer and pixel checks. Optional CPU fault tests remain explicitly disabled/skipped. Corrected prior note: this suite contains 16 assertions, not 17. Real-hardware validation remains outstanding; no EFI producer resource reclamation has been enabled.


## UnmapRange continuation hardening — 2026-12-12

Added an explicit guard against unmapping a page containing a continuation inside `UnmapRange` itself, using a no-inline helper; the caller continuation guard remains. Commit: `07a66fc4e0a0a647eacb15201513727f25048704`. The latest owner QEMU/OVMF log validates the prior revision, not this follow-up. Request a fresh Release x64 build/QEMU run before treating this guard as validated. The 128-page EFI producer allocation remains mapped/reserved; no reclamation path is enabled.


## Multi-page transactional unmap test — 2026-12-12

Added successful two-page range-unmap coverage with contiguous backing verified at runtime, temporary RW/NX aliases, all-or-nothing unmap, translation-removal checks, and double-remove rejection. Backing kernel-image pages are retained. Commits: `7a4cf98a49f267900c5266325c27754f900b0ded`, `da438ff80575e3f26b3c2c5c7292023f2473a66b`. Await owner Release x64 build/QEMU validation. The previous QEMU pass does not validate these new assertions.


## Owner validation — UnmapRange internal-continuation guard

The owner reported the follow-up build working with all six framebuffer pixels rendered. This confirms the build containing commit `07a66fc4e0a0a647eacb15201513727f25048704` reaches the visible kernel output under the owner's test. The preceding complete serial log already showed the caller-continuation assertion passing; the owner did not provide a new complete serial log for the internal-continuation guard specifically. Record the build/pixel smoke as passed, but do not claim a full new assertion-by-assertion serial validation.

## Current validation pending — two-page UnmapRange transaction

The successful two-page transaction regression was added after that owner smoke report. It still requires a fresh Release x64 build and QEMU/OVMF run. Expected total named range-unmap assertions: 23 in each pre-switch and post-switch run.


## Owner validation — multi-page transactional unmap — 2026-12-12

The owner's complete Release x64 QEMU/OVMF log confirms all 23 named range-unmap assertions in both pre-switch and post-switch runs, including successful two-page mapping, contiguous backing verification, one-call removal, both translations disappearing, and double-remove rejection. The active kernel-owned address-space audit and downstream VMM suites passed; the run ended with KM:FB:OK and KM:PIXEL:AFTER. Optional CPU fault tests remain skipped because they are not enabled. Real-hardware validation remains outstanding.

## Current validation pending — cross-page-table-boundary UnmapRange transaction

Commit d0e8b97db0c1cf6c8e9f539d1248eb6ec0ad7280 adds seven assertions for a two-page transaction straddling a 2 MiB page-table boundary. The first alias is the last PTE in one PT and the second alias is the first PTE in the next PT. Expected total: 30 named range-unmap assertions in each pre-switch and post-switch run. Await owner Release x64 build and QEMU/OVMF serial log. No frames are freed by this test, and the EFI producer page-table allocation remains reserved.


## Owner validation — cross-page-table-boundary transactional unmap — 2026-12-12

The owner supplied a complete Release x64 QEMU/OVMF log. All 30 named range-unmap assertions passed in both pre-switch and post-switch runs, including the successful two-page transaction across a 2 MiB page-table boundary. The run continued through active ownership audit, all downstream VMM suites, framebuffer checks, and `KM:PIXEL:AFTER`. Optional CPU fault tests remain skipped (`NOT_ENABLED`); real-hardware validation remains outstanding. The EFI producer page-table allocation remains reserved.

## Current task — cross-page-table-boundary UnmapRange failure atomicity

Commit `b94f2aa5f57a29a95d5c71b907f933a08ce5a0fd` adds seven assertions for a rejected two-page transaction whose first page is mapped at the final PTE of one page table and whose second page is absent in the next table. It verifies the missing page is detected, the transaction is rejected, the first mapping remains intact, the hole remains absent, and cleanup succeeds. Expected total: 37 named range-unmap assertions in each pre-switch and post-switch run. Owner Release x64 build and QEMU/OVMF validation are pending. No physical frames are freed.

## Current validation pending — range-unmap physical-mismatch atomicity

Added seven regression assertions for a two-page range crossing a 2 MiB page-table boundary where both virtual pages are mapped but the second maps the wrong physical frame (an alias of the first). The test expects rejection with both mappings preserved, followed by independent alias cleanup. Expected range-unmap suite total: 44 assertions per pre-switch and post-switch run. Implementation is on `main`; owner Release x64 build and QEMU/OVMF validation are pending. v3 remains active, v4 validation-only, and the EFI producer page-table allocation remains reserved.


## Owner validation — range-unmap physical-mismatch atomicity — 2026-12-12

The owner's latest Release x64 QEMU/OVMF log confirms the 44-assertion range-unmap suite passed in both the pre-switch and post-switch runs. This includes the 2 MiB page-table-boundary case where both virtual pages are mapped but the second resolves to the wrong physical frame: the transaction is rejected, both original mappings remain intact, and each alias is independently cleaned up. The run also passed the active kernel-owned address-space audit, downstream VMM suites, framebuffer checks, and ended at `KM:PIXEL:AFTER`. EFI descriptor and v4 translator preflights, kernel BOOTPREFLIGHT (40), BOOTV4 preflight (40), synthetic BOOTVMM table tests (24), and PMM preflight all completed. Optional CPU fault tests remain skipped (`NOT_ENABLED`); real-hardware validation remains outstanding. The second-architect review of `UnmapRange` is approved. No v3 ABI change, v4 activation, or EFI resource reclamation was made.

## Next Phase 1 focus

With transactional unmapping validated, continue the ownership work at the producer/kernel boundary. First inspect the EFI map-growth and producer-page-table teardown paths for exact allocation identity, mapping lifetime, and rollback behavior. Do not call `UnmapRange` to reclaim producer page tables until the kernel can consume a versioned resource descriptor and independently prove all references are gone. Keep protocol v3 active and v4 validation-only.


## EFI allocation-lifetime task — release consumed PE staging buffer — 2026-12-12

Source audit confirmed that after `PrepareWinOSX64Handoff` returns successfully, the raw PE staging allocation is no longer read: the kernel image sections have been copied/zero-filled, relocation has completed, and the producer page-table mappings and handoff state have been prepared. The loader now computes the exact page count with `CalculateLoaderPageCount`, calls `FreePages` on the original `KernelRaw` allocation, and halts on failure before constructing the resource inventory or acquiring the final memory map. The pointer is then nulled. The resource inventory no longer describes the staging allocation; it now contains 11 tracked descriptors rather than 12. Both initial construction and memory-map-growth rebuild use the revised signature.

This reduces a live producer allocation and ensures the final EFI memory map reflects those pages as available according to firmware's updated map. It does not change protocol v3, enable v4 dispatch, or reclaim the separate 128-page producer page-table allocation. Static source cross-check confirms no `KernelRaw` or section-table use after the free and no stale staging arguments in either resource-map construction call. **Owner Release x64 build and QEMU/OVMF validation are pending.** Expected new diagnostic marker: `Released consumed kernel PE staging allocation (... pages).` Existing v3/v4 behavior otherwise remains unchanged.


### Owner validation result — PE staging allocation release — 2026-12-12

Owner supplied a Release x64 QEMU/OVMF serial log after the staging-release change. The new marker reports `Released consumed kernel PE staging allocation (28 pages).` The producer then reports 11 validated boot-resource descriptors with protocol v3 still active. Kernel boot completed; BOOTPREFLIGHT 40/40, BOOTV4 metadata preflight 40/40, BOOTVMM address preflight 13/13, synthetic page-table suite 24/24, framebuffer preflight 14/14, PMM preflight 27/27, range-unmap 44/44, and all downstream VMM suites passed. Active kernel-owned address-space audit passed, framebuffer passed, and final pixel marker `KM:PIXEL:AFTER` was reached. Optional CPU fault test remains explicitly skipped because it is not enabled. This validates the staging release in QEMU/OVMF; real hardware remains untested.


## EFI memory-map initial capacity overflow guard — 2026-12-12

A follow-up source audit found that the initial memory-map allocation added its 4096-byte safety margin with unchecked `MMapSize += MMapSafetyBuffer`, while the later growth path already guarded addition overflow. Added `CalculateMemoryMapBufferCapacity`, which rejects zero required size, zero safety margin, null output, and `RequiredSize + SafetyBuffer` overflow before writing the result. Added four EFI preflight cases: normal capacity calculation, zero required size, addition overflow, and null output. The initial allocation now uses the helper and halts on invalid/overflowing capacity before calling `AllocatePool`. The growth path's existing checked arithmetic remains unchanged. No ABI, ownership, v3/v4 activation, or resource-release policy changes. **Release x64 build and QEMU/OVMF validation pending.**

### Owner validation result — EFI memory-map initial capacity overflow guard — 2026-12-12

Owner supplied a complete Release x64 QEMU/OVMF serial log. All four new EFI memory-map capacity cases passed: valid capacity, zero required size, addition overflow, and null output; the suite emitted `EFI memory-map capacity preflight: COMPLETE`. EFI descriptor validation and the v4 translator preflight also completed. The loader released the consumed 28-page PE staging allocation and validated 11 boot-resource descriptors with protocol v3 still active. Kernel BOOTPREFLIGHT (40), BOOTV4 metadata preflight (40), BOOTVMM address preflight (13), synthetic page-table tests (24), framebuffer preflight (14), PMM preflight (27), and range-unmap (44) all completed; pre- and post-switch VMM suites and the active kernel-owned address-space audit passed. The run ended with `KM:FB:OK` and `KM:PIXEL:AFTER`. Optional CPU fault tests remain skipped (`NOT_ENABLED`). This confirms QEMU/OVMF validation; real-hardware validation remains outstanding. No v3 ABI change, v4 activation, or EFI producer page-table reclamation was made.

## EFI bootstrap-arena memory-map extent validation — 2026-12-12

The bootstrap-arena sizing pass previously skipped zero-page EFI descriptors and performed its own partial extent arithmetic, while the later v3 translator rejected zero-page, unaligned, overflowing, and beyond-CPU-limit descriptors. Added `CalculateEfiMemoryMapHighestAddress` to validate every descriptor through the shared `ValidateEfiMemoryMapDescriptor` before deriving the highest physical end. The helper rejects null/empty maps, invalid descriptor stride, zero-page descriptors, unaligned bases, arithmetic overflow, and ranges beyond the detected CPU physical-address limit. It deliberately does not impose descriptor ordering or overlap policy; those are separate translation semantics. `AllocateWinOSBootstrapArena` now uses this helper before calculating bitmap and page-table-pool sizes, so malformed maps fail before the arena allocation. Added eight startup preflight cases: valid map/highest end, zero pages, unaligned base, overflowing range, beyond-physical-limit, short descriptor stride, empty map, and null output. **Owner Release x64 build and QEMU/OVMF validation pending.** No ABI, active v3 translation policy, v4 activation, or resource reclamation changes.


### Owner validation result — EFI bootstrap-arena memory-map extent validation — 2026-12-12

Owner supplied a complete Release x64 QEMU/OVMF serial log. All eight new EFI memory-map extent cases passed: valid map, zero pages, unaligned base, overflowing range, beyond-physical-limit, short descriptor stride, empty map, and null output; the suite emitted `EFI map extent preflight: COMPLETE`. The four initial memory-map capacity checks and five descriptor checks also passed. EFI v4 translator preflight completed. The loader released the consumed 28-page PE staging allocation and validated 11 boot-resource descriptors with protocol v3 still active. Kernel BOOTPREFLIGHT (40), BOOTV4 metadata preflight (40), BOOTVMM address preflight (13), synthetic page-table tests (24), framebuffer preflight (14), PMM preflight (27), and range-unmap (44) completed; pre- and post-switch VMM suites and the active kernel-owned address-space audit passed. The run ended with `KM:FB:OK` and `KM:PIXEL:AFTER`. Optional CPU fault tests remain skipped (`NOT_ENABLED`). This confirms QEMU/OVMF validation; real-hardware validation remains outstanding. No v3 ABI change, v4 activation, or EFI producer page-table reclamation was made.


## EFI memory-map growth replacement-order hardening — 2026-12-12

A source audit found that the growth path allocated the replacement memory-region array, removed and freed the old array, and only then installed and verified the replacement mapping. The loader halted on mapping failure, so it did not continue with inconsistent metadata, but the old valid backing had already been destroyed. Reordered the transaction: allocate the replacement, map and verify its full RW/NX identity range while the old array remains mapped and allocated, then unmap and free the old array. The old memory-map scratch pool is still freed only after replacement mapping succeeds; pointers/capacities are published and the resource inventory rebuilt afterward. Updated `docs/architecture/EFI-BOOT-PRODUCER-INVENTORY.md` to match. Implementation commit: `d7f9caeecb57e54510d38efe6a72da0a3053eabd`; architecture documentation commit: `9f4593c53879b51093fd1aa238821895ca185225`.

**Owner Release x64 build and QEMU/OVMF growth-path validation pending.** Use the growth-test build switch `WinOSEfiForceMemoryMapGrowth=true` to exercise the branch, confirm `TEST: EFI memory-map growth cycle completed.`, and verify the normal kernel preflight/VMM/ownership/framebuffer path reaches `KM:PIXEL:AFTER`. This is ordering hardening only; no v3 ABI, v4 activation, PMM policy, or producer-page-table reclamation change.


## EFI memory-map growth build shortcut — 2026-12-12

Added root-level `Build-EFI-Growth-Test.cmd` (commit `fdb7c4b29224b0e99b600b73fab3bbd3cdae36c3`). Double-clicking it locates MSBuild through Visual Studio's `vswhere` (with a PATH fallback) and builds `WinOS.sln` using Release|x64 with `WinOSEfiForceMemoryMapGrowth=true`. The existing EFI post-build step copies the resulting loader into `Build\\VirtualDrive\\EFI\\BOOT\\BOOTX64.EFI`. The script reports build failure and pauses so the result remains visible. It does not launch QEMU; the owner must then run the normal QEMU/OVMF workflow and check for `TEST: EFI memory-map growth cycle completed.`. Script execution has not been tested in the owner's local environment.


### Growth-test shortcut correction — 2026-12-12

The first shortcut revision built the entire solution, which unnecessarily compiled the kernel and editor for an EFI-only growth-path test. The owner reported that run failed before linking: the local checkout could not resolve the configured VisualUefi EDK-II forced include, and the kernel compile also reported SDK/boot-header include failures. The shortcut has been narrowed to build only `EFI/WinOS-EFI.vcxproj` in Release|x64 with `WinOSEfiForceMemoryMapGrowth=true`; it deliberately reuses the already-built kernel image. It now checks for the exact EDK-II forced-include file expected by `WinOS.props` (`..\\EDK-II\\BaseLib\\vshacks.h`) and reports a clear setup error before invoking MSBuild if absent. Commit: `82731d1b5464cd81b7477b83695886fc6d078252`.

The owner must rerun the updated shortcut. The reported EDK-II path issue is a local dependency-layout problem and has not been resolved or validated by this change. Kernel include diagnostics from the full-solution build are avoided because the kernel project is no longer part of this focused EFI test build; they remain a separate issue if a full solution build is attempted.

## Shared Visual Studio Debug Flags — 2026-12-12

Added a single shared **WinOS Debug Flags** property page, imported by both EFI and Kernel projects only for Debug configurations. Release does not import the debug property sheet or consume its switches.

Current options:
- **Startup Tests → Run startup preflight test suites** (default off): enables the synthetic EFI and kernel startup test suites. EFI descriptor/map preflights, kernel transition/VMM synthetic tests, framebuffer descriptor tests, PMM/VMM regression suites, and post-switch smoke suites are now opt-in.
- **EFI → Force EFI memory-map growth** (default off): enables the existing one-shot EFI growth-path injection.

Mandatory production boot validation remains active regardless of these options: transition scalar and handoff mapping checks, framebuffer validation, PMM/VMM initialization, memory-region permission audit, kernel-owned address-space validation, and active-root ownership audit. Do not gate these safety/ownership checks behind Debug flags.

Build-system changes:
- Added WinOS.DebugFlags.props and WinOS.DebugFlags.xml.
- Added an EFI Debug|x64 project configuration and mapped solution Debug|x64 to it (previously EFI Debug mapped to Release).
- Kernel Debug now emits the .bin kernel artifact and copies it into the virtual drive.
- Updated Build-EFI-Growth-Test.cmd to use the shared Debug property.
- Release project configuration remains separate and does not define the debug test macros.

Commits include: 93fcc963f79892c8697beedce53fdb1cfb49fbad, fe6588cfcfbcf03dd548d01fd3550ad133df09fe, 4c741f8827bfe03551ed679e7384c50478ca097e, dfcd6a2f4e8bc839f37c538eb29a9451704bf4b0, 6f0c9c748d66f2dba67ae3b4ba7734a5218e614e, 01a9e6c5b4297f59a4422bc493e4e496efcf5609, 718f1a0cf08a764cf04b9040a2e4b1376ad226d4, aecee680d560b6c8db0fc2599df65ea3faa3e055, cfb9a01b59fa9e4f4c1136be256ab849381b0a03.

**Validation pending:** Visual Studio must reload the solution to discover the custom property page. Confirm the checkboxes appear in both EFI and Kernel Project Properties under Debug, then build Debug x64 with both options off and on as appropriate. Release x64 must build with neither test macro defined and must not run the optional preflight suites. No local VS/MSBuild build has been performed here. The existing EDK-II dependency path issue remains unresolved.

## Pre-VMM resource-map backing verifier — 2026-12-12

Commit `66594be3975b632a303a276591279c143fb92d28` adds a pre-VMM helper that validates the complete v4 resource descriptor array span through the existing page-table walker before any descriptor is read. The helper requires a bounded count (1–64), exact descriptor stride, overflow-safe byte sizing, identity backing, writable supervisor mappings, and NX. Synthetic hierarchy tests cover a valid page-boundary-crossing descriptor, second-page identity mismatch, missing second page, count overflow, and invalid stride.

This is helper/test infrastructure only. It is not wired into the v4 metadata validator or production dispatch, and it does not establish a complete safe v4 consumer. The next integration design must validate boot-info backing before reading v4 fields, then validate memory-map backing before coverage iteration, then resource-array backing before descriptor iteration. The active v3 path remains unchanged; v4 stays validation-only; no resource reclamation or PMM policy changes are permitted. Retain the 128-page producer page-table allocation.

Owner Debug x64 startup-preflight build/QEMU validation and Release x64 build are pending. No local build or QEMU execution has been performed by the assistant.

## Pre-VMM boot-info and memory-map backing — 2026-12-12

Commit `2143f9ce73436f2adbe8ed7a87b2c1ffefdd8e42` adds reusable pre-VMM backing checks for the boot-info object and memory-map array. The live v3 handoff verifies the complete boot-info range before reading its header, then validates the memory-map count/stride and proves the complete strided array is identity-backed, writable, supervisor-only, and NX before downstream consumption.

Ten synthetic assertions cover page-boundary crossings, second-page identity mismatches, missing second pages, short boot-info size, memory-map count overflow, invalid stride, and empty arrays. These tests share the same pre-VMM walker as production.

The helpers are not wired into the v4 metadata validator or any v4 dispatch path. v3 remains active, v4 validation-only, no resource reclamation/PMM changes, and the 128-page producer page-table allocation remains reserved.

**Owner validation pending:** Debug x64 startup-preflight build and QEMU/OVMF run, plus Release x64 build. No local build or runtime validation has been performed by the assistant.

## Boot-info and memory-map backing validation — 2026-12-12

Owner-provided Debug x64 QEMU/OVMF log confirms all ten new backing assertions pass. The complete boot/VMM regression path continues through `KM:PIXEL:AFTER` and `KM:CPU:FAULTTEST:COMPLETE`. Owner confirms Release x64 build succeeds and displays all six pixels. This validates the current change in Debug/QEMU and Release build configurations; physical hardware remains a Phase 1 closeout activity.

**Release validation cadence:** run a Release x64 build approximately every five substantive implementation tasks, and earlier whenever a change touches build configuration, ABI, linker behavior, or Release-specific code. Continue Debug/QEMU testing for runtime-affecting changes. Documentation-only edits do not count toward the five-task interval.


## Boot handoff allocation separation — 2026-12-12

Commits `f11f7ae5f54cd0fad5298f6e8eba8595b7179936` and `d928dc4e9bb20bd2d0a33afe24bc42cc164a1921` add and correct the live pre-VMM range-separation check. The verifier now rejects zero-sized, overflowing, or pairwise-overlapping ranges for boot-info, architecture state, memory map, bootstrap arena, firmware stack, dedicated kernel stack, and framebuffer. Adjacent ranges are valid. Existing per-object identity backing and permission proofs remain in place; framebuffer remains a separately-policy-checked MMIO range.

Five synthetic preflight cases cover adjacency, partial overlap, containment, zero size, and overflow. v3 remains active; v4 validation-only; no ABI or reclamation changes.

**Owner validation pending:** Debug x64 build and QEMU/OVMF. Require `KM:BOOTRANGE:PREFLIGHT:COMPLETE` and the full downstream boot path. No assistant build or runtime execution has occurred.

## Shared bootstrap-memory layout contract — 2026-12-12

A source audit found that the early handoff verifier, PMM, and VMM independently validated overlapping parts of `WINOS_BOOTSTRAP_MEMORY`, with small differences. Added `Kernel/Memory/BootstrapMemoryLayout.h` as a shared structural validator. It checks arena physical/virtual extent arithmetic, canonical virtual range, physical-address limit, bitmap offset and rounded backing size, page-table-pool offset/size, bitmap/pool non-overlap, and derives the validated physical/virtual subranges. It separately exposes a root-in-pool predicate.

The pre-VMM handoff verifier, PMM, and VMM now consume this shared layout result. Their separate responsibilities remain: pre-VMM proves the whole arena identity mapping and root placement; PMM proves bitmap backing is continuously covered by reserved/non-USABLE memory-map regions; VMM validates page-table address-mask constraints and recursive-root semantics. This is structural contract unification, not a replacement for mapping or memory-map coverage proof.

Added `RunBootstrapMemoryLayoutTests` with valid layout, unaligned bitmap offset, bitmap/pool overlap, pool outside arena, physical-limit overflow, bitmap rounding overflow, noncanonical range, and root-outside-pool cases. The suite is enabled only with the existing Debug startup-preflight option.

Implementation commits:
- `c03a920c08d653609a21c4af80e6277d1d6c1781` — shared layout contract
- `2798718046088395db4d5c8b1b7aea042ba5a978` — PMM uses shared contract
- `425c703fc5800a282c2105d03ba95e8270bb1a4e` — VMM uses shared contract
- `ee39f13331525503dd6c6abf5c70e07ac4957d62` — pre-VMM verifier uses shared contract
- `7dc14eb3f4284a9909202e465b8d34c748d75467` — synthetic layout preflight suite

**Owner validation pending:** Debug x64 startup-preflight build and QEMU/OVMF run, then Release x64 build if this is the fifth substantive implementation task or an earlier build concern emerges. No source build or runtime execution has been performed by the assistant. v3 remains active, v4 validation-only, no PMM reclamation policy changes, and the producer page-table allocation remains reserved.


## Current task — page-granular boot handoff backing separation

Implemented on `main` in commit `a726df31429a8dda2e20884c1b4dbb3567cfc17a`. The handoff alias check now compares page-rounded inclusive backing extents rather than only logical byte ranges. This rejects disjoint metadata objects sharing a page, catches aliases across a page boundary, accepts page-boundary adjacency, and uses overflow-safe inclusive-end arithmetic. The same seven live handoff ranges are checked; no arena-containment assumption was added. The v3 structure layout is unchanged; v3 remains active and v4 validation-only.

New synthetic cases are wired into the existing Debug startup preflight. Owner Debug x64 build and QEMU/OVMF validation are pending. No assistant build/runtime execution. After validation, obtain Claude review if findings warrant it; next Release checkpoint is due after this implementation cycle.


## Compatibility audit — producer-neutral contract cleanup — 2026-12-12

The source audit found no active EFI service or EFI descriptor dependency in the inspected kernel entry, PMM, VMM, stack-transition, or graphics source paths. The kernel project remains isolated from the EDK-II property sheet. The x86-64 kernel still requires a PE-capable producer using the Microsoft x64 entry ABI and the private RCX/RDX/R8/R9 handoff envelope; this is a deliberate loader contract, not a dependency on EFI.

Clarified the producer-conformance guide and shared protocol comments:
- Generic producer transition-stack terminology replaces EFI/firmware-specific wording in kernel-facing comments.
- The PE relocation note now refers to any PE-capable producer.
- The conformance guide distinguishes current EFI adapter memory-type translations from protocol requirements.
- It explicitly preserves conservative PMM behavior: only `WINOS_MEMORY_USABLE` is allocatable; bootloader-reclaimable, ACPI-reclaimable, unknown, and uncovered ranges are not automatically reclaimed or allocated.
- `KernelStackBase` is documented as a virtual address.
- No second producer implementation or test is claimed.

Commits: `f19b3a6`, `a73e093`, `dbe035f`, `4774c03`, `8d18fe3`, `f3070e3`.

This was documentation/comment cleanup only. No protocol structure layout, runtime behavior, v3 dispatch, v4 validation-only status, PMM reclamation, or producer allocation behavior changed. No new build/runtime validation was performed. The owner previously confirmed Release x64 QEMU/OVMF smoke success after the page-granular handoff change; physical-machine validation remains outstanding.


## Independent producer conformance seam — design plan — 2026-12-12

Accepted Claude's revised compatibility review as APPROVED; no confirmed defects. Arena containment is retained only as a possible future v4 normative-spec recommendation. Framebuffer flag extensibility remains a future design consideration; the current required flags and validation are unchanged.

Source audit of current EFI/main.c confirms AllocateLoaderPages uses EfiLoaderData for boot-info, memory-region storage, architecture state, and resource inventory. TranslateEfiMemoryType maps EfiConventionalMemory to WINOS_MEMORY_USABLE, boot-services code/data to WINOS_MEMORY_BOOTLOADER_RECLAIMABLE, and all other types—including EfiLoaderData—to WINOS_MEMORY_RESERVED. Thus the current live metadata allocations are not PMM-allocatable. The final memory-map query occurs after those allocations.

Added docs/architecture/BOOT-PRODUCER-CONFORMANCE-TEST-SEAM.md, a design-only plan for a Debug-only synthetic producer fixture using injected page-table and bounded metadata readers. The intended positive fixture deliberately keeps metadata outside the bootstrap arena while proving identity backing, permissions, and page isolation. Negative mutations cover backing, permissions, recursive mapping, range separation, memory-map policy, stack, arena, and framebuffer. The document explicitly says this is not a real independent producer and cannot by itself close Phase 1.

Plan commit: ae4408653131451fb70a01ffadb25a6ffa103758. No source/runtime changes and no build required. Next: review the factoring design before modifying the live verifier. Physical-machine validation and a real independent-producer boot remain separate Phase 1 acceptance items.


## Synthetic producer fixture review — reader seam refinement — 2026-12-12

Claude's APPROVE WITH CONDITIONS is accepted as a design review, not yet implementation approval. The requested factoring is directionally correct, but the existing PRE_VMM_PAGE_TABLE_READER abstracts only page-table-entry reads. The live PreVmmVerifyBootHandoff still directly reads the recursive root entry, boot-info fields, and architecture-state fields. Thus a page-table reader alone cannot support safe synthetic addresses.

The test seam plan now requires separate page-table-entry and metadata readers. The shared core must take an address rather than dereference a native boot-info pointer; the recursive root entry is read through the injected page-table reader; metadata objects are copied into local snapshots only after complete backing/permission proof. The production wrapper retains active-CR3 equality validation and supplies live readers.

The proposed global volatile read counter is not adopted. Page-table reads are expected, and failure paths after the boot-info snapshot should not be expected to have zero total reads. Debug fixture context should track per-object metadata reads and assert the relevant object was not consumed before its backing proof.

Plan update commit: c005b0144c01bc551128ce0b7f1ba85c8f80dfb2. No source edits, build, or runtime validation. Await targeted second-architect approval of the corrected seam before implementation.


## Synthetic producer fixture — dual-reader factoring implemented

Claude approved the revised two-reader seam. Source commits `2cd08a86ff4c57d64f56707b6d53ed06b1f353ab` and `e89a7da578848e3cd1fcd02b601f457baa3bf739` factor the live pre-VMM handoff verifier into a shared core using injected page-table and metadata readers. The live wrapper retains active-CR3 equality validation. Boot-info and architecture-state snapshots are copied only after backing/permission validation; memory-map backing is fully checked before later consumers. The transition-stack probe address is injected to support deterministic synthetic stack validation.

This is source-only and has not been built or run. The Debug-only fixture, bounded synthetic metadata reader, and per-object read-order assertions remain outstanding. v3 remains active, v4 validation-only, and no reclamation behavior changed. Next: implement the fixture, then obtain owner Debug x64/QEMU/OVMF validation.


## Open issue before synthetic fixture implementation

A source audit found a mismatch in the fixture plan: the shared pre-VMM verifier proves memory-map backing but does not read map entries. `PhysicalMemoryManager::Initialize` validates structure and uses `WINOS_MEMORY_USABLE` entries for allocation, but does not cross-check every still-live producer allocation against those entries. The planned negative test for live image/stack/page-table/metadata/arena pages classified USABLE is therefore not currently enforceable by the verifier or PMM. The v3 boot-info also does not provide a general kernel-image extent, so the exact checkable ownership set is undefined. This is documented in `BOOT-PRODUCER-CONFORMANCE-TEST-SEAM.md` (commit `06de0f3432620344392183c283f245952e517c3e`).

Do not implement a partial range check. Obtain a focused architecture decision: either define and implement a bounded post-backing memory-map ownership validator with exact live extents, or revise the fixture so this remains an explicit producer conformance obligation outside the v3 kernel verifier. The dual-reader factoring is source-only and still awaits owner Debug/QEMU validation; fixture implementation is paused at this design boundary.


## Current implementation checkpoint — synthetic boot producer conformance fixture

Second architect approved the architecture with conditions: live-allocation `WINOS_MEMORY_USABLE` classification is a producer obligation tested by a fixture-only oracle, not a generic v3 kernel-verifier rejection. No PE parsing, v3 ABI change, v4 consumption, or reclamation.

A Debug-only synthetic producer fixture is implemented in `Kernel/Boot/KernelEntryV2.cpp` behind `WINOS_DEBUG_RUN_STARTUP_PREFLIGHT_TESTS`. It drives the same `PreVmmVerifyBootHandoffWithReaders` core through injected page-table and bounded metadata readers. It covers proof-before-read ordering with per-object counters, root identity/recursive mapping, page-level range separation, stack/arena/framebuffer policy, memory-map backing/count/stride, and a separate producer classification oracle. Twenty named assertions are emitted under `KM:BOOTPRODUCER:FIXTURE:*`.

Implementation commits: `e20cfb4967e26a95e2fb4d32df4c2746643c7606`, `d59eebd0ab21e4a98063d7a956270500842d45d4`, `b2a322523d5ed2a72d8443fc2dc7c1f33d903fa1`, `3fcba70447c7effa47df486ebf62ab9176378744`, `c006b9f48f41c46f7ff5b1d055497367817fa208`. Source is not yet build-validated. Owner Debug x64/QEMU is next, followed by Release x64/QEMU to verify the fixture is absent. Second-architect implementation review and a real independent producer boot remain outstanding.


## Synthetic boot producer fixture — owner validation complete — 2026-12-13

The corrected Debug-only `SyntheticBootProducerFixture` has completed its validation cycle.

- Second-architect verdict: **APPROVED** for the corrected effective-NX assertion and fixture implementation.
- Debug x64/QEMU: all 20 named fixture assertions passed, including proof-before-read checks, memory-map backing cases, page-granular alias rejection, stack/arena/framebuffer policy, and the fixture-only producer memory-classification oracle.
- Debug full boot: existing preflight suites, PMM/VMM tests, active kernel-owned address-space audit, memory-permission checks, framebuffer, six-pixel output, and CPU fault tests passed.
- Release x64/QEMU: successful boot and all six expected framebuffer pixels confirmed.

The fixture remains Debug-only. Its producer-classification oracle is explicitly a fixture-side conformance check, not a generic v3 kernel rejection. No v3 ABI change, v4 activation, or reclamation was introduced.

**Next:** design a genuinely independent x86-64 producer for the existing v3 contract. The synthetic fixture is not an independent loader and does not close cross-producer compatibility. Keep the current EFI producer as the known-good baseline. Require a separate producer implementation, QEMU/OVMF boot, established kernel markers, and six-pixel output. Physical-machine validation remains outstanding for Phase 1 closeout.


## Independent producer design proposal — awaiting review — 2026-12-13

The synthetic fixture task is closed: second-architect APPROVED; owner Debug x64/QEMU passed all 20 fixture assertions and the full Debug boot path; owner Release x64/QEMU succeeded with all six framebuffer pixels.

Added `docs/architecture/INDEPENDENT-BOOT-PRODUCER-DESIGN.md` proposing a separate standalone UEFI application as the second producer. It will independently implement PE loading/relocation, allocations and memory classification, x86-64 page tables, framebuffer setup, v3 metadata, ExitBootServices sequencing, and the exact existing entry envelope. Only the public v3 protocol definitions and standard UEFI/EDK-II interfaces may be shared. Existing producer implementation files/helpers are prohibited dependencies. The alternate binary must use a separate package path and must not replace the current default EFI boot path.

This is a design proposal only. No alternate producer source/project has been created. Await Claude's architecture review before implementation. The target proves a second UEFI producer implementation, not non-UEFI loader support or universal firmware compatibility. Physical-machine validation remains outstanding.


## Independent producer design — conditional review and amendment — 2026-12-13

Claude reviewed the initial standalone UEFI producer proposal and returned **APPROVE WITH CONDITIONS**. The concept was accepted, but implementation was explicitly not authorized until C-01…C-11 were addressed.

The revised design is committed as `docs/architecture/INDEPENDENT-BOOT-PRODUCER-DESIGN.md` in commit `c0ff3168695d49afab03f39339e1550569324e4e`. Major amendments:
- Independently allocated transition stack, switched to before final map acquisition; no cloned firmware-stack-window discovery.
- Full CPU, paging, parent/leaf permission, root/pool, table-store, bitmap, and page-granular range requirements.
- Final-map-only WinOS translation, explicit EFI descriptor validation and memory-type table, live-allocation carve-out, and strict ExitBootServices retry window.
- PE header/section/relocation validation, forced relocation and malformed-image tests, exact PE entry point and Microsoft x64 call ABI.
- Complete v3 header/framebuffer requirements.
- Isolated output paths and disposable OVMF variable stores; no BootOrder mutation; default EFI artifact hash and kernel SHA-256 gates.
- Strong acceptance requiring forced map growth and EFI_INVALID_PARAMETER retry, named kernel markers, Debug/Release runs, screendump/readback pixel proof, and source-clone audit.

**No alternate producer code has been created.** Await focused second-architect re-review of the amended design. Physical-machine validation remains a separate Phase 1 closeout gate.

## Independent producer design — second focused re-review pending — 2026-12-13

The focused review confirmed C-01…C-11 but returned **APPROVE WITH CONDITIONS** for B-New-1 (UEFI ABI after owned-stack switch), A-1 (concrete stack sizing), and A-2 (table-store capacity policy). The design amendment is committed as `5f56a25e0aa5bca9c850e29c048deffc5d4bdeed`.

The revised specification now requires Microsoft x64 call-site alignment (`RSP % 16 == 0` before CALL; callee entry is `RSP % 16 == 8` after the return-address push), 32-byte shadow space, nonvolatile preservation, trampoline/unwind documentation, and an isolated UEFI Shell test of `AllocatePages`/`GetMemoryMap` from the owned stack. The usable transition-stack minimum is 256 KiB, with compiler/call-path analysis required to prove a maximum of 128 KiB and a 100% margin; increase capacity if needed. Page-table capacity is derived from distinct paging-structure pages in the mapping plan plus at least 25% reserve (minimum four pages), with overflow checks and fail-closed exhaustion. Recursive index 509 must agree in the PML4 entry, architecture-state field, and R9.

These are design requirements, not completed implementation evidence. **Await Claude's focused re-review before implementation.** No alternate producer source/project exists yet. Keep the current EFI producer/default path unchanged, v3 active, v4 validation-only, and PMM reclamation disabled. Physical-machine validation remains outstanding for Phase 1.


## Latest independent-producer milestone — CPU preparation source added

The PE inspection/loading subsystem and its owner-run 40/40 validation remain approved/passing. The next §5.1 CPU preparation module is now present under `EFI-Alt/CpuState.h/.c`, with a separate synthetic validation harness under `Tests/CPUStateValidation/`.

The CPU validator is read-only: it checks CPUID physical-address width and NX support, CR0.PG/WP, CR4.LA57/PCIDE/PKE/CET/PKS, and EFER.LMA/NXE. It does not attempt to repair unsupported firmware CPU state. Debug/Release owner build and test results are pending. This is source implementation only; it is not yet integrated into an alternate EFI application.

The existing EFI producer, kernel source, v3 ABI, and v4 validation-only status remain unchanged.


## CPU-state validator review status

Claude second-architect review: **APPROVE**, no blockers. §5.1 implementation meets the specified CPUID, NX, CR0/CR4/EFER, read-only, and isolation requirements.

Owner-run Debug/Release test harness execution remains pending; source review approval is not equivalent to build/runtime validation. Next: define the §5.2 independent page-table builder contract and derived table-capacity interfaces before implementation.
