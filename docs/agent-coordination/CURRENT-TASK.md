# Current Task — Independent x86-64 UEFI Producer

**Repository:** `amalangelo9137/WinOS-Base`
**Branch:** `main`
**Phase:** Hydrogen Phase 1 — Boot Architecture
**Status (2026-12-21): PHASE 1 COMPLETE.** The independent EFI-Alt producer has completed 11F-3M-2 framebuffer handoff integration and 11F-3M-3 one-way kernel entry. Owner-reported Debug and Release builds and QEMU/OVMF validation passed, including framebuffer readback, memory-map growth, stale-key retry, PE relocation, and kernel handoff through PMM/VMM and ownership/permission audits. The owner has additionally confirmed successful **Release validation on a physical machine**. The independent source audit and final second-architect review are **APPROVED**, with zero blockers. All ten Phase 1 acceptance gates are closed. Gate 7 retains the documented unknown OVMF upstream-version limitation; this does not prevent the recorded Phase 1 completion.

## Current status and authorization

- Approved design: `docs/architecture/INDEPENDENT-BOOT-PRODUCER-DESIGN.md`; implementation remains within its staged scope.
- Current tracked original EFI artifact: `Build/VirtualDrive/EFI/BOOT/BOOTX64.EFI`, SHA-256 `1066B52AB5917315749D888914CD83EF82D1DD4BB3353A3395073199BED6AF32`.
- Previous tracked artifact at parent commit `bd60bdae0d3d07d00920bf2cac9d1849a8de1674`: SHA-256 `8B3F6CD38099EB1B224947091EFCE8D3CE00AA938882947D0C659232D380C83C`.
- The old `33DD7104...` value in the 2026-12-13 status snapshot is obsolete. The owner's local `1066B52A...` hash exactly matches the current GitHub-tracked binary.
- The December 21 artifact update is commit `d3a78229525c599ef7ef8a03e799c42ce214e778`. It updates generated EFI outputs and build artifacts; no source/project files were changed in that commit. Its build records show MSVC toolset `14.51.36231` changing to `14.52.37025`.
- `EFI/WinOS-EFI.vcxproj` has a post-build copy from `$(OutDir)WinOS-EFI.efi` to the default virtual-drive `BOOTX64.EFI`. A full solution build can therefore replace the tracked boot artifact. `Build-AltEFI.cmd` separately hashes the default artifact before/after its isolated build and fails if that build changes it. Do not restore the older binary merely to recover the old hash.
- Current tracked kernel PE SHA-256: `B4D58D97ABFB1C407D774770226203E354809F045D86FF3C3645977F78E08968`.

### Completed implementation gates

- 11F-3M-2: CLOSED — framebuffer MMIO coverage, PCD mapping, v3 descriptor population, owner Debug/Release host harnesses, integrated QEMU runtime, and independent source review.
- 11F-3M-3: CLOSED — owner Debug/Release EFI-Alt builds and QEMU/OVMF runtime reached the existing kernel through the post-EBS entry contract. See the detailed evidence below.
- Preserve protocol v3 as the only active handoff. Keep v4 validation-only; do not change the v3 ABI or PMM reclamation policy. The original EFI producer source remains unchanged.

### Phase 1 acceptance evidence and closeout gates

The numbered items below are the Phase 1 closeout checklist, not the historical implementation-task numbers. Gates 1–9 are closed on the basis of the evidence and owner reports recorded here. Gate 7 is closed with the documented OVMF provenance limitation; gate 10 is a separate physical-machine qualification gate and remains unperformed and unauthorized.

1. **CLOSED — Release EFI-Alt QEMU/OVMF runtime passed (2026-12-21).** The Release `EbsRetryTest` boot reached the normal kernel, PMM/VMM, ownership/permission, and framebuffer/pixel checks, including `KM:PMM:OK`, `KM:VMM:OWNERSHIP:ACTIVEAUDIT:PASS`, `KM:FB:OK`, and `KM:PIXEL:AFTER`. The Release serial and debugcon logs are retained under `Build/AltEFI/QemuRun/`.
2. **CLOSED — retained Debug and Release framebuffer readback verified (2026-12-21).** `Build/AltEFI/VisualEvidence/Debug.ppm` and `Release.ppm` are committed. Both are valid 1280×800 P6 captures. Pixel-level inspection confirmed the center white pixel and all five 8×8 status squares (red, green, blue, yellow, magenta) in both captures. This is retained framebuffer evidence, not an inference from the serial marker.
3. **CLOSED — owner-reported live pre-EBS memory-map growth path passed in Debug and Release (2026-12-21).** Both `GrowthTest` QEMU/OVMF runs emitted `WINOS_ALT_TEST_MEMORY_MAP_GROWTH: INJECTED` followed by `WINOS_ALT_TEST_MEMORY_MAP_GROWTH: FRESH_MAP_CONFIRMED`, then completed page-table build/verification, EBS, kernel handoff, PMM/VMM ownership audit, and framebuffer/pixel checks. The hook deliberately injects `EFI_BUFFER_TOO_SMALL` to exercise the existing growth/reacquisition path; it does not claim spontaneous firmware-generated growth. See `docs/architecture/PHASE1-MEMORY-MAP-GROWTH-VALIDATION.md`.
4. **CLOSED — owner-reported live OVMF retry passed in Debug and Release (2026-12-21).** Both `EbsRetryTest` runs emitted `WINOS_ALT_TEST_EBS_STALE_KEY: REAL_FIRMWARE_REJECTED` and `WINOS_ALT_TEST_EBS_STALE_KEY: FRESH_KEY_RETRY_SUCCEEDED`. This confirms OVMF rejected the deliberately corrupted first key with `EFI_INVALID_PARAMETER`, then EFI-Alt reacquired a genuine fresh map/key in the same frozen buffer and completed the retry. Scope is controlled invalid-key injection; it does not claim spontaneous firmware map mutation. See `docs/architecture/PHASE1-EBS-STALE-KEY-RETRY-VALIDATION.md`.
5. **CLOSED — explicit PE fallback/relocation trace retained.** The existing EFI-Alt post-EBS debugcon trace in `Build/AltEFI/QemuRun/kernel-debug.log` records `WINOS_ALT_KERNEL_LOAD_BASE=0x3E1F5000`, `WINOS_ALT_KERNEL_PREFERRED_BASE=0x140000000`, `WINOS_ALT_KERNEL_RELOCATION=APPLIED_NEGATIVE`, and `WINOS_ALT_KERNEL_RELOCATION_DELTA=0x101E0B000`, plus entry `0x3E1FFA20`. This directly proves the kernel was loaded below its preferred base and that the loader applied a negative relocation delta. The markers are already emitted by `EFI-Alt/main.c`; no additional instrumentation or source change is needed. Release boot success was owner-confirmed, but the retained numeric trace cited here is from the checked-in Debug log.
6. **CLOSED — worksheets and self-mapping sizing correction owner-validated in Debug and Release (2026-12-21).** Added `docs/architecture/PHASE1-PAGE-TABLE-CAPACITY-WORKSHEETS.md`, deriving bootstrap capacity as Release `2 + E` and Debug `32 + E`, and external capacity as `E + max(4, ceil(E/4))`, with shared-ancestor accounting, ownership, overflow/inventory checks, and fail-closed behavior. Removed the unjustified fixed 64-page addition from both bootstrap-pool and external-store sizing in `EFI-Alt/main.c` (source commit `abd2532`). The initial arena plan omitted the page-table cost of mapping the arena itself; the corrected EFI-Alt implementation temporarily analyzes the candidate arena identity mapping and retries allocation using the newly derived final budget, with an eight-attempt fail-closed convergence bound. The owner reports both focused Debug/Release harness sets and both EFI-Alt QEMU runs passed with all six expected pixels and no failures. The supplied trace shows the first candidate rejected at 9 pages, the retry accepted at 25 pages, final bootstrap requirement/capacity both 25 pages, external allocation 29 pages, and page-table build/verification success. Debug's existing 30-page startup-test reserve remains additive; the external-store formula and original EFI remain unchanged. **Capacity correction gate closed; visual-readback gate 2 is now separately closed by the committed Debug/Release PPM evidence.**
7. **CLOSED WITH DOCUMENTED LIMITATION — runtime/tool and artifact provenance (2026-12-21).** QEMU version reported by the owner: `10.2.0.0`. The three repository OVMF images (`Build/OVMF_X64.fd`, `Build/AltEFI/OVMF-Test.fd`, and `Build/AltEFI/QemuRun/OVMF_X64.fd`) are byte-identical; an OVMF release/version string has not yet been independently established. The tracked kernel PE SHA-256 is `B4D58D97ABFB1C407D774770226203E354809F045D86FF3C3645977F78E08968`. The current tracked original EFI artifact remains `1066B52AB5917315749D888914CD83EF82D1DD4BB3353A3395073199BED6AF32`. Separately, the owner reports that the local original EFI at `Build/VirtualDrive/EFI/BOOT/BOOTX64.EFI` had SHA-256 `326EDC52E2AFE6681F58D2E251C09E6CDD77A47F715B2ABB78DA49CC65F86AF0` both before and after the normal WinOS solution run, confirming no byte change during that run. This local hash is not being substituted for the tracked GitHub artifact hash. The owner subsequently supplied the `Build-AltEFI.cmd Release` output: `Default EFI SHA-256 unchanged: 326EDC52E2AFE6681F58D2E251C09E6CDD77A47F715B2ABB78DA49CC65F86AF0`; the alternate Release package hash was `19172000C23AED7A87DAF044379862C91B38ECE06E20CBA98BC9D83DBC357FC1`. This explicitly closes the before/after check for the isolated EFI-Alt build. The QEMU launcher copies `Build/VirtualDrive` to the disposable `Build/AltEFI/VirtualDrive`, installs EFI-Alt only at `EFI/WinOSAlt/BOOTX64.EFI`, and uses a copied OVMF image; it does not write the original virtual-drive tree. The owner additionally reports the same local original-EFI hash (`326EDC52E2AFE6681F58D2E251C09E6CDD77A47F715B2ABB78DA49CC65F86AF0`) after `Run-AltEFI-QEMU.cmd`, closing the post-QEMU artifact-preservation check. The owner does not recall the original source of the OVMF image. Its upstream release/version therefore remains unknown; the exact tested firmware bytes are nevertheless pinned by the identical Git blob SHA and size recorded below. Treat this as a provenance limitation, not as a guessed version or an unpinned test environment. The OVMF images' byte identity is established: all three paths resolve to Git blob `221d3e5e04c7fcd159843f3cc41d830305c9327e`, size 1,966,080 bytes. A printable-string inspection of `Build/OVMF_X64.fd` found no OVMF/EDK II release or build-version identifier, and repository search found no source revision/build provenance. Therefore the exact firmware image is pinned, but its release/version remains unknown and must not be guessed. QEMU `10.2.0.0` and MSBuild `18.13.2-1.26607.2+b9476667e` are recorded from owner-reported output.
8. **CLOSED — isolated trampoline test launch-method deviation accepted (2026-12-21).** The independent architecture review explicitly considered the temporary default `BOOTX64.EFI` launch rather than the UEFI Shell path in design §7.3, recorded the deviation, and accepted it as having no architectural impact.
9. **CLOSED — final second-architect review APPROVED (2026-12-21).** The reviewer examined the actual alternate source, Debug/Release runtime evidence, retry/relocation evidence, capacity worksheets, visual readback, and the three targeted clarification issues. Verdict: APPROVE; zero blockers. Three maintenance observations and three evidence-improvement suggestions were explicitly non-blocking. No further source changes, rebuilds, or QEMU runs were requested by the reviewer.
   
   **Non-blocking maintenance observations (not Phase 1 blockers):**
   - Remove or simplify the dead return/console branch after the one-way kernel transfer in `UefiMain` (the reviewed lines 1857–1860); preserve the post-EBS no-firmware-services rule.
   - Consider splitting the `ValidateTransitionStack` compound condition into named checks to improve failure diagnostics without changing accepted inputs.
   - Clarify the EBS retry comments so the map buffer's frozen allocation/address is distinguished from the map snapshot and key, which are refreshed on each retry.

   **Non-blocking evidence improvements (not required to reopen acceptance):**
   - Make the controlled memory-map-growth test's exact injected branch and assertions explicit in its test documentation.
   - Record the method used to establish the nonpreferred kernel load and negative relocation delta.
   - Consider a repeatable automated framebuffer pixel-content check for retained Debug/Release captures.
10. **CLOSED — Release physical-machine validation (owner-reported, 2026-12-21).** The owner confirms that the Release configuration was successfully validated on a physical machine. This closes the final Phase 1 qualification gate. The report supplied for this closeout did not include the machine model, firmware details, exact test procedure, or a retained log/artifact; those details are therefore not inferred or fabricated. The result is recorded as owner-reported validation.

The QEMU/OVMF acceptance evidence and architecture review are complete. Do not repeat already-passed host harnesses, rebuilds, or QEMU runs unless a specific new finding requires them. Any later physical-machine validation requires explicit authorization and a separately defined procedure.

## Repository hygiene and toolchain consistency audit (2026-12-21)

- Generated IDE/build state outside `Build/` was removed from tracking, and `Build/` is ignored for future generated output. Retained boot artifacts, OVMF images, QEMU logs, framebuffer captures, and focused test executables remain tracked as evidence or reusable test outputs.
- The repository's EFI-Alt and Kernel projects explicitly select MSVC platform toolset `v145`. The original `EFI/WinOS-EFI.vcxproj` inherits `$(DefaultPlatformToolset)` through `WinOS.default.props`; it is therefore not independently hard-pinned in that project. This is consistent with the owner-reported Visual Studio 2026/MSVC `14.52.37025` environment, but the inherited setting should not be described as an explicit project-level pin.
- No mismatch was found between the recorded QEMU `10.2.0.0`, MSBuild `18.13.2-1.26607.2+b9476667e`, MSVC `14.52.37025`, EFI-Alt/Kernel `v145` settings, and the artifact/OVMF identities already recorded above. No project toolchain settings were changed.

## Historical implementation record

The task entries below are retained as a chronological engineering record. Their task identifiers (for example, `11F-3G`) are implementation-slice identifiers, not the numbered closeout gates above. Old “next”, “pending”, and owner-action statements describe the state at the time of each entry; they are not current instructions or authorization.
## 11F-3G — bootstrap arena allocation and bitmap-coverage validation

Implemented on `main`; owner Debug/Release and QEMU validation pending.

- Added `EFI-Alt/BootstrapArenaSizing.h/.c` to derive the checked arena layout from the latest memory-map sizing and the combined producer/kernel/stack page-table budget.
- Applies the established bootstrap-pool policy: Debug adds the 30-page startup-test reserve; Release adds zero early-growth reserve. The external page-table store remains separate and is not allocated by this task.
- Integrates the existing `WinOSAltAllocateBootstrapArena` allocator into EFI-Alt. The arena is retained in persistent producer state.
- After allocation, obtains a fresh EFI memory-map snapshot using the owned map buffer. If capacity is insufficient, grows the buffer transactionally and retries with a bounded limit.
- Recalculates bitmap sizing from that refreshed map. If the arena bitmap does not cover the complete observed physical extent, releases the arena and retries planning/allocation using the updated sizing. Convergence is bounded to three arena attempts; failure is closed.
- Requires the complete arena to appear in exactly one `EfiLoaderData` descriptor in the same refreshed snapshot used for bitmap-coverage validation.
- On pre-EBS failure, retries cleanup of owned arena/map-buffer allocations and halts if firmware refuses cleanup, preserving ownership rather than continuing with leaked/unknown state.
- Added `Tests/BootstrapArenaSizingValidation` for plan sizing, Debug reserve inclusion, exact page totals, coverage success/failure, arithmetic overflow, and invalid sizing.
- Expected QEMU success marker: `WinOS-AltEFI: BOOTSTRAP ARENA ALLOCATED; BITMAP COVERAGE VERIFIED`.
- No external table store is allocated, no page tables are written, no CR3 switch or EBS attempt occurs, and the kernel is not entered.

Owner validation:
1. Run `Tests\\BootstrapArenaSizingValidation\\Run-BootstrapArenaSizingValidation.cmd Debug` and `... Release`.
2. Run `Tests\\MemoryMapSizingValidation\\Run-MemoryMapSizingValidation.cmd Debug` and `... Release`.
3. Run `Build-AltEFI.cmd Debug` and `Build-AltEFI.cmd Release`.
4. Verify the default EFI SHA-256 remains unchanged and run `Run-AltEFI-QEMU.cmd`.
5. Report only `pass` or `failed`, plus the failure marker if it fails.
## 11F-3F — preliminary EFI memory-map sizing

Owner validation CLOSED. Debug/Release sizing harnesses and EFI builds passed; disposable QEMU confirmed the preliminary memory-map sizing marker.

- Added `EFI-Alt/MemoryMapSizing.h/.c`, a pure validator/calculator for a complete EFI memory-map snapshot.
- It checks descriptor stride/alignment, nonzero page extents, checked physical end arithmetic, the validated CPU physical-address limit, and rejects overlapping descriptors without assuming descriptor order.
- It derives the highest physical extent and the minimum logical bitmap byte count using one bit per physical page.
- Integrated a bounded initial `GetMemoryMap` acquisition into the owned transition-stack continuation. The producer probes required capacity, allocates a stable page-backed map buffer with 32 descriptor slots of headroom, retries bounded growth, validates the returned stride/capacity, and calculates bitmap sizing from the resulting snapshot.
- The map buffer remains owned in persistent producer state for later final-map/EBS preparation. The map key is recorded only as snapshot metadata; it is not used for ExitBootServices.
- Added `Tests/MemoryMapSizingValidation` for valid unsorted maps, descriptor count/highest extent/bitmap sizing, overlap, misalignment, physical-limit overrun, malformed stride/extent, zero-page descriptors, and null output.
- Expected QEMU success marker: `WinOS-AltEFI: MEMORY MAP SIZED; BITMAP SIZE READY`.
- No bootstrap arena or external table store is allocated yet. No page tables are written, no EBS attempt is made, and the kernel is not entered.

Owner validation:
1. Run `Tests\\MemoryMapSizingValidation\\Run-MemoryMapSizingValidation.cmd Debug` and `... Release`.
2. Run `Build-AltEFI.cmd Debug` and `Build-AltEFI.cmd Release`.
3. Verify the default EFI SHA-256 remains unchanged and run `Run-AltEFI-QEMU.cmd`.
4. Report only `pass` or `failed`, plus the failure marker if it fails.

## 11F-3E — producer-image mapping inventory

**Status: CLOSED — owner-validated.**

- Added `WinOSAltPeInspectLoadedImage`, a bounded PE32+ AMD64 inspector for an image already loaded in memory. It validates DOS/NT headers, machine/type, optional-header layout, image/header extents, section table bounds, section alignment, entry-point containment in an executable section, section overlap, and W^X.
- The EFI-Alt entry path obtains its own `EFI_LOADED_IMAGE_PROTOCOL` record, inspects the loaded image, and derives identity-backed section mappings using the same permission rules as the independently loaded kernel PE.
- The producer's mapping ranges are appended to the kernel ranges, followed by the owned transition stack's usable RW/NX extent. The combined analyzer rejects capacity overflow, address conflicts, invalid aliases, W^X, or recursive-slot conflicts.
- This closes an important post-CR3 dependency: producer code/data needed to complete the transfer must remain mapped until the kernel entry is reached.
- Expected success marker: `WinOS-AltEFI: PRODUCER + KERNEL + STACK MAPPING PLAN READY`. Failure marker: `WinOS-AltEFI: PRODUCER/KERNEL/STACK MAPPING PLAN FAILED`.
- Owner action: build Debug and Release, verify the default EFI SHA-256 is unchanged, then run the disposable QEMU launcher and report the marker.
- This still does not allocate the arena/table store or write page tables; no ExitBootServices or kernel entry occurs.

## 11F-3D — combined kernel and transition-stack mapping plan

Owner-validated: Debug/Release builds and disposable QEMU confirmed the expected combined mapping-plan marker.

- Retains the independently inspected PE header/section mapping ranges.
- Adds the complete usable transition-stack extent as an identity-mapped PRESENT|WRITABLE|NX range. The lower and upper guard pages remain excluded.
- Rejects missing, zero-sized, unaligned, or capacity-overflowing stack ranges before table analysis.
- Re-runs `WinOSAltX64AnalyzeMappingPlan` over the combined PE + transition-stack inventory and stores the resulting exact table budget in persistent producer state.
- Expected success marker: `WinOS-AltEFI: PE + TRANSITION STACK MAPPING PLAN READY`. Failure marker: `WinOS-AltEFI: PE/STACK MAPPING PLAN FAILED`.
- Owner action: build Debug and Release, verify the default EFI SHA-256 is unchanged, then run the disposable QEMU launcher and report the marker.
- This checkpoint still does not allocate the bootstrap arena/external table store or write page tables. Those allocations require the final mapping inventory and bitmap sizing to be integrated in the next slice; no ExitBootServices or kernel entry occurs.

## 11F-3C — independent PE inspection and mapping-plan integration

Implemented on `main`; owner Debug/Release build and disposable QEMU validation passed.

- The owned-stack continuation independently re-inspects the source PE after loading and validates the loaded allocation descriptor against the fresh inspection metadata: image size, preferred base, entry RVA/address, page count, and allocation extent.
- It derives page-aligned identity mapping ranges for PE headers and sections using `WinOSAltPeBuildMappingRanges`.
- It analyzes those ranges with `WinOSAltX64AnalyzeMappingPlan`, enforcing canonicality, physical-address limits, W^X, recursive-slot exclusion, and table-budget calculation.
- The loaded PE allocation and its mapping inventory remain in persistent producer state.
- Owner confirmed Debug/Release builds and disposable QEMU success marker `KERNEL PE LOADED; IMAGE RETAINED`.
- This checkpoint did not allocate or write page tables.

## 11F-3B — owned-stack kernel discovery and PE load

Implemented on `main`; owner Debug/Release build and disposable QEMU validation passed.

- `EFI-Alt/main.c` supplies a persistent load context containing the EFI image handle, Boot Services pointer, validated physical-address width, temporary source-file buffer ownership, and loaded-image descriptor.
- The owned-stack continuation calls `WinOSAltReadKernelFile`, then `WinOSAltPeLoadImage`, and releases the temporary source-file buffer only after PE inspection and mapping-plan analysis have completed.
- The loaded PE allocation is retained in static producer state for subsequent mapping/handoff work.
- If temporary-buffer release fails inside the continuation, the exact pointer/size remain in persistent state and cleanup is retried after the trampoline restores the firmware stack.
- The isolated project compiles `PeImage.c`, `PeLoader.c`, and the x64 mapping analyzer.
- Owner confirmed Debug/Release builds and disposable QEMU output `KERNEL PE LOADED; IMAGE RETAINED`.
- This checkpoint does not build producer page tables, create the v3 handoff, call ExitBootServices, or enter the kernel.

## 11F-3A — independent kernel-file discovery and read

Implemented on `main`; owner build validation pending.

- Added `EFI-Alt/KernelFile.h/.c` and included them in the isolated EFI-Alt project.
- The reader resolves the EFI application's `EFI_LOADED_IMAGE_PROTOCOL`, obtains its `DeviceHandle`, opens that device's `EFI_SIMPLE_FILE_SYSTEM_PROTOCOL` root, and opens the fixed root-level file `KERNEL`.
- It obtains and validates `EFI_FILE_INFO`, caps metadata allocation at 64 KiB and kernel-file size at 64 MiB, rejects directories/empty files/oversized files, and reads until the exact advertised file size has been received. Zero-progress or over-reported reads fail.
- The returned byte buffer is allocated as `EfiLoaderData`; the caller owns it and must release it with `WinOSAltReleaseKernelFile` before the first ExitBootServices attempt.
- This is deliberately a discovery/read seam only. It does not yet call `WinOSAltPeLoadImage`, allocate the loaded PE, construct mappings, or enter the kernel.
- Expected test-disk layout: place the exact kernel artifact at the root of the same FAT volume as the alternate EFI application. The current repository's test package contains the EFI app under `EFI/WinOSAlt/BOOTX64.EFI`; packaging the kernel at volume root is a later integration step.
- Owner action: build `Build-AltEFI.cmd Debug` and `Build-AltEFI.cmd Release`; confirm the default EFI SHA-256 remains unchanged. No QEMU kernel boot is expected yet because `UefiMain` has not been wired to the reader.
- Next: 11F-3B — integrate discovery/read into the transition-stack continuation, pass the bytes to the independent PE loader, and retain/release ownership correctly before the ExitBootServices latch.

## Direction and scope

C-01 directly advances the Phase 1 priorities: refine the UEFI-to-kernel handoff, stabilize kernel entry, and establish reliable boot behavior.

The preceding v4 validation-only cycle is closed. Keep v3 active. Do not add v4 dispatch, PMM consumption, resource reclamation, automatic release, driver work, or unrelated Editor work.

## Second-architect outcome

Claude returned **APPROVE WITH CONDITIONS** for the four-register private entry envelope and pre-VMM verification. The review was cross-checked against current `main`.

The implementation incorporates an important safety refinement: keep executing on the firmware stack after CR3 installation; verify the dedicated kernel stack before switching RSP. The firmware stack is the trusted bridge because the v3 producer contract requires it to remain mapped and writable across the transition.

Claude's abbreviated recursive-address formula was not copied. The implementation uses the exact slot-510 four-level index tuples and canonical sign extension, with arithmetic preflight assertions.

## Implemented source changes

- `EFI/main.c`: private entry function pointer now passes four Microsoft x64 arguments:
  - RCX: boot-info pointer;
  - RDX: producer root physical address;
  - R8: dedicated kernel-stack top;
  - R9: recursive mapping index.
  Values come from EFI-owned producer locals after `ExitBootServices`.
- `Kernel/main.cpp`: PE entry forwards the four arguments without dereferencing boot-info or reading its magic.
- `Kernel/Boot/KernelEntryV2.cpp`:
  - scalar-only pre-transition validation;
  - supported paging-mode checks (CR0.PG/WP, EFER.LMA/NXE; reject LA57, PCIDE, PKE, CET, PKS);
  - CR3 installation while retaining the firmware stack;
  - read-only recursive pre-VMM page walker;
  - page-by-page identity/backing and effective permission checks for boot-info, architecture state, firmware stack, dedicated kernel stack, bootstrap arena, memory map, and framebuffer;
  - framebuffer PCD validation;
  - dedicated kernel-stack switch only after verification;
  - compiler read barriers between mapping proof and metadata reads;
  - recursive-address/range preflight assertions.
- `Boot/WinOSBootProtocol.h`: documents the v3 transition's identity-mapped root-page trust anchor. No structure layout, size, field offset, or version changed.
- `docs/architecture/PRE-VMM-MAPPING-VERIFIER.md`: updated from design-only status to the implemented sequence and remaining validation gates.

## Trust boundary

The root physical address is the initial trusted scalar from EFI. The current v3 producer guarantees the root page is identity-mapped inside the bootstrap arena; the kernel uses that root pointer to inspect the recursive self-reference. Lower page-table levels are then accessed through the active recursive aliases.

The kernel does not claim to independently verify the firmware stack before executing on it. It verifies the current stack marker lies within the producer-declared firmware-stack range after CR3 activation. The dedicated kernel stack is fully checked before the assembly shim switches to it.

## ABI and scope guardrails

- Boot Protocol v3 remains the only active handoff.
- `WINOS_BOOT_INFO` and `WINOS_BOOT_X86_64_STATE` layouts remain unchanged.
- v4 remains validation-only; no v4 dispatch, PMM consumption, or reclamation.
- Metadata allocations are not required to live inside BootstrapMemory.
- The pre-VMM walker is allocation-free, firmware-independent, read-only, and independent of initialized PMM/VMM.
- Continue on `main`; no new branch by default.
- The owner runs local builds and QEMU tests. Never claim these passed until logs are supplied.

## Commits

- `9b8384ffaaa6400fdd3c673d213ba57b197f52c5` — EFI four-register entry arguments.
- `a741ca16b2ef6820c77801fcd8aa473541120105` — kernel PE entry forwarding.
- `f1c1685edc5c51770b72a9feb05c1e0bc9767bf7` — initial pre-VMM verifier and CR3 transition.
- `0ea1daba22f112df0052e5b2e1f90d76b5a2faf9` — recursive alias/range preflight tests.
- `e05e6d72c162005b87fbc8236c625bb1a1c1f47b` — correct recursive alias index order.
- `9888deae3be7bc88479010373543d3ed1390c240` — firmware-stack and root-pool checks.
- `fe248eb2470f87ca5f040bb143b01c6d3d5ef210` — exact recursive alias documentation.
- `4a12f01a969993a39b0c0c655d1ffc21bfe006b6` — enforce identity-mapped root in kernel.
- `f76e2768137fbd3bc153b703f66a08db1fcf1f18` — document v3 root identity trust contract.
- `2c25562356d27767251891557295f7f0c985981b` — reject unsupported protection modes.
- `e9ae1fcfc26675d59c39807acff30e2a3c847bb2` and `cbac7515c688d3ddc4d3e9a5665f43419250fe17` — recursive-slot and root-entry validation.
- `4ba022e813951219c9575e9a31a5c4c9b5ee383f` — compiler and CPU load fences behind mapping proofs.
- `2c25562356d27767251891557295f7f0c985981b` — reject unsupported protection modes.
- `e9ae1fcfc26675d59c39807acff30e2a3c847bb2`, `cbac7515c688d3ddc4d3e9a5665f43419250fe17` — reject recursive-slot targets and validate the root self-reference.
- `e472dff7f06dd6292e4369f9b78b1bffe19a5e0d` — nonzero recursive-index alias tests.
- `4a12f01a969993a39b0c0c655d1ffc21bfe006b6`, `f76e2768137fbd3bc153b703f66a08db1fcf1f18` — enforce and document identity-mapped root trust.
- `eb6f4612faea3f7e8690daea0d5b003d3b703b9d`, `c4ca34ba1f333eb777fb5cc386112a9edd84c4d4` — SSE2 fence declaration and canonical root-scalar validation.
- `f2e8d27b49d141d15574bf64eb60fa1aecabbf6a`, `5ca24f89f063d78ac5856031c97fd283badb8b56`, `641eeb75081d179650b44cbeb18e711f16251891` — verifier design and test-coverage documentation.
- `fcd32e1012e5658175f7e0612c07ce2156a00947`, `e61eb73049d3d7f4f92985458e29b46b2f38db5f`, `a5af2169c6e8be7f2276a41ff89e50e4b59568a3` — conformance, development-context, and review-outcome documentation.

## Validation gates

- New arithmetic/range preflight should emit `KM:BOOTVMM:PREFLIGHT:COMPLETE`.
- Successful live handoff verification should emit `KM:BOOTVMM:VERIFIED`.
- Existing boot markers and all six framebuffer pixels must remain intact.
- Synthetic hierarchy harness was run by the owner on 2026-12-12: 23/24 assertions passed; `effective-executable-only-when-all-levels-allow` failed because its fixture left NX set in PML4 and PDPT. The walker correctly ORs NX across all four levels. Fixture corrected in commit `6bc9704a7166115e7c8541396d99eaeb35748553`; Release x64 rebuild and QEMU rerun are pending.
- Owner confirmed the Release x64 build and supplied QEMU/OVMF serial output on 2026-12-12. `KM:BOOTVMM:PREFLIGHT:COMPLETE`, `KM:BOOTVMM:VERIFIED`, `KM:ENTRY`, all subsequent kernel/VMM/framebuffer success markers, and the six expected framebuffer pixels were confirmed.
- `KM:CPU:FAULTTEST:SKIPPED:NOT_ENABLED` is an explicit skip, not a failure; the fault-test gate remains outstanding.
- Full synthetic page-table hierarchy validation remains outstanding pending rerun after the fixture correction; real-hardware transition validation also remains outstanding.
- Do not claim real-hardware validation until separately tested.

## Current technical state

- Phase 0 visible-pixel boot path is complete.
- EFI-produced four-level x86-64 page tables remain the active handoff root; kernel later builds and activates its own hierarchy.
- v3 remains active; v4 ABI/resource inventory and validators remain validation-only.
- C-01 source implementation is present on `main`; static review and QEMU/OVMF smoke validation passed. Real-hardware validation remains outstanding.


## C-01 owner validation — 2026-12-12

The owner supplied a complete QEMU/OVMF serial log and confirmed all six expected framebuffer pixels were visible. The log contains `KM:BOOTVMM:PREFLIGHT:COMPLETE`, `KM:BOOTVMM:VERIFIED`, and `KM:ENTRY`, followed by successful framebuffer preflight, GDT/IDT, CPU permission, PMM, VMM ownership-switch, post-switch VMM test suites, framebuffer, and pixel markers. The CPU fault-test suite was explicitly skipped because it was not enabled. This validates the current C-01 path in QEMU; it does not establish real-hardware behavior.


## Synthetic page-table hierarchy harness — implementation checkpoint

The pre-VMM walker now accepts a narrow page-table-entry reader interface. The live adapter continues to read the producer root through its identity mapping and lower levels through the recursive aliases. A synthetic adapter reads isolated in-memory PML4/PDPT/PD/PT arrays keyed by physical table address. The validation algorithm is shared; only the source of entries changes.

The startup preflight now runs `RunPreVmmSyntheticHierarchyTests()` before CR3 activation. Expected markers are `KM:BOOTVMM:TABLETEST:BEFORE`, named `KM:BOOTVMM:TABLETEST:PASS ...` lines, and `KM:BOOTVMM:TABLETEST:COMPLETE`.

Coverage includes a valid hierarchy, nonzero indices at all four levels, non-present entries at every level, large-page rejection at PML4/PDPT/PD, invalid recursive-root entry, zero/out-of-range/unresolvable intermediate tables, physical-limit rejection, recursive-slot target rejection, effective RW/US/NX aggregation, identity backing over a two-page range, effective permission policy, and framebuffer PCD enforcement. Parent RW/US/NX bits are accumulated rather than rejected by the structural table-entry check; the identity-range policy rejects user, read-only, and executable mappings as required for these boot resources.

Implementation commits: `eeae074910c2270258d124bbb6b4dc889f751b81`, `16f99ca0ee9f57b74807f74cba1c3f09953f2440`, `2c56ebb8409f2efc4781dd2ca7ff20a897b0d470`, `a093014702a38b292531cb60e9ab66c1fdefaafe`, `546106ba01d15bb6c38197a3ab64fde016058dcb`. The owner subsequently rebuilt Release x64 and supplied a successful QEMU/OVMF log; all 24 assertions passed, followed by `KM:BOOTVMM:TABLETEST:COMPLETE` and `KM:BOOTVMM:VERIFIED`.


## Synthetic harness first runtime result — 2026-12-12

The owner supplied a QEMU/OVMF log with 23 passing synthetic hierarchy assertions and one failure: `effective-executable-only-when-all-levels-allow`. Inspection showed the test cleared NX only at PD and PT while PML4 and PDPT retained NX, so the expected executable result contradicted the effective-NX aggregation rule. The walker computes effective NX as the OR of NX across PML4, PDPT, PD, and PT; it behaved correctly. The fixture now clears NX at all four levels. Fix commit: `6bc9704a7166115e7c8541396d99eaeb35748553`. The owner rebuilt Release x64 and reran QEMU/OVMF successfully: all 24/24 assertions passed. The log continued through the full kernel/VMM ownership and framebuffer smoke path, ending with `KM:PIXEL:AFTER`. The optional CPU fault-test suite remained skipped (`KM:CPU:FAULTTEST:SKIPPED:NOT_ENABLED`).


## Synthetic harness successful owner validation — 2026-12-12

The corrected Release x64 QEMU/OVMF run passed all 24 named `KM:BOOTVMM:TABLETEST:PASS` assertions and emitted `KM:BOOTVMM:TABLETEST:COMPLETE`, `KM:BOOTVMM:VERIFIED`, and `KM:ENTRY`. All subsequent listed PMM/VMM, ownership-switch, permission, framebuffer, and pixel markers passed; the log ended with `KM:PIXEL:AFTER`. `KM:CPU:FAULTTEST:SKIPPED:NOT_ENABLED` is expected because that optional suite remains disabled. This is QEMU validation only; real-hardware transition validation remains outstanding.


## Next task — post-switch kernel page-table ownership audit

Implemented on `main`, pending owner Release x64 build and QEMU/OVMF validation. Added `VirtualMemoryManager::ValidateActiveKernelOwnedAddressSpace()` and invoke it immediately after `ActivateKernelOwnedAddressSpace()` succeeds, before post-switch smoke tests. It independently checks active CR3, supported CR4 paging mode, VMM active/root/index state, root-page membership and virtual alias within the kernel page-table pool, exact recursive self-reference, and recursively re-walks the active tree to prove every present intermediate table page is backed by the kernel pool. The recursive walk also checks the mapped leaf count remains equal to the pre-switch validated count. New markers: `KM:VMM:OWNERSHIP:ACTIVEAUDIT:BEFORE` and `KM:VMM:OWNERSHIP:ACTIVEAUDIT:PASS`. This is an ownership proof/checkpoint only; it does not reclaim or unmap producer page-table storage, change v3, or activate v4. Implementation commits: `be1fb75804fec25d0cf6652748c37440dd5f4935`, `690bb187304b89c4de92f1f826b462b583d26396`, `45ce0fa4fa2d3c25ed9253c0edebaf5f1263ee3e`.


## Producer page-table lifetime audit — 2026-12-12

Source audit completed; documentation-only, no code or ABI changes.

- EFI allocates a separate 128-page `EfiLoaderData` page-table block and identity-maps the full range read/write/NX.
- The v4 diagnostic inventory describes it as producer-owned with release after address-space transition. It is not consumed by the active v3 handoff.
- Kernel `CloneTable` deep-copies all intermediate tables into the bootstrap arena pool; leaf entries are copied unchanged. The old allocation's identity mapping therefore remains present in the cloned hierarchy.
- After CR3 activation, VMM state points to the kernel-owned root and pool. No persistent VMM field retains the old producer table pointer.
- Active v3 translation classifies `EfiLoaderData` as `RESERVED`; v4's reclaimable classification is diagnostic-only. PMM frees only `USABLE` pages and rejects freeing pages from other types.

Conclusion: old tables are no longer the active paging hierarchy and no persistent VMM pointer is retained, but their physical pages remain identity-mapped and reserved. Do not reclaim them. Future prerequisites: prove all consumers are gone, remove the active identity mapping safely, activate a versioned resource descriptor consumer, and implement/test explicit PMM reclamation. No code/ABI changes in this audit.


## Current implementation — transactional VMM range unmap

Implemented on `main`; owner Release x64 build and QEMU/OVMF validation pending.

- Added `VirtualMemoryManager::UnmapRange(virtual_base, physical_base, size)`.
- Requires the active CR3 and supported four-level paging mode; validates alignment, overflow, canonical range, physical limit, recursive-slot exclusion, and non-overlap with the active kernel page-table pool.
- Rejects removal of the current stack page and caller continuation.
- Disables local interrupts while preserving the original IF state; fully preflights every page against the expected contiguous physical range before modifying any PTE.
- On success, clears all target leaf PTEs and invalidates each address with `INVLPG`. It does not free frames or prune intermediate tables.
- VMM regression suite runs pre- and post-kernel-owned-CR3 switch, including failure atomicity and guard cases.

Expected pre-switch markers: `KM:VMMTEST:RANGEUNMAP:BEFORE`, 16 named range-unmap assertions, `KM:VMMTEST:RANGEUNMAP:COMPLETE`. Expected post-switch markers: `KM:VMM:OWNERSHIP:POSTSWITCH:RANGEUNMAP:BEFORE` and `KM:VMM:OWNERSHIP:POSTSWITCH:RANGEUNMAP:OK`.

Commits: `234636900dd247bd78e91732833bc2d60acea98d`, `7c733f76c9d504899e25fa781434f94df93e48d3`, `ddeaab72c7f4fb47d5f8d8ed14fb5c5284d1e785`, `08804da15afed452f278183e9f7b56f2df5dea2e`. A 1024-page maximum bounds local interrupt-disabled latency; the regression suite also checks rejection above this limit.

Guardrails: v3 remains active; v4 remains validation-only; the old EFI page-table allocation remains mapped and reserved. This operation is a primitive only, not a resource-release path. Current VMM synchronization is single-core/local-interrupt only; no SMP TLB shootdown is claimed.


## Range-unmap owner validation and caller-continuation guard — 2026-12-12

The owner supplied the post-switch QEMU/OVMF marker block. All 16 assertions in the then-current range-unmap suite passed, including failure atomicity, stack/recursive-slot guards, successful unmap, translation removal, double-unmap rejection, and caller-side frame release. The block ended with `KM:VMM:OWNERSHIP:POSTSWITCH:RANGEUNMAP:OK`. The supplied excerpt does not include the pre-switch suite or final framebuffer/pixel markers, so those are not newly recorded here.

Follow-up source hardening: added a non-inlined caller-continuation guard regression test. A small test function requests removal of the page containing its own call continuation; the VMM must reject it. This raises the suite to 17 named assertions. Commit: `ec6eb4b70241a52d498395cf2a7536ad4a21eff6`. This added assertion has not yet been built or run by the owner; request a fresh Release x64 QEMU/OVMF run before treating the updated suite as fully validated.

Continuation-guard test hardening: commit `70275b4f1b7cb8e058f0408970a981a8769f69d1` adds a volatile post-call marker so the compiler cannot turn the test call into a tail call; this keeps the tested return continuation inside the helper's code page. The updated assertion still awaits owner build/runtime validation.


## Owner validation — 2026-12-12

The owner supplied a complete Release x64 QEMU/OVMF serial log on 2026-12-12. Both pre-switch and post-switch range-unmap suites passed all 16 named assertions, including `range-unmap-caller-continuation-rejected`. The earlier expectation of 17 assertions was a counting error; the actual suite has 16. The full run also completed boot-contract, v4 metadata, recursive-address, synthetic page-table, framebuffer preflight, PMM, VMM, alias, large-page, nonpresent, parent-permission, dormant-permission, and active-address-space ownership checks. It ended with `KM:FB:OK`, `KM:PIXEL:AFTER`; optional `KM:CPU:FAULTTEST` remained `SKIPPED:NOT_ENABLED`. QEMU/OVMF validation is confirmed; real hardware and the optional fault-test path remain unvalidated.


## Follow-up hardening — protect UnmapRange's own continuation

Source review identified that the method should guard both the caller's return continuation and a continuation inside its own instruction stream. Added a no-inline helper that captures the return address back into `UnmapRange`; the method rejects ranges containing that address. Commit: `07a66fc4e0a0a647eacb15201513727f25048704`.

The owner's latest QEMU/OVMF log validates the previous source revision, including the 16 existing range-unmap assertions and all downstream checks. This new internal-continuation guard is a source-only follow-up and still needs Release x64 build/QEMU validation. Keep the EFI 128-page allocation reserved.


## Current task — successful multi-page range-unmap regression

Added a two-page successful `UnmapRange` test using a dedicated page-aligned writable kernel-data object. The test first proves its two virtual pages map to contiguous physical pages, maps two temporary RW/NX aliases, removes them in one transaction, verifies both translations disappear, and rejects a repeated removal. The kernel image backing pages are not freed. Setup/cleanup is guarded so partially created aliases are removed on failure.

New assertions:
- `range-unmap-multipage-backing-contiguous`
- `range-unmap-multipage-first-map`
- `range-unmap-multipage-second-map`
- `range-unmap-multipage-translations`
- `range-unmap-multipage-accepted`
- `range-unmap-multipage-both-removed`
- `range-unmap-multipage-double-remove-rejected`

Commits: `7a4cf98a49f267900c5266325c27754f900b0ded`, `da438ff80575e3f26b3c2c5c7292023f2473a66b`. Owner Release x64 build/QEMU validation pending. The resource-lifetime audit remains unchanged: v3 active, v4 validation-only, producer page-table allocation reserved.


## Owner validation — multi-page transactional unmap — 2026-12-12

The owner supplied a complete Release x64 QEMU/OVMF serial log. All 23 named range-unmap assertions passed in both pre-switch and post-switch runs, including the seven successful two-page transaction assertions. The run continued through active kernel-owned address-space audit, all post-switch VMM suites, KM:FB:OK, and KM:PIXEL:AFTER. KM:CPU:FAULTTEST:SKIPPED:NOT_ENABLED remains an explicit optional-suite skip. This confirms the two-page transaction on QEMU/OVMF; real-hardware behavior remains unvalidated.

## Next task — transactional unmap across a page-table boundary

Added a second successful two-page regression that places the aliases on opposite sides of a 2 MiB page-table boundary: the first page is the final PTE in one page table and the second is the first PTE in the next. It verifies boundary placement, both mappings, contiguous physical translations, one-call transactional removal, both translations disappearing, and double-remove rejection. The existing two-page backing object is reused; its kernel-image physical pages are never freed.

New assertions:
- range-unmap-pt-boundary-address
- range-unmap-pt-boundary-first-map
- range-unmap-pt-boundary-second-map
- range-unmap-pt-boundary-translations
- range-unmap-pt-boundary-accepted
- range-unmap-pt-boundary-both-removed
- range-unmap-pt-boundary-double-remove-rejected

Implementation commit: d0e8b97db0c1cf6c8e9f539d1248eb6ec0ad7280. Expected suite total is now 30 named assertions in each pre-switch and post-switch run. Owner Release x64 build and QEMU/OVMF validation are pending. Keep v3 active, v4 validation-only, and the EFI producer page-table allocation reserved.


## Owner validation — cross-page-table-boundary transactional unmap — 2026-12-12

The owner supplied a complete Release x64 QEMU/OVMF log. All 30 named range-unmap assertions passed in both pre-switch and post-switch runs, including the successful two-page transaction across a 2 MiB page-table boundary. The run continued through active ownership audit, all downstream VMM suites, framebuffer checks, and `KM:PIXEL:AFTER`. The optional CPU fault-test suite remains skipped (`NOT_ENABLED`); real-hardware validation remains outstanding.

## Current task — cross-page-table-boundary UnmapRange failure atomicity

Commit `b94f2aa5f57a29a95d5c71b907f933a08ce5a0fd` adds seven assertions for a rejected two-page transaction whose first page is mapped at the final PTE of one page table and whose second page is absent in the next table. It verifies the missing page is detected, the transaction is rejected, the first mapping remains intact, the hole remains absent, and cleanup succeeds. Expected total: 37 named range-unmap assertions in each pre-switch and post-switch run. Owner Release x64 build and QEMU/OVMF validation are pending. No physical frames are freed; v3 remains active, v4 validation-only, and the EFI producer page-table allocation remains reserved.


## Current task — cross-page-table-boundary physical-mismatch failure atomicity

Added seven assertions to `RunVmmTransactionalRangeUnmapTests`. Both pages are mapped across a 2 MiB page-table boundary, but the second virtual page deliberately aliases the first physical frame. A two-page unmap request that expects a contiguous physical extent must reject this mismatch and preserve both mappings. The test then removes both aliases independently for cleanup. It does not free the shared backing frame or change the active v3/v4 boundary.

New assertions:
- `range-unmap-pt-boundary-mismatch-address`
- `range-unmap-pt-boundary-mismatch-first-map`
- `range-unmap-pt-boundary-mismatch-second-map`
- `range-unmap-pt-boundary-physical-mismatch-rejected`
- `range-unmap-pt-boundary-mismatch-first-preserved`
- `range-unmap-pt-boundary-mismatch-second-preserved`
- `range-unmap-pt-boundary-mismatch-cleanup`

Expected range-unmap suite total: 44 named assertions in each pre-switch and post-switch run. Owner Release x64 build and QEMU/OVMF validation are pending. Keep v3 active, v4 validation-only, and the EFI producer page-table allocation reserved.

## Current task — pre-VMM v4 resource-map backing verifier — 2026-12-12

Commit `66594be3975b632a303a276591279c143fb92d28` adds `PreVmmValidateResourceMapBackingWithReader` and its live-reader wrapper in `Kernel/Boot/KernelEntryV2.cpp`. The helper bounds the descriptor count to 64, requires the exact v4 descriptor size, checks multiplication before computing the byte span, and delegates the complete span to `PreVmmValidateIdentityRangeWithReader` with identity, writable, supervisor-only, and NX requirements. It reads no descriptor bytes.

The pre-VMM synthetic hierarchy suite now covers a descriptor crossing a page boundary, a second-page physical mismatch, an unmapped second page, count overflow, and invalid stride. These tests exercise the helper through the synthetic page-table reader. They do not validate live EFI page tables or constitute a v4 consumer.

**Not integrated:** the helper is intentionally not called by `ValidateBootInfoV4Metadata` or production dispatch. The current v4 metadata suite runs against synthetic ordinary memory before the trusted incoming-root verification stage. A future v4 consumer must first establish the register/CR3/recursive-slot trust anchor, prove the boot-info header backing, then validate the memory-map and resource-array backing before dereferencing either array. Keep v3 dispatch active, v4 validation-only, and all reclamation disabled. The 128-page producer page-table allocation remains reserved.

**Owner validation pending:** build Debug x64 with startup preflight tests enabled and run QEMU/OVMF. Require all `KM:BOOTVMM:TABLETEST:PASS` cases including the five `resource-map-backing-*` assertions, followed by `KM:BOOTVMM:TABLETEST:COMPLETE`, `KM:BOOTVMM:VERIFIED`, downstream ownership/VMM checks, and `KM:PIXEL:AFTER`. Also build Release x64 to ensure the helper compiles without debug preflight execution. No build or QEMU run has been performed by the assistant.

## Current task — pre-VMM boot-info and memory-map backing — 2026-12-12

Commit `2143f9ce73436f2adbe8ed7a87b2c1ffefdd8e42` adds reader-backed and live-reader helpers for validating the complete boot-info object range and the complete strided memory-map array before their contents are consumed.

- The live v3 handoff now calls the boot-info backing helper before reading the header fields.
- After the trusted header is read, the live v3 handoff validates count/stride arithmetic and proves the complete memory-map array is identity-backed, writable, supervisor-only, and NX before later consumers iterate it.
- Added ten synthetic page-table assertions: boot-info boundary crossing, second-page mismatch, unmapped second page, short object; memory-map boundary crossing, second-page mismatch, unmapped second page, count overflow, short stride, and empty array.
- The helpers use the existing pre-VMM walker and synthetic reader. They do not dereference metadata while proving its backing.

This is backing-verifier infrastructure, not a v4 consumer. The v4 metadata validator remains validation-only and is not wired to a live boot-info pointer. v3 remains active; no v4 dispatch, PMM integration, or reclamation is enabled. Keep the 128-page producer page-table allocation reserved.

**Owner validation pending:** build Debug x64 with startup preflight tests enabled and run QEMU/OVMF. Require all ten new `KM:BOOTVMM:TABLETEST:PASS` assertions and `KM:BOOTVMM:TABLETEST:COMPLETE`, then the existing downstream ownership/VMM/framebuffer path through `KM:PIXEL:AFTER`. Also build Release x64. No local build or QEMU execution has been performed by the assistant.

## Validation result — pre-VMM boot-info and memory-map backing — 2026-12-12

Owner-provided Debug x64 QEMU/OVMF log confirms all ten new boot-info and memory-map backing assertions pass, followed by `KM:BOOTVMM:TABLETEST:COMPLETE`, `KM:BOOTVMM:VERIFIED`, downstream PMM/VMM and ownership suites, `KM:PIXEL:AFTER`, and `KM:CPU:FAULTTEST:COMPLETE`. Owner also confirms the Release x64 build succeeds and displays all six pixels.

This closes the implementation's current Debug/QEMU and Release-build validation. It does not constitute physical-hardware verification or prove firmware compatibility beyond the tested QEMU/OVMF environment.

**Validation cadence:** perform a Release x64 build after approximately every five substantive implementation tasks (or sooner for build-system, ABI, linker, configuration, or Release-specific changes). Continue Debug/QEMU validation for each change that affects boot/runtime behavior. Track the count from one Release checkpoint to the next; tiny documentation-only edits do not count as implementation tasks.


## Boot handoff allocation separation — 2026-12-12

Commits:
- `f11f7ae5f54cd0fad5298f6e8eba8595b7179936` — add overflow-safe pairwise range separation and integrate it into the live pre-VMM handoff verifier.
- `d928dc4e9bb20bd2d0a33afe24bc42cc164a1921` — correct preflight log string escapes.
- `1caf189f172f32cb277b9b613157c394e0d19264` — use fixed-width counters in the verifier to keep the kernel helper independent of `size_t` headers.

The verifier now requires these independently-owned ranges to be non-empty, non-overflowing, and pairwise disjoint: boot-info, architecture state, memory-map array, bootstrap arena, firmware stack, dedicated kernel stack, and framebuffer. Adjacent ranges are accepted. The framebuffer remains independently validated with its MMIO/cache policy; it is not required to be inside the bootstrap arena. This complements, rather than replaces, page-table identity-backing and permission checks.

Added Debug startup-preflight cases for adjacent ranges, partial overlap, containment, zero size, and overflow. v3 remains active; v4 remains validation-only; no reclamation or ABI changes.

**Owner validation pending:** Debug x64 build and QEMU/OVMF run. Require all five `KM:BOOTRANGE:PREFLIGHT:PASS` markers and `KM:BOOTRANGE:PREFLIGHT:COMPLETE`, followed by the existing complete boot path through `KM:PIXEL:AFTER` and `KM:CPU:FAULTTEST:COMPLETE`. Assistant has not run the build or QEMU.

## Shared bootstrap-memory layout contract — 2026-12-12

A source audit found that the early handoff verifier, PMM, and VMM independently validated overlapping parts of `WINOS_BOOTSTRAP_MEMORY`, with small differences. Added `Kernel/Memory/BootstrapMemoryLayout.h` as a shared structural validator. It checks arena physical/virtual extent arithmetic, canonical virtual range, physical-address limit, bitmap offset and rounded backing size, page-table-pool offset/size, bitmap/pool non-overlap, and derives the validated physical/virtual subranges. It separately exposes a root-in-pool predicate.

The pre-VMM handoff verifier, PMM, and VMM now consume this shared layout result. Their separate responsibilities remain: pre-VMM proves the whole arena identity mapping and root placement; PMM proves bitmap backing is continuously covered by reserved/non-USABLE memory-map regions; VMM validates page-table address-mask constraints and recursive-root semantics. This is structural contract unification, not a replacement for mapping or memory-map coverage proof.

Added `RunBootstrapMemoryLayoutTests` with valid layout, unaligned bitmap offset, bitmap/pool overlap, pool outside arena, physical-limit overflow, bitmap rounding overflow, noncanonical range, and root-outside-pool cases. The suite is enabled only with the existing Debug startup-preflight option.

Implementation commits:
- `c03a920c08d653609a21c4af80e6277d1d6c1781` — shared layout contract- `2798718046088395db4d5c8b1b7aea042ba5a978` — PMM uses shared contract
- `425c703fc5800a282c2105d03ba95e8270bb1a4e` — VMM uses shared contract
- `ee39f13331525503dd6c6abf5c70e07ac4957d62` — pre-VMM verifier uses shared contract
- `7dc14eb3f4284a9909202e465b8d34c748d75467` — synthetic layout preflight suite

**Owner validation pending:** Debug x64 startup-preflight build and QEMU/OVMF run, then Release x64 build if this is the fifth substantive implementation task or an earlier build concern emerges. No source build or runtime execution has been performed by the assistant. v3 remains active, v4 validation-only, no PMM reclamation policy changes, and the producer page-table allocation remains reserved.


## Current task — page-granular boot handoff backing separation

Implemented on `main`; owner Debug x64 build and QEMU/OVMF validation pending.

The live pre-VMM handoff verifier now rejects independently-owned objects whose byte ranges do not overlap but whose page-rounded backing extents share a page. Each range is validated for nonzero address/size and overflow-safe inclusive last byte, then compared using inclusive page-rounded bounds. This avoids align-up overflow at the top of the address space and preserves adjacency when the next object begins on the following page.

The seven checked ranges remain boot-info, architecture state, memory-map array, bootstrap arena, firmware stack, dedicated kernel stack, and framebuffer. The producer's page-backed allocations and the firmware memory-map pool buffer remain distinct; no BootstrapMemory containment rule is added. The public v3 structure layout is unchanged; the v3 producer contract now documents page-level separation. v3 remains active; v4 remains validation-only.

New Debug preflight cases:
- accept-page-boundary-adjacency
- reject-same-page-disjoint-objects
- reject-cross-page-backing-alias
- accept-canonical-half-boundary-separation

Existing overlap, containment, zero-size, and arithmetic-overflow cases remain. Expected marker family remains `KM:BOOTRANGE:PREFLIGHT`.

Implementation commit: `a726df31429a8dda2e20884c1b4dbb3567cfc17a` — Reject shared backing pages in boot handoff.

**Owner validation pending:** Debug x64 startup-preflight build and QEMU/OVMF run. Require every named BOOTRANGE PASS marker and COMPLETE, followed by the established full boot path through `KM:PIXEL:AFTER` and `KM:CPU:FAULTTEST:COMPLETE`. No build or runtime test has been performed by the assistant.

## Compatibility audit — producer-neutral contract cleanup

Source audit on current `main` confirmed that the kernel entry and core memory-management sources do not consume EFI services or EFI descriptor types. The kernel project remains isolated from the EDK-II property sheet. The active x86-64 entry remains a PE image using the Microsoft x64 calling convention and a private four-register handoff envelope (RCX boot-info, RDX root physical address, R8 dedicated kernel-stack top, R9 recursive index). This is an explicit producer contract, not an EFI dependency.

The source-derived producer conformance guide was clarified to distinguish protocol requirements from current EFI-adapter translation choices. It now describes the producer transition stack generically, explains that an independent producer must provide compatible PE loading/relocation and the same entry ABI, and records the conservative memory-map rule: only explicitly USABLE pages are allocated; unknown, uncovered, and loader-owned ranges remain unavailable. No second producer is claimed to exist or have been tested.

Producer-neutral terminology was corrected in:
- `Kernel/main.cpp` — PE relocation comment.
- `Kernel/Boot/KernelEntryV2.cpp` — producer page-table and transition-stack comments.
- `Boot/WinOSBootProtocol.h` — transition-stack contract and virtual address comment for KernelStackBase.
- `WINOS_BOOTLOADER_CONFORMANCE_X64.md` — current x86-64 producer conformance guide.

Commits:
- `f19b3a615947387302b6934867e6ee01dc48099e` — producer-neutral PE relocation comment.
- `a73e09383a89c46b1ea5a45c6a2235b11e8d805d` — producer-neutral kernel transition comments.
- `dbe035ffe96044ec2ff12d09971fc99025ea3953` — clarify producer-neutral conformance.
- `4774c03964789daded7feea95621e53ec0c43061` — separate EFI memory translation from protocol policy.
- `8d18fe33e388db58f6868ac104fc5de52de67e06` — producer-neutral stack wording in protocol header.
- `f3070e3aac16492b75d5c1688eef389008469f7f` — clarify kernel stack address is virtual.

No ABI layout, runtime behavior, v3 dispatch, v4 validation-only status, PMM reclamation, or producer allocation behavior changed. These were comment/documentation changes; no build or runtime validation is claimed. Next: second-architect review of the compatibility package, then a reusable producer-conformance test seam.


## Independent producer conformance seam — design plan

Claude's revised compatibility review is accepted as APPROVED with no confirmed defects. Arena containment remains a possible future v4 normative-spec recommendation, not a v3 requirement; framebuffer flag extensibility remains a future design recommendation, not an arbitrary-flag acceptance change.

A source audit confirmed that the current EFI producer allocates boot-info, memory-region storage, architecture state, and the v4 resource inventory with AllocatePages(EfiLoaderData). The active v3 translator maps EfiLoaderData through its default case to WINOS_MEMORY_RESERVED, not WINOS_MEMORY_USABLE. These live metadata allocations therefore remain unavailable to the current PMM, which allocates only WINOS_MEMORY_USABLE pages.

Added docs/architecture/BOOT-PRODUCER-CONFORMANCE-TEST-SEAM.md as a design-only plan for a Debug-only synthetic producer fixture. It specifies an injected page-table reader and bounded metadata reader, a valid producer envelope with metadata outside the bootstrap arena, negative mutations, and an acceptance sequence. It explicitly distinguishes kernel-side synthetic conformance from a real second-producer boot. No source behavior, ABI, v3 dispatch, v4 status, or reclamation policy changed.

Plan commit: ae4408653131451fb70a01ffadb25a6ffa103758. No build or runtime validation applies to this documentation-only task. Next: review the proposed factoring seam before touching the live pre-VMM verifier; do not claim Phase 1 complete or Phase 2 authorized.


## Synthetic producer fixture review — reader seam refinement

Claude returned APPROVE WITH CONDITIONS. Accepted the requirement to factor the pre-VMM handoff validation core behind injected readers, but corrected an important gap in the review: the existing PRE_VMM_PAGE_TABLE_READER abstracts page-table-entry reads only. The live verifier still directly dereferences the recursive root entry, boot-info object, and architecture-state object. A page-table reader alone cannot safely support synthetic metadata addresses.

Revised docs/architecture/BOOT-PRODUCER-CONFORMANCE-TEST-SEAM.md to require two injected interfaces: (1) page-table-entry reader, including the recursive root entry, and (2) metadata reader that copies fully backing-validated objects into local snapshots. The production wrapper retains active-CR3 equality validation and constructs live readers; the shared core performs no native dereference of synthetic addresses.

Rejected the proposed single global volatile metadata counter. Page-table reads are expected, and later failures legitimately follow earlier metadata reads. Instead, the Debug fixture should maintain per-object metadata read counters and assert ordering precisely: boot-info backing failure => zero boot-info reads; architecture-state backing failure => zero architecture-state reads (while allowing the already validated boot-info snapshot); memory-map backing failure => no memory-map content reads.

No source changes yet. This is a design refinement before implementation, preserving v3 ABI, production validation order, v4 validation-only status, and active-CR3 behavior. Plan update commit: c005b0144c01bc551128ce0b7f1ba85c8f80dfb2. Next: ask Claude to approve the corrected two-reader seam, then implement only after that review.


## Synthetic producer fixture — dual-reader factoring implemented

Claude returned **APPROVE** for the revised two-reader seam. The live verifier has now been factored in `Kernel/Boot/KernelEntryV2.cpp`:

- `PreVmmVerifyBootHandoffWithReaders` accepts a boot-info address, page-table reader, metadata reader, and explicit transition-stack probe address.
- Recursive-root and all lower page-table reads use the injected PTE reader.
- Boot-info and architecture-state objects are copied into local snapshots only after full identity/backing/permission proof.
- The complete memory-map array is proven before the verifier returns; no memory-map contents are consumed by this core.
- The live wrapper retains active-CR3 equality validation and supplies live readers.
- The transition-stack probe is injected as a scalar so a synthetic fixture can use its own modeled stack range.

Commits: `2cd08a86ff4c57d64f56707b6d53ed06b1f353ab`, `e89a7da578848e3cd1fcd02b601f457baa3bf739`.

No public ABI or runtime policy changes are intended. v3 remains active; v4 validation-only; no reclamation changes. **Build/QEMU validation is pending.** The bounded synthetic metadata reader, fixture, and per-object read-order counters remain to be implemented. Do not treat this factoring checkpoint as fixture completion or Phase 1 closure.


## Open issue before synthetic fixture implementation

A source audit found a mismatch in the fixture plan: the shared pre-VMM verifier proves memory-map backing but does not read map entries. `PhysicalMemoryManager::Initialize` validates structure and uses `WINOS_MEMORY_USABLE` entries for allocation, but does not cross-check every still-live producer allocation against those entries. The planned negative test for live image/stack/page-table/metadata/arena pages classified USABLE is therefore not currently enforceable by the verifier or PMM. The v3 boot-info also does not provide a general kernel-image extent, so the exact checkable ownership set is undefined. This is documented in `BOOT-PRODUCER-CONFORMANCE-TEST-SEAM.md` (commit `06de0f3432620344392183c283f245952e517c3e`).

Do not implement a partial range check. Obtain a focused architecture decision: either define and implement a bounded post-backing memory-map ownership validator with exact live extents, or revise the fixture so this remains an explicit producer conformance obligation outside the v3 kernel verifier. The dual-reader factoring is source-only and still awaits owner Debug/QEMU validation; fixture implementation is paused at this design boundary.


## Current task — synthetic boot producer conformance fixture

Second-architect decision: **APPROVE WITH CONDITIONS**. Live-allocation memory classification remains a producer-conformance obligation, not a generic v3 pre-VMM kernel rejection. v3 has no general kernel-image extent; do not add loader-specific PE parsing or an incomplete live-range validator. The fixture's producer-only oracle uses its known synthetic layout and is reported separately from shared-core checks. v3 remains active; v4 remains validation-only with no reclamation.

Implemented on `main` in `Kernel/Boot/KernelEntryV2.cpp` behind `WINOS_DEBUG_RUN_STARTUP_PREFLIGHT_TESTS`:
- A bounded synthetic four-level page-table hierarchy, including root identity and recursive-slot checks.
- A bounded metadata reader with per-object counters for boot-info, architecture state, and memory-map storage.
- Twenty assertions covering the valid external-metadata layout, boot-info backing failures before read, state backing/permission failures before read, memory-map backing/count/stride failures without map consumption, page-granular alias rejection, stack/arena/framebuffer failures, and the separate producer memory-classification oracle.
- No synthetic CR3 installation, privileged CR3 operation, v3 ABI change, production behavior change, v4 activation, or reclamation.

Source commits: `e20cfb4967e26a95e2fb4d32df4c2746643c7606`, `d59eebd0ab21e4a98063d7a956270500842d45d4`, `b2a322523d5ed2a72d8443fc2dc7c1f33d903fa1`, `3fcba70447c7effa47df486ebf62ab9176378744`, `c006b9f48f41c46f7ff5b1d055497367817fa208`. Documentation commits: `af3db2778a93129267b6297fa56bba7f909e2aff`, `1c16c9d9513d1ec595db9d5ebc044411683fe296`, `a6d571b95f832638543046bacaadf160d3f475a5`.

**Validation is pending.** The source has not been built or run. Next gates: owner Debug x64 build + QEMU/OVMF and review of all 20 fixture markers; then Release x64 build + QEMU/OVMF confirming fixture markers/code are absent; then second-architect implementation review. A real independent producer boot remains a separate Phase 1 compatibility gate.


## Synthetic boot producer fixture — final validation — 2026-12-13

The corrected fixture implementation is now closed.

- Second-architect review: **APPROVED**. The review accepted the corrected effective-NX assertion; production verifier logic was not weakened.
- Owner Debug x64/QEMU run: all 20 named `KM:BOOTPRODUCER:FIXTURE:PASS` assertions passed, followed by `KM:BOOTPRODUCER:FIXTURE:COMPLETE`.
- The same Debug run completed the established boot path, including PMM/VMM initialization, active-address-space ownership audit, permission checks, framebuffer, six-pixel output, and CPU fault tests.
- Owner Release x64 build/QEMU run: succeeded and displayed all six expected framebuffer pixels. Debug-only fixture instrumentation is not part of the Release execution path.

This closes the synthetic verifier-conformance task. It does **not** prove a separately implemented boot producer can satisfy the contract, and it does not establish physical-machine compatibility.

## Next task — independent x86-64 boot producer design

Define the smallest credible second producer for the existing v3 x86-64 contract. It must be a separately implemented producer path, not another fixture adapter or a renamed call into the current EFI producer.

Before implementation:
1. Compare realistic producer strategies against the current PE image, Microsoft x64 four-register entry envelope, four-level paging, bootstrap arena, memory map, and required framebuffer.
2. Decide whether a standalone UEFI PE producer is the lowest-risk independent implementation, or whether a different loader can meet the contract without changing the kernel ABI.
3. Define exactly what is independent and what may be shared (protocol structs and generic test utilities may be shared; producer-side PE loading, page-table construction, memory classification, and handoff assembly must not silently reuse the current producer implementation).
4. Obtain second-architect review of the proposed scope and acceptance criteria before coding.

Keep protocol v3 active, v4 validation-only, PMM reclamation disabled, and the current EFI producer unchanged. The acceptance target is a separate producer booting the same kernel in QEMU/OVMF and satisfying the existing boot markers and six-pixel output. Physical-machine validation remains a separate Phase 1 closeout gate.


## Independent producer design proposal — 2026-12-13

Committed `docs/architecture/INDEPENDENT-BOOT-PRODUCER-DESIGN.md` (commit `f879564c6b85e4bfe5a6c41468a3ce74b8aa9fb9`).

Proposed strategy: a second standalone UEFI application that independently loads/relocates the same PE kernel, allocates and classifies memory, builds four-level page tables, constructs the v3 handoff, and invokes the existing four-register entry contract. It may share the v3 protocol header and standard UEFI/EDK-II interfaces, but must not reuse `EFI/main.c`, `EFI/X64Paging.h`, or current producer helper implementations.

The alternate executable will be packaged at a distinct path and launched explicitly in OVMF/UEFI Shell. The current EFI producer and default boot path remain unchanged. No kernel ABI change, v4 activation, or reclamation is in scope.

**Awaiting Claude review:** validate that this is a meaningful independent-producer test, challenge the independence boundary, identify omitted v3 obligations, and approve or reject the acceptance criteria before any implementation.


## Claude review conditions and revised design — 2026-12-13

Second-architect verdict on the initial proposal: **APPROVE WITH CONDITIONS**. Implementation was explicitly not authorized. The reviewer identified 11 required amendments covering CPU preparation, page-table topology and parent permissions, live table placement outside the pool, transition-stack strategy, final-map memory ownership, ExitBootServices sequencing, PE relocation/entry ABI, boot-info/framebuffer details, isolated OVMF packaging, stronger acceptance tests, and auditable code independence.

The design was amended in commit `c0ff3168695d49afab03f39339e1550569324e4e`:
- Chose an independently allocated, identity-mapped transition stack, switched to before final memory-map acquisition. The alternate producer will not reproduce the current firmware-stack discovery/window algorithm.
- Enumerated CPU feature/CR0/EFER requirements, page-table parent/leaf rules, root/pool identity invariants, non-root live table placement outside the pool, bitmap final-map coverage, and self-verification.
- Specified descriptor hardening, explicit EFI-to-WinOS translation, live-allocation carve-outs, final-map-only translation, and ExitBootServices retry-window restrictions.
- Added PE malformed-image negatives, forced non-preferred-base relocation, exact PE entry invocation, and Microsoft x64 call ABI requirements.
- Added exact boot-info/framebuffer/range requirements.
- Isolated build outputs and OVMF NVRAM; prohibited BootOrder mutation; required default EFI artifact hash stability and identical kernel SHA-256 across producer runs.
- Strengthened acceptance with forced memory-map growth, EFI_INVALID_PARAMETER retry, named kernel markers, Debug/Release gates, and QEMU screendump/readback of all six pixels.
- Defined allowed EDK-II byte-copy/fill utilities, prohibited helper/clone patterns, consulted-code declaration, and second-architect source-diff audit.

**Current gate:** send the revised design for focused review of C-01…C-11. Do not create `EFI-Alt/` source or project files until Claude approves the revised text. If further conditions are returned, amend the design and re-review first. Keep v3 active, v4 validation-only, PMM policy unchanged, and the existing EFI producer/default path untouched.

## Independent producer design — second focused re-review — 2026-12-13

Claude's focused re-review confirmed that all original C-01…C-11 conditions are satisfied, but returned **APPROVE WITH CONDITIONS** with one new blocker and two design ambiguities:
- B-New-1: specify Microsoft x64 ABI correctness for every Boot Services call after switching to the owned transition stack, including call-site/callee-entry alignment, 32-byte shadow space, nonvolatile preservation, trampoline save/restore, and frame/unwind behavior.
- A-1: replace the unresolved stack-size design variable with a concrete minimum and a compiler/call-path-derived maximum plus explicit safety margin.
- A-2: define a reproducible page-table-store capacity policy from the alternate producer's mapping plan, including a guard reserve and fail-closed exhaustion.

Amended `docs/architecture/INDEPENDENT-BOOT-PRODUCER-DESIGN.md` in commit `5f56a25e0aa5bca9c850e29c048deffc5d4bdeed`:
- Every post-switch Boot Services call must use Microsoft x64 ABI. At the CALL instruction RSP is 16-byte aligned; after CALL pushes the return address, callee-entry RSP is 8 mod 16. Require 32-byte shadow space, stack-argument space, preservation of RBX/RBP/RDI/RSI/R12–R15, trampoline save/restore documentation, and disassembly checks for all GetMemoryMap/ExitBootServices retry call sites.
- Set 256 KiB as the minimum usable transition stack, excluding one unmapped guard page at each end. The compiler/call-graph analysis must prove the maximum preflight path is at most 128 KiB, leaving a 100% margin; if it exceeds that bound, increase usable capacity to at least twice the measured bound. The compiler evidence remains a mandatory implementation-review gate, not something claimed complete by this design amendment.
- Define table-store capacity from the count of distinct required paging-structure pages derived from the mapping plan, plus at least 25% reserve (minimum four pages), with overflow rejection and fail-closed exhaustion. Require the derivation in implementation review.
- Add an isolated UEFI Shell trampoline test and an explicit three-location audit for recursive index 509 (PML4 entry, architecture-state field, R9). The optional near-guard stress test is deferred and not a substitute for sizing evidence.

**Current gate:** the revised document is awaiting Claude's focused re-review of B-New-1/A-1/A-2. No `EFI-Alt/` project or producer source has been created; implementation remains unauthorized until the second architect approves. Existing EFI producer, v3 ABI, v4 validation-only status, and PMM reclamation policy remain unchanged.


## Isolated stack-trampoline runtime validation — 2026-12-13

The owner supplied QEMU/OVMF runtime output from the isolated test application. The test reported successful `AllocatePages`, the expected `EFI_BUFFER_TOO_SMALL` sizing response from `GetMemoryMap`, successful final `GetMemoryMap`, and `0xFF` sentinel masks for the outer worker and all three firmware-call paths. It emitted PASS lines for switched-stack firmware calls, 16-byte call-site alignment and shadow space, preservation of RBX/RBP/RDI/RSI/R12–R15, and continued use of the 256 KiB owned stack. Because the owner temporarily copied/renamed the test executable as `BOOTX64.EFI`, this run was launched as the default UEFI boot application rather than from the UEFI Shell. The firmware-call ABI/stack behavior was exercised; the launch method is recorded accurately. The app returned to its caller and reported PASS, including its cleanup checks.

**Next:** implement the independent producer's owned transition-stack allocation and one-way switch path under `EFI-Alt/`, with a separate build/package path. Keep the current `EFI/` producer and `Build/VirtualDrive/EFI/BOOT/BOOTX64.EFI` production artifact unchanged. Integrated compiler stack-usage and full reachable preflight call-path analysis remain required; the isolated test's small measured frames do not substitute for that analysis.


## Alternate producer transition-stack primitives — source milestone — 2026-12-13

Added `EFI-Alt/TransitionStack.h`, `TransitionStack.c`, and `TransitionStack.asm`. The allocator reserves one contiguous 66-page `EfiLoaderData` extent: one lower guard reservation, 64 usable pages (256 KiB), and one upper guard reservation. It records physical extents and validates alignment/overflow/layout. The assembly entry stores the old firmware RSP through persistent producer storage, switches one-way to the owned stack, reserves Microsoft x64 shadow space with call-site alignment, invokes the continuation, and halts if it returns. Null stack top/entry/output pointers halt fail-closed.

This is **source-only and not yet built or runtime-tested**. No alternate EFI project/entry point exists yet. The two guard pages must remain unmapped in the alternate producer's page tables while the entire allocation remains reserved/non-USABLE in the final map. The 256 KiB stack is only the initial minimum; integrated compiler/call-path analysis must demonstrate a maximum at or below 128 KiB or increase the allocation. The old-RSP output must be persistent and mapped after the switch. Details: `docs/architecture/INDEPENDENT-PRODUCER-TRANSITION-STACK.md`.

Next: source-review these primitives, then create the isolated `EFI-Alt` application project and wire the transition stack into its staged startup path. Do not modify the current `EFI/` producer or its default output.


## Current checkpoint — trampoline closed; PE core started — 2026-12-13

The isolated stack-trampoline test is **CLOSED** based on the owner-supplied QEMU/OVMF PASS output. Do not repeat the standalone test or spend time polishing its harness. Its result validates the tested firmware-call stack/ABI path only; integrated alternate-producer stack sizing and call-path analysis remain implementation-review requirements.

The preliminary owned transition-stack primitives remain in `EFI-Alt/TransitionStack.h`, `TransitionStack.c`, and `TransitionStack.asm`. They are source-only and have not yet been built or reviewed. They are separate from the closed isolated trampoline test.

Started the independent PE subsystem:
- `EFI-Alt/PeImage.h`
- `EFI-Alt/PeImage.c`

The current source provides a bounded PE32+ AMD64 inspection plan and a two-pass DIR64 relocation routine. It checks DOS/NT signatures and bounds, machine/optional-header format, section-table and raw-data bounds, virtual extents, page-level section permission sharing, W^X, executable entry-point containment, relocation-directory bounds, duplicate relocation targets, and lower-canonical preferred-image extent. Relocation validation completes before any target is modified.

**Status: source checkpoint only.** No alternate EFI project exists; these files have not been built, tested against the repository kernel PE, or reviewed by Claude. The implementation does not yet allocate the kernel image, copy headers/sections, zero BSS, or exercise preferred-base collision/fallback allocation. Those remain part of the PE-loading subsystem.

Next: focused static review of the PE inspection/relocation core, then implement the allocation/copy/BSS path and malformed-image negative cases. CPU-state validation follows PE loading. Keep the existing EFI producer, kernel ABI, protocol v3, v4 validation-only status, and PMM policy unchanged.

## Independent producer — PE loading implementation checkpoint — 2026-12-13

Added `EFI-Alt/PeLoader.h` and `EFI-Alt/PeLoader.c` on main.

The loader currently:
- Reuses the separately reviewed `WinOSAltPeInspectFile` plan and revalidates source/destination copy extents before allocation.
- Attempts an exact `AllocateAddress` allocation at the PE preferred base first.
- Falls back to a bounded `AllocateMaxAddress` allocation below both the detected physical-address limit and lower-canonical boundary.
- Allocates `EfiLoaderData`, clears the complete image extent, copies headers and section raw data, leaving virtual tails/BSS and gaps zero-filled.
- Applies the existing two-pass DIR64 relocation validator when the actual base differs.
- Returns allocation ownership, image size, and PE entry address; provides a pre-ExitBootServices release function.

Commits:
- `7b599a512ebdf249b32852314e8ce414bd8c8052` — loader interface.
- `c26c1aa1f5f7456379999ee1dddf645f0bd60e48` — initial loader implementation.
- `58956cde81786aa351b6dc1c3a67a0e446d53a4c` — allocation-width expression and cleanup preconditions hardened.

**Status: source-only, not built or tested.** No alternate EFI project exists yet, and the loader has not been run against the actual kernel PE. The caller must still prove the loaded physical allocation is identity-mapped and reserved/non-USABLE in the final map, apply final page permissions, and preserve the allocation through handoff. The current implementation does not yet provide a host-side malformed-image harness or a forced preferred-base collision test.

Next: focused Claude review of the loader together with the PE inspection/relocation core. Address review findings before wiring it into the alternate application. Then add only the targeted tests required by §5.6 (real kernel PE, preferred-base success/fallback relocation, and malformed-image rejection). Do not begin CPU-state validation until the PE loading subsystem is reviewed and validated. Existing EFI producer, kernel ABI, protocol v3, v4 validation-only status, and PMM policy remain unchanged.


## PE loading second-architect review — findings disposition — 2026-12-13

Claude returned **APPROVE WITH CONDITIONS** for the PE inspection/relocation and image-loader subsystem.

The two reported allocation blockers were checked against the UEFI 2.10 AllocatePages contract. AllocateMaxAddress constrains the **uppermost address of the complete allocated range** to be less than or equal to the input address. Since physical_limit is exclusive, passing physical_limit - 1 is the correct inclusive ceiling; the post-allocation checks independently verify the returned base and full extent. A separate AllocateAnyPages attempt would discard the required bound and could return an allocation that the producer cannot use. Therefore B1/B2 are **not accepted as code defects**; retain the single bounded AllocateMaxAddress request and treat a genuine allocation failure as failure rather than weakening the address constraint. Reference: UEFI Specification 2.10, §7.2.1, AllocatePages description.

The zero-relocation-directory finding is also **not accepted as a defect**: a PE image without relocations is valid when loaded at its preferred base. WinOSAltPeApplyRelocations returns success without relocation when the actual base equals the preferred base, and rejects rebasing when no relocation directory exists. This is now documented directly at that decision point.

Applied the two clarity improvements:
- WinOSAltValidateCopyPlan now computes the raw section destination end in 64-bit arithmetic and explicitly rejects an end beyond SizeOfImage.
- The physical-address-to-pointer access documents the pre-ExitBootServices firmware mapping assumption and distinguishes it from the producer's later page-table identity mapping.

The bounded fallback comment now records why physical_limit - 1 is the correct UEFI inclusive ceiling and why an unbounded AllocateAnyPages retry is not a valid substitute.

**Current status:** source changes only; no build, malformed-image tests, preferred-base collision test, or runtime validation has been performed. Send the updated four-file PE subsystem to Claude for a focused confirmation of the findings disposition and the amended source. Do not integrate it into an alternate EFI project until that review is complete. Keep the current EFI producer, protocol v3, v4 validation-only status, and PMM reclamation policy unchanged.


## PE subsystem — final second-architect approval and validation harness — 2026-12-13

Claude's focused follow-up review returned **APPROVE**. The reviewer confirmed:
- `AllocateMaxAddress` with the exclusive physical limit minus one correctly bounds the complete allocation; no unbounded `AllocateAnyPages` retry is required or appropriate.
- The explicit 64-bit raw destination-end check is overflow-safe.
- The firmware boot-services mapping assumption is accurately scoped to pre-`ExitBootServices` accesses.
- A PE with no relocation directory is valid at its preferred base and must reject rebasing.
- No genuine PE subsystem blockers remain.

The review-approved amendments are in:
- `EFI-Alt/PeLoader.c` — commit `ae5d662937b2adb15339bbf3f01b14725838542c`.
- `EFI-Alt/PeImage.c` — commit `9e0e8f70143b9da82dc1f38770335e41ab277718`.

Added an isolated Windows x64 C17 test project:
- `Tests/PEImageValidation/PEImageValidation.vcxproj`
- `Tests/PEImageValidation/PEImageValidation.c`
- `Tests/PEImageValidation/Run-PEImageValidation.cmd`

The harness covers synthetic valid PE32+ inspection; truncated/bad DOS and NT headers; wrong machine and optional-header magic; invalid raw/virtual section extents; W+X section rejection; invalid entry point; inconsistent/out-of-image relocation directories; valid DIR64 relocation; unsupported type; out-of-image target; malformed block; duplicate target; overflow; two-pass no-partial-modification behavior; preferred-base-only images; and a mocked Boot Services path that deliberately rejects `AllocateAddress` and supplies a bounded `AllocateMaxAddress` allocation. It also inspects and loads the actual repository kernel PE through the forced fallback path.

The test project is isolated under `Build/PEImageValidation`; it does not import `WinOS.props`, link the current EFI producer, or write to the default EFI boot path.

**Status: harness source added, not yet built or run.** Do not claim the test assertions passed until the owner supplies the Release x64 build/test output. The actual kernel PE test requires `Build/VirtualDrive/KERNEL` at the repository-relative path. After the owner run, review any failures before proceeding.

Next sequence after successful PE validation:
1. Implement the §5.1 CPU preparation checks (CPUID physical-address width, NX support, CR0/CR4/EFER policy, fail-closed behavior).
2. Implement the independent page-table builder and self-verification.
3. Continue with allocation tracking/memory-map translation, GOP/v3 handoff, then the ExitBootServices retry state machine.

Claude review cadence: a major implementation change just completed (PE validation harness); request Claude review of this harness before treating its source as closed. The standalone trampoline test remains closed and must not be repeated. Keep the current EFI producer, v3 ABI, v4 validation-only status, and PMM reclamation policy unchanged.


## Independent producer CPU-state validator — source implementation added

Added a read-only CPU-state validation module:
- `EFI-Alt/CpuState.h`
- `EFI-Alt/CpuState.c`

The module captures the maximum extended CPUID leaf, NX feature bit, physical-address width/limit, CR0, CR4, and EFER. Its pure `WinOSAltCpuValidateState` function checks the §5.1 contract and returns a specific failure status. `WinOSAltCpuReadAndValidate` gathers the live processor state and applies the same validator.

The validator:
- accepts physical-address widths 36–52 and verifies the exclusive limit equals `1ULL << width`;
- requires CPUID NX support;
- requires CR0.PG and CR0.WP;
- rejects CR4.LA57, PCIDE, PKE, CET, and PKS;
- requires EFER.LMA and EFER.NXE;
- does not write CR0, CR4, EFER, CR3, or interrupt flags.

Added a synthetic snapshot test harness:
- `Tests/CPUStateValidation/CPUStateValidation.c`
- `Tests/CPUStateValidation/CPUStateValidation.vcxproj`
- `Tests/CPUStateValidation/Run-CPUStateValidation.cmd`

The harness covers valid 36/48/52-bit states, missing CPUID leaves, unsupported widths, inconsistent limits, missing NX, each required/forbidden control-register condition, and allowed unrelated CR4 bits.

**Validation status:** source committed; owner Debug/Release build and test output pending. The harness exercises the pure validator and does not execute privileged CPU-read intrinsics. This module is not yet wired into a complete alternate EFI application. The caller must still enforce IF=0 before the final handoff/CR3 transition; this module deliberately does not change interrupt state.

No changes were made to the existing EFI producer, kernel, v3 ABI, or v4 validation-only path.


## CPU-state validator second-architect review — APPROVED

Claude's second-architect review of `EFI-Alt/CpuState.h/.c` and `Tests/CPUStateValidation/` returned **APPROVE**, with no blockers. The review confirmed the §5.1 CPUID, NX, CR0, CR4, EFER, read-only, and project-isolation requirements.

Optional suggestions N1–N4 are not required for §5.1 closure:
- N1 (explicit zero-width branch) is redundant with the existing 36-bit lower-bound rejection.
- N2 (reserved-bit policy) is outside the current §5.1 contract.
- N3 (multi-error reporting) is diagnostic-only.
- N4 (combined prohibited-CR4 test) is optional coverage; each prohibited bit already has an independent negative test.

**Validation distinction:** Claude's source review approves the code and test coverage. Owner-run Debug/Release build and execution output for the new host harness has not yet been recorded; do not mark the harness build/runtime validated until that output is supplied.

Next subsystem: design and implement the independent four-level page-table builder under §5.2. First inspect the full approved §5.2 contract and define its mapping-plan/table-budget interfaces before writing builder code. Keep CPU-state module unchanged unless a real defect is found.


## Current task — 11C-4: Producer Root Page Selection and Ownership

**Source implementation added; owner Debug/Release validation pending.**

Added:
- `EFI-Alt/BootstrapRoot.h`
- `EFI-Alt/BootstrapRoot.c`

The selector deterministically reserves page index zero of the bootstrap arena's page-table pool as the producer PML4 root. It records the root physical and virtual addresses, pool base/extent/page count, page index, and selected state. The root is identity-addressed and the selected page is already zeroed by the arena allocator; this task does not write page-table entries.

The validator re-derives the arena/pool bounds and checks that the record still identifies exactly pool page zero, that the root remains within the pool, and that physical and virtual root addresses are identical. Malformed arena layout or tampered ownership metadata fails closed.

The existing `BootstrapArenaUefiValidation` host harness now includes root-selection tests and compiles `BootstrapRoot.c`. Coverage includes successful deterministic selection, identity mapping, pool ownership metadata, altered root address/index/pool metadata, unselected records, malformed arena layouts, lower-canonical-boundary rejection, and null arguments.

**Strict separation:** only the selected root page is a live producer page-table page inside the bootstrap pool. Every non-root live hierarchy page remains assigned to the external producer table store in the later 11D builder. The remaining pool pages are reserved for kernel VMM use. No page-table writer, external allocation, recursive entry, or v3 publication is implemented here.

Next: owner Debug and Release build/run of `BootstrapArenaUefiValidation`. Do not close 11C-4 or begin 11C-5 until both configurations pass.


## Current task — 11C-5: Protocol v3 Metadata Layout Proof

**Source implementation and host-test integration committed; owner Debug/Release validation pending.**

Added:
- `EFI-Alt/BootMetadata.h`
- `EFI-Alt/BootMetadata.c`

The read-only `WinOSAltValidateV3MetadataLayout` helper validates three independently allocated metadata ranges:
- exact v3 boot-info logical size (`sizeof(WINOS_BOOT_INFO)));
- exact memory-map logical extent (`MemoryMapCount * sizeof(WINOS_MEMORY_REGION)));
- exact x86-64 architecture-state logical size (`sizeof(WINOS_BOOT_X86_64_STATE))).

It requires nonzero inputs, exact page-rounded allocation counts, page-aligned physical bases, identity virtual addresses, physical-limit and lower-canonical-boundary compliance, and pairwise disjoint backing extents. All multiplication and end calculations are checked. It does not allocate, map, populate, translate, or publish metadata. The shared protocol header and all v3/v4 ABI definitions remain unchanged.

The existing `Tests/BootstrapArenaUefiValidation/` project now compiles `BootMetadata.c` and includes the shared `Boot` header directory. Added positive and negative tests for identity, page overlap, alignment, allocation sizing, physical limit, multiplication overflow, zero count, and null arguments.

**Owner action:** build and run `Tests\\BootstrapArenaUefiValidation\\BootstrapArenaUefiValidation.vcxproj` in Debug x64 and Release x64. Report the test totals or failures. Do not close 11C-5 or begin 11D until both configurations pass.

**Scope boundary:** 11C-5 proves only v3 metadata logical sizes and dedicated backing extents. It does not publish v3 metadata or begin page-table writing. Keep v3 active, v4 validation-only, and the existing EFI producer untouched.


## Current task — 11D-1: Page-Table Builder Interface and Budget Contract

**Interface declaration and architecture documentation committed; no writer implementation or runtime validation in this task.**

Added:
- `EFI-Alt/PageTableBuilder.h`

The request explicitly carries the validated producer root, mapping ranges, physical-address limit, recursive index, and a complete external table-store inventory. The result reports the analyzer-derived budget, consumed external pages, unused reserve pages, and recursive index.

The interface contract requires:
- Root = bootstrap pool page zero; it is the only live hierarchy page inside the pool.
- Every non-root PDPT/PD/PT page comes from the external store.
- External store capacity equals `Budget.ExternalCapacityPages`, including the minimum 25% / four-page reserve. Exactly `Budget.ExternalPagesRequired` pages are consumed; reserve pages remain allocated and reserved.
- The builder re-runs `WinOSAltX64AnalyzeMappingPlan` and validates the complete external page inventory before any write.
- All external pages are page-aligned, identity-addressed, unique, below the physical-address limit, and disjoint from the full bootstrap arena.
- Four-level paging, 4 KiB leaves, recursive slot 509, exact leaf flags, supervisor writable non-large parent entries, no Boot Services calls, and deterministic bounded construction.
- Child structures are completed before root entries are published. The independent 11D-3 verifier remains a separate gate.

**Owner action:** review the interface contract for any architectural correction. No Debug/Release test is applicable yet because this task adds only a declaration and documentation. Do not start 11D-2 until the interface is accepted.

The existing EFI producer, v3 ABI, and v4 validation-only boundary remain unchanged.


## Current task — 11D-2: Page-Table Builder Implementation

**Implementation and focused host harness committed; owner reported Debug and Release tests passed.**

Added:
- `EFI-Alt/PageTableBuilder.c` — bounded four-level page-table hierarchy writer.
- Updated `EFI-Alt/PageTableBuilder.h` — request includes the bootstrap arena so root ownership can be revalidated.
- `Tests/PageTableBuilderValidation/PageTableBuilderValidation.c`
- `Tests/PageTableBuilderValidation/PageTableBuilderValidation.vcxproj`
- `Tests/PageTableBuilderValidation/Run-PageTableBuilderValidation.cmd`

The builder re-runs the mapping-plan analyzer, validates the root against the supplied arena, and validates the complete external table-store inventory before writing. The inventory must have exact analyzer-derived capacity, sorted unique page addresses, identity mappings, physical and lower-canonical bounds, and no overlap with the full arena (including bitmap backing). It requires a zero root, clears the validated external store, constructs PDPT/PD/PT tables from that store, writes exact analyzed leaf flags, and publishes PML4 entries plus recursive slot 509 only after construction completes.

The result reports the analyzer budget, exact external pages consumed, unused reserve count, and recursive index. The bootstrap pool and external table store remain separate. No existing EFI producer, kernel, v3 ABI, or v4 validation-only behavior was changed.

**Validation status:** owner reported both Debug and Release runs passed. Coverage is the single-page hierarchy, parent links, exact leaf flags, recursive entry, reserve accounting, and capacity-mismatch failure atomicity. The current harness covers a single-page hierarchy, parent links, exact leaf flags, recursive entry, reserve accounting, and capacity-mismatch failure atomicity. Additional negative inventory and multi-range cases may be added during focused review.

**Next:** owner runs `Tests\\PageTableBuilderValidation\\PageTableBuilderValidation.vcxproj` in Debug x64 and Release x64 (or executes the included .cmd). Review any failures before starting 11D-3. Keep the original EFI producer untouched.


## Current task — 11D-3: Independent Page-Table Verification

**Verifier implementation and focused host-harness integration committed; owner reported Debug and Release tests passed.**

Added:
- `EFI-Alt/PageTableVerifier.h`
- `EFI-Alt/PageTableVerifier.c`
- Updated `Tests/PageTableBuilderValidation/` to compile and exercise the independent verifier.

The verifier independently walks the completed four-level hierarchy, validates recursive slot 509 with PRESENT|WRITABLE|NX, checks exact requested virtual-to-physical translations and leaf flags, rejects unexpected leaves and malformed/large-page parent entries, verifies supervisor/writable/NX-clear policy on ordinary parent entries, checks external table-page ownership and exact consumption, and confirms unused reserve pages remain empty. It accepts explicit forbidden virtual ranges for guard-page omission checks.

The host harness verifies a clean unmapped guard page, deliberately inserts a mapping into that guard page, expects rejection, then restores the hierarchy and verifies it again.

**Validation:** owner reported the Debug and Release runs passed. 11D-3 is closed.

**Important boundary:** this is a host-side verifier test, not live EFI producer integration. The eventual producer must pass the actual transition-stack lower and upper guard ranges. Existing EFI producer, kernel, v3 ABI, and v4 validation-only behavior remain unchanged.


## Next task — 11D-4: Independent Verifier Adversarial Coverage

Before connecting the builder to a producer, expand the verifier harness with focused corruption tests. Cover missing mappings, wrong leaf physical addresses/flags, invalid parent permissions, large-page encodings, duplicate or unowned table references, incorrect recursive entry, and corrupted build-result accounting. Each test must restore the fixture before the next case and assert the specific verifier status. Keep this as a host-only validation task; do not begin UEFI producer orchestration yet.

The existing 11D-3 Debug and Release owner runs passed. 11D-4 is not implemented or validated yet.


## Current task — 11D-4: Independent Verifier Adversarial Coverage

**Implementation and host-harness updates committed; owner Debug/Release validation pending.**

Expanded the verifier to use a caller-provided ownership bitmap sized from the analyzer's external-page requirement instead of imposing a fixed 512-page ceiling. The verifier checks the scratch region is disjoint from the bootstrap arena and every external table page before clearing it. The hierarchy itself remains read-only.

The verifier now reports unexpected physical translations separately from leaf permission mismatches. Added focused corruption tests for missing leaves, wrong physical translations, wrong leaf flags, user parent permissions, large-page parent entries, duplicate and unowned table references, bad recursive entry, corrupted build accounting, and undersized scratch workspace. The existing guard-page injection test remains.

**Owner action:** run `Tests\\PageTableBuilderValidation\\Run-PageTableBuilderValidation.cmd` in Debug x64 and Release x64. Report results. Do not close 11D-4 until both pass.

**Boundary:** this remains host-side verification. Do not integrate the EFI producer yet. The original producer, kernel, v3 ABI, and v4 validation-only behavior remain untouched.

## Completed task — 11D-4: Independent Verifier Adversarial Coverage

**Closed — owner reported Debug and Release tests passed.**

The updated PageTableBuilderValidation harness passed in both configurations. It exercises undersized ownership workspace, missing mappings, incorrect physical translations, incorrect leaf permissions, user parent permissions, large-page encodings, duplicate and unowned table references, incorrect recursive mapping, corrupted build accounting, and forbidden guard-page mapping. Each corruption is restored before the next case.
The verifier now uses a caller-sized ownership bitmap and distinguishes translation failures from permission mismatches. Its scratch bitmap is checked against the bootstrap arena and external page-table pages before it is cleared. The page-table hierarchy remains read-only.

**Boundary:** 11D-4 closes host-side builder/verifier validation only. It does not prove the UEFI producer can allocate the external store, assemble the complete handoff, or boot the kernel. The actual transition-stack guard ranges must be passed by the eventual producer.

## Next task — 11E-1: External Page-Table Store Allocation Design

Define the UEFI allocation and ownership contract for the external non-root page-table store before implementing it. The design must preserve the separation between the bootstrap pool and external table store, produce the exact analyzer-derived capacity, provide a sorted unique identity-addressed page inventory to WinOSAltBuildPageTableHierarchy, and retain the complete allocation backing through ExitBootServices and kernel handoff. Include memory-map reservation proof and failure cleanup rules. Do not begin full producer orchestration in this task.

The existing EFI producer, kernel, protocol v3 ABI, and v4 validation-only behavior remain unchanged.
## Completed task — 11E-1: External Page-Table Store Allocation Design

**Design contract complete; no implementation or test claims in this task.**

Part M of `docs/architecture/INDEPENDENT-PRODUCER-MAPPING-INVENTORY.md` now defines the allocation model:
- One contiguous `EfiLoaderData` allocation of exactly `Budget.ExternalCapacityPages`, including reserve.
- `AllocateMaxAddress` bounded by the lesser of the exclusive CPU physical limit and lower-canonical boundary, with checked post-allocation extent validation.
- A caller-supplied, capacity-checked inventory workspace populated in ascending order with identity-addressed page descriptors.
- The full allocation is retained through handoff and kept separate from the bootstrap arena. Its pages are not ordinary leaf mappings; kernel traversal uses recursive aliases.
- A final-map validator requires exactly one containing `EfiLoaderData` descriptor in the exact snapshot used for the EBS attempt.
- Pre-EBS cleanup rules preserve ownership metadata if `FreePages` rollback fails; after the first EBS attempt, no freeing or other Boot Services calls are allowed.

No source code or tests were changed for 11E-1.

## Current task — 11E-2: External Page-Table Store UEFI Allocation Wrapper

Implement the Part M contract as an isolated `EFI-Alt` allocation module and focused host harness. Reuse the established bootstrap-arena wrapper patterns where appropriate, but do not merge the external store into the arena or change the existing builder contract. Include allocation, inventory generation, final memory-map reservation validation, and pre-EBS release behavior. Preserve ownership metadata on failed rollback. Add the listed negative and boundary tests, then request owner Debug and Release validation.

Do not create an alternate EFI application or begin full producer orchestration in 11E-2. Keep the existing EFI producer, kernel, v3 ABI, v4 validation-only status, and PMM reclamation policy unchanged.
## Current task — 11E-2: External Page-Table Store UEFI Allocation Wrapper

**Source and host harness committed; owner Debug/Release validation pending.**

Added:
- `EFI-Alt/ExternalTableStoreUefi.h`
- `EFI-Alt/ExternalTableStoreUefi.c`
- `Tests/ExternalTableStoreUefiValidation/ExternalTableStoreUefiValidation.c`
- `Tests/ExternalTableStoreUefiValidation/ExternalTableStoreUefiValidation.vcxproj`
- `Tests/ExternalTableStoreUefiValidation/Run-ExternalTableStoreUefiValidation.cmd`

The wrapper allocates exactly `Budget.ExternalCapacityPages` contiguous `EfiLoaderData` pages, validates the analyzer budget shape and caller inventory capacity, checks the complete range against the CPU/lower-canonical limits and bootstrap arena, zeroes the allocation, and populates a sorted identity-addressed inventory. The final-map validator requires exactly one containing `EfiLoaderData` descriptor and rejects malformed or overlapping coverage. Release is blocked when `ExitBootServicesAttempted` is true; failed `FreePages` calls retain the allocation record.

The inventory workspace remains caller-owned temporary metadata and must be disjoint from the arena and external allocation. The external table pages are **not** added as ordinary leaf mappings: the producer accesses them under the firmware mapping before CR3 activation, and the kernel traverses them through recursive aliases afterward. This keeps the analyzer-derived store capacity non-circular.

**Owner action:** run `Tests\\ExternalTableStoreUefiValidation\\Run-ExternalTableStoreUefiValidation.cmd Debug` and then `Tests\\ExternalTableStoreUefiValidation\\Run-ExternalTableStoreUefiValidation.cmd Release`. Report the result or first failing assertion. Do not begin full producer orchestration until both configurations pass.

**Scope:** no alternate EFI application, existing EFI producer changes, kernel changes, v3 ABI changes, v4 activation, or PMM reclamation.

## Closed task — 11E-2: External Page-Table Store UEFI Allocation Wrapper

Owner reported both Debug and Release validation passed for `Tests/ExternalTableStoreUefiValidation/Run-ExternalTableStoreUefiValidation.cmd`.

The passing harness covers exact bounded allocation, EfiLoaderData type, zeroing, sorted identity inventory, capacity/workspace checks, arena disjointness, malformed firmware results, allocation and rollback failures, ownership preservation, release denial after the EBS latch, and final-map reservation descriptor cases. 11E-2 is closed.

## Current task — 11E-3: Combined Final Memory-Map Reservation Gate

Implement a read-only integration helper that validates the bootstrap arena and external page-table store against one exact successful `GetMemoryMap` snapshot.

Required behavior:
- Accept the exact map pointer, byte size, descriptor stride, bootstrap-arena record, and external-store allocation record.
- Call both existing reservation validators against the same snapshot; preserve their strict descriptor validation and status behavior.
- Revalidate that the two full allocation extents are mutually disjoint.
- Validate records before dereferencing their derived extents; use checked arithmetic and fail closed.
- Perform no UEFI service calls, allocation, freeing, writes, or map mutation.
- Add an isolated host harness covering shared-snapshot success, either reservation absent, wrong type, partial/split/duplicate coverage, malformed descriptor sizing, overlapping records, and malformed allocation metadata.
- Keep v3 active, v4 validation-only, existing EFI producer untouched, and PMM reclamation unchanged.

**Owner action after implementation:** run the new harness in Debug x64 and Release x64. Do not claim 11E-3 closed until both pass.

**Explicit non-goals:** no alternate EFI application, no GetMemoryMap/EBS orchestration, no EBS retry loop, no v3 metadata publication, and no kernel changes. The final-map gate only proves both existing allocations are reserved in the same snapshot.


## 11E-3 implementation checkpoint — owner validation pending

Added:
- `EFI-Alt/FinalMemoryMap.h`
- `EFI-Alt/FinalMemoryMap.c`
- Updated `Tests/ExternalTableStoreUefiValidation/` to compile the combined gate and bootstrap-arena validator.

`WinOSAltValidateFinalMemoryMapReservations` validates one exact memory-map snapshot against both the bootstrap arena and external table store. It performs checked extent calculations, rejects overlap between the two allocation records, and invokes the existing reservation validators with the same map pointer, byte size, and descriptor stride. It performs no UEFI service calls, allocations, frees, or writes.

The harness covers shared-snapshot success, missing either reservation, overlapping allocation records, malformed allocation metadata, malformed snapshot sizing, and propagation of wrong-type coverage. Existing external-store partial/split/duplicate/malformed descriptor tests remain included.

**Owner action:** run:
```bat
Tests\ExternalTableStoreUefiValidation\Run-ExternalTableStoreUefiValidation.cmd Debug
Tests\ExternalTableStoreUefiValidation\Run-ExternalTableStoreUefiValidation.cmd Release
```
Report the result or first failing assertion. 11E-3 remains open until both configurations pass.


## Closed task — 11E-3: Combined Final Memory-Map Reservation Gate

Owner reported both Debug and Release validation passed for `Tests/ExternalTableStoreUefiValidation/Run-ExternalTableStoreUefiValidation.cmd`.

The combined `WinOSAltValidateFinalMemoryMapReservations` helper and its host harness are owner-validated. The gate checks the bootstrap arena and external table store against one identical map pointer, size, and descriptor stride; validates checked allocation extents; rejects overlap between the two records; and delegates reservation coverage to the existing strict validators. It performs no firmware service calls, allocation, freeing, or writes.

The passing harness includes shared-snapshot success, missing either reservation, overlapping allocation records, malformed allocation metadata, malformed snapshot sizing, wrong-type propagation, and the existing external-store partial/split/duplicate descriptor cases. 11E-3 is closed.

## Next task — 11E-4: ExitBootServices Attempt-State and Retry Contract

Define and implement a small, independently testable state helper for the irreversible ExitBootServices attempt boundary. Do not create the alternate EFI application or full producer orchestration yet.

Required behavior:
- The attempt latch starts clear and transitions to set immediately before the first `ExitBootServices` call. It is monotonic and can never be reset.
- Before the latch is set, normal pre-EBS allocation/release operations may occur.
- Once set, the only permitted firmware-service sequence is `GetMemoryMap` followed by `ExitBootServices` retries. No `AllocatePages`, `FreePages`, protocol lookup, console output, or other Boot Services calls are permitted.
- Every attempt must use the exact map key returned by its immediately preceding successful `GetMemoryMap` call.
- Run `WinOSAltValidateFinalMemoryMapReservations` against that same exact snapshot before each EBS attempt. Any new map snapshot invalidates the prior proof.
- On `EFI_INVALID_PARAMETER` from `ExitBootServices`, refresh the map and repeat validation before retrying. Do not allocate a larger map buffer after the latch; pre-size it before entering the boundary. If the buffer is too small, or validation fails, fail closed without invoking other Boot Services services.
- On success, transition to a terminal exited state. On any other EBS error, fail closed; do not silently clear the latch or resume normal Boot Services use.
- Keep the state helper free of UEFI service calls. The eventual caller owns service ordering and passes explicit state transitions.
- Add host tests for monotonic latch behavior, illegal reset attempts, call-order eligibility, stale-map invalidation, retry eligibility only after a fresh map and validation, terminal success, non-retryable failure, and fail-closed undersized-buffer/validation-failure paths.
- Preserve protocol v3, v4 validation-only, the original EFI producer, and PMM reclamation policy.

**11E-4 is a state-boundary proof, not a live firmware test.** The full producer-side GetMemoryMap/EBS loop and physical-machine validation remain later integration gates.


## 11E-4 implementation checkpoint — owner validation pending

Added the pure state helper `EFI-Alt/EbsAttemptState.h/.c` and dedicated host project `Tests/EbsAttemptStateValidation/`. The state tracks the monotonic attempt latch, current map key and validation state, in-flight EBS call, snapshot generation, and terminal outcome. It makes no firmware calls and exposes no reset transition.

The caller records a successful GetMemoryMap key, validates the exact associated snapshot with `WinOSAltValidateFinalMemoryMapReservations`, marks that key validated, and then begins the EBS attempt. The first begin operation sets the latch. `EFI_INVALID_PARAMETER` invalidates the consumed snapshot and allows a fresh map/validation cycle; success and all other errors are terminal. Map-buffer exhaustion and validation failure can explicitly fail closed.

Owner validation commands:
```bat
Tests\EbsAttemptStateValidation\Run-EbsAttemptStateValidation.cmd Debug
Tests\EbsAttemptStateValidation\Run-EbsAttemptStateValidation.cmd Release
```
Report both results or the first failing assertion. 11E-4 remains open until both pass.

**Important:** this is a host-side state-transition proof, not a live UEFI service-ordering guarantee. The future producer must pre-size the map buffer and enforce that after the latch only GetMemoryMap and ExitBootServices are called, with the combined final-map gate run against each fresh snapshot.


## Closed task — 11E-4: ExitBootServices Attempt-State and Retry Contract

Owner reported both Debug and Release runs passed for `Tests/EbsAttemptStateValidation/Run-EbsAttemptStateValidation.cmd`.

The pure `EbsAttemptState` helper and host harness are owner-validated. The helper tracks the monotonic first-attempt latch, current map key and snapshot validation, in-flight attempt, retry eligibility after `EFI_INVALID_PARAMETER`, and terminal success/failure. The harness covers validation-before-attempt, exact map-key association, stale-snapshot invalidation, fresh-map retry, terminal outcomes, and fail-closed paths.

**Boundary:** this proves state transitions only. It does not enforce real firmware service ordering or exercise a live `GetMemoryMap`/`ExitBootServices` loop. The future producer must pre-size the map buffer before setting the latch and permit only the prescribed map/EBS retry calls afterward.

## Next task — 11E-5: Pre-EBS Memory-Map Buffer Preparation

Implement a bounded, independently testable preparation path for the memory-map buffer that the eventual producer will use after setting the irreversible EBS-attempt latch.

Requirements:
- Determine the required buffer size from successful `GetMemoryMap` sizing information and descriptor stride using checked arithmetic.
- Include explicit descriptor-growth headroom so ordinary pre-EBS allocations and the final arena/table-store reservations are completed before the final buffer is prepared.
- Allocate or grow the buffer only before the EBS-attempt latch is set; after the latch, the buffer address and capacity are immutable.
- Handle descriptor-stride changes, zero/invalid stride, arithmetic overflow, and insufficient capacity fail-closed.
- Keep the map buffer itself stable and writable through repeated `GetMemoryMap`/`ExitBootServices` attempts. Do not allocate a replacement buffer after `EFI_INVALID_PARAMETER`.
- Define clear ownership and cleanup behavior before the latch; once the latch is set, cleanup must be prohibited.
- Add a host harness for sizing, headroom, overflow, growth, capacity, stride changes, latch gating, and ownership preservation.
- Keep this helper isolated from the original EFI producer; do not create the full alternate EFI application or call `ExitBootServices` in this task.
- Preserve protocol v3, v4 validation-only, and the current PMM reclamation policy.

**Owner action after implementation:** run the dedicated test harness in Debug and Release. The following task will integrate the prepared buffer with the actual firmware map/EBS retry sequence.


## 11E-5 implementation checkpoint — owner validation pending

Added:
- `EFI-Alt/MapBufferPreparation.h/.c`
- `Tests/MapBufferPreparationValidation/MapBufferPreparationValidation.c`
- `Tests/MapBufferPreparationValidation/MapBufferPreparationValidation.vcxproj`
- `Tests/MapBufferPreparationValidation/Run-MapBufferPreparationValidation.cmd`

The pure planner calculates descriptor count with ceiling division, adds mandatory nonzero descriptor headroom, checks all additions/multiplications, and rounds capacity to whole 4 KiB pages. The ownership record adopts a caller-allocated page range, validates its alignment/extent and plan capacity, and records the fixed capacity and descriptor stride.

The caller performs actual UEFI allocation and release. The helper exposes pre-latch replacement/release eligibility, rejects changed descriptor stride and insufficient returned map capacity, freezes the owned buffer through a monotonic EBS-attempt latch, and clears ownership only after the caller confirms successful release. It makes no firmware calls and does not allocate or free memory.

The host harness covers descriptor sizing/ceiling, mandatory headroom, page rounding, arithmetic overflow, growth planning, invalid stride, undersized capacity, stable retry use, post-latch replacement/release denial, and ownership preservation.

**Owner action:** run:
```bat
Tests\\MapBufferPreparationValidation\\Run-MapBufferPreparationValidation.cmd Debug
Tests\\MapBufferPreparationValidation\\Run-MapBufferPreparationValidation.cmd Release
```
11E-5 remains open until both configurations pass.

**Boundary:** this validates planning and ownership policy, not actual UEFI allocation or live firmware map/EBS ordering. The future producer must allocate the planned pages before the latch, preserve the exact buffer address/capacity through all retries, and coordinate this buffer freeze with the 11E-4 attempt-state transition.


## Closed task — 11E-5: Pre-EBS Memory-Map Buffer Preparation

Owner reported that both Debug and Release runs passed for `Tests/MapBufferPreparationValidation/Run-MapBufferPreparationValidation.cmd`.

The `MapBufferPreparation` planner and ownership-policy helper are owner-validated. Coverage includes descriptor-count ceiling division, mandatory growth headroom, page rounding, checked-arithmetic failures, larger replacement planning, malformed/changed descriptor stride, insufficient capacity, stable-buffer retry behavior, post-latch replacement/release denial, and ownership preservation.

**Boundary:** this helper does not call UEFI services and does not allocate or free pages. The eventual producer still needs a real UEFI allocation/ownership wrapper. The caller must initialize the ownership record before adoption, allocate the planned page count before the EBS latch, and keep the adopted buffer address/capacity unchanged through retries.

## Current task — 11E-6: UEFI Map-Buffer Allocation and Growth Wrapper

Implement the real UEFI page-allocation layer around the now-validated 11E-5 planner and ownership policy. Keep it isolated from the original EFI producer; do not create the full alternate EFI application or live EBS loop in this task.

Required behavior:
- Allocate the exact planned number of contiguous `EfiLoaderData` pages with a bounded `AllocateMaxAddress` request. Validate the complete returned extent with checked arithmetic and the applicable physical-address/lower-canonical limits.
- Initialize the ownership record and adopt the allocation through the 11E-5 helper. Zero the complete allocation before publishing it to the caller.
- On malformed returned extents or failed adoption, attempt pre-latch rollback with `FreePages`; preserve exact ownership metadata if rollback fails.
- Support pre-latch growth transactionally: allocate and validate the replacement first, ensure it is usable, then transfer ownership and release the old allocation. Never discard the old valid buffer before replacement is secured. Define rollback behavior for every failure point.
- Reject growth and release after the monotonic EBS-attempt latch. After the latch, only validate/use the same address and capacity; insufficient capacity must fail closed.
- Keep the wrapper's firmware calls explicit and narrowly scoped. The 11E-5 policy helper remains firmware-independent.
- Add mocked host coverage for allocation mode/type/count/ceiling, zeroing, malformed extents, adoption failure, successful and failed rollback, transactional growth, old-buffer ownership on failure, successful old-buffer release, and post-latch denial.
- Preserve protocol v3, v4 validation-only, the original EFI producer, and current PMM reclamation policy.

**Owner action after implementation:** run the dedicated wrapper harness in Debug and Release. Do not begin live `GetMemoryMap`/`ExitBootServices` orchestration until this wrapper is validated.


## 11E-6 implementation checkpoint — owner validated


Added:
- `EFI-Alt/MapBufferUefi.h/.c`
- `Tests/MapBufferUefiValidation/MapBufferUefiValidation.c`
- `Tests/MapBufferUefiValidation/MapBufferUefiValidation.vcxproj`
- `Tests/MapBufferUefiValidation/Run-MapBufferUefiValidation.cmd`

The UEFI wrapper uses the 11E-5 pure plan and ownership helper. It allocates the exact planned page count as bounded `EfiLoaderData` using `AllocateMaxAddress`, validates page alignment and the complete extent against the physical/lower-canonical limit and `UINTN` addressability, zeroes the allocation, and adopts it into the ownership record.

Pre-latch growth is transactional: it allocates and validates a replacement before releasing the old allocation. If releasing the old allocation fails, it rolls back the replacement and leaves the old buffer active. If that rollback also fails, the replacement's exact base/page ownership is retained in a separate pending-cleanup record; further growth and EBS-latch entry are denied until cleanup succeeds. Release handles pending cleanup and active ownership without discarding metadata after a failed `FreePages`.

The mocked harness covers exact allocation mode/type/count/ceiling, zeroing, valid map-buffer use, malformed returned extent, successful/failed rollback, transactional growth, old-buffer release failure, retained pending ownership, cleanup, allocation failure, and post-latch growth/release denial.

**Validation status: CLOSED.** Owner reported both Debug and Release runs passed for `Tests/MapBufferUefiValidation/Run-MapBufferUefiValidation.cmd`.

**Boundary:** this wrapper allocates and owns the buffer, but does not call `GetMemoryMap` or `ExitBootServices`. The original EFI producer remains untouched; v3 remains active, v4 remains validation-only, and PMM reclamation policy is unchanged.


## Task 11E-7 — Producer-side memory-map and EBS orchestration seam

Build a narrow, host-testable orchestration layer that composes the now-validated 11E-3 final-reservation gate, 11E-4 EBS attempt-state machine, 11E-5 map-buffer policy, and 11E-6 UEFI allocation wrapper. The goal is to prove call ordering and failure behavior before connecting the sequence to a real EFI application.

Required behavior:
- Use an explicit firmware-operation interface for `GetMemoryMap` and `ExitBootServices`; keep the policy/orchestration core independently testable with mocks.
- Before the first EBS attempt, require a prepared, owned map buffer and all other allocations/reservations to be complete. No allocation, logging, console output, or unrelated Boot Services calls may occur after the first-attempt latch.
- For each successful map acquisition, validate the exact returned byte count/descriptor stride, run the combined final-reservation gate against that exact snapshot, record its map key, and only then authorize an EBS attempt.
- Pass the immediately preceding successful map key to EBS. On `EFI_INVALID_PARAMETER`, invalidate the snapshot and allow only a fresh map/validation/retry cycle using the same fixed buffer. Never grow or replace the buffer after the latch.
- Treat success as terminal Exited; treat all other EBS errors as terminal failure. If map capacity or reservation validation fails, fail closed without calling EBS.
- Make firmware call ordering observable in tests. Assert that the post-latch call trace contains only `GetMemoryMap` and `ExitBootServices`, and that no allocation/free or other Boot Services operation occurs.
- Test stale map keys, repeated stale-key retries, malformed map results, descriptor-stride changes, missing arena/store reservations, insufficient capacity, non-retryable EBS errors, success terminality, and ownership preservation.
- Do not modify the original EFI producer, v3 ABI, v4 activation, or PMM reclamation policy. Do not yet add the full alternate EFI application or claim firmware/runtime validation.

**Owner validation:** Debug and Release host harness runs are required before closing 11E-7. A later integration task will connect the validated seam to the isolated EFI-Alt application.


## 11E-7 implementation checkpoint — owner validation pending

Added:
- `EFI-Alt/EbsOrchestration.h/.c`
- `Tests/EbsOrchestrationValidation/EbsOrchestrationValidation.c`
- `Tests/EbsOrchestrationValidation/EbsOrchestrationValidation.vcxproj`
- `Tests/EbsOrchestrationValidation/Run-EbsOrchestrationValidation.cmd`

The orchestration core accepts only two firmware callbacks: `GetMemoryMap` and `ExitBootServices`. It has no Boot Services table, allocator, logger, console, or generic firmware-call escape hatch. It composes the 11E-3 combined reservation proof, the 11E-4 attempt-state machine, and the 11E-5/11E-6 map-buffer validation/freeze helpers.

For every snapshot it validates the returned byte count and exact prepared descriptor stride, requires the known EFI memory-descriptor version, verifies the arena and external table-store reservations against the same snapshot, and independently verifies that the map buffer itself is fully covered by exactly one `EfiLoaderData` descriptor. The map buffer must also be disjoint from the other two allocations.

Immediately before the first EBS call, the orchestration sets the map-buffer's monotonic freeze and begins the EBS state-machine attempt with that snapshot's exact map key. If EBS returns `EFI_INVALID_PARAMETER`, the state machine invalidates the old snapshot and the next iteration obtains and validates a fresh map using the same buffer address and capacity. All other EBS errors are terminal. Retry count is explicitly bounded; capacity, version, stride, or reservation failures fail closed without calling EBS.

The host harness covers repeated stale-key retries, exact map-key pairing, stable buffer identity/capacity, post-latch operation trace restriction, retry exhaustion, insufficient capacity, descriptor version/stride errors, missing/wrong-type arena/store/map-buffer reservations, non-retryable EBS errors, and pending-cleanup precondition rejection.

**Validation status: CLOSED.** Owner reported that both Debug and Release runs passed for `Tests/EbsOrchestrationValidation/Run-EbsOrchestrationValidation.cmd`. The mocked orchestration harness validates bounded stale-key retries, exact map-key/snapshot pairing, fixed buffer identity/capacity, strict GetMemoryMap/ExitBootServices operation ordering, all three required reservations, malformed map rejection, retry exhaustion, and terminal error paths.

**Boundary:** this is a mocked host-side orchestration proof, not a live firmware test. It does not add an EFI application, invoke the real firmware service table, change protocol v3, activate v4, or alter PMM reclamation. The original EFI producer remains untouched.


## 11F-1 — Isolated EFI-Alt application and build boundary

Added:
- `EFI-Alt/WinOS-AltEFI.vcxproj`
- `EFI-Alt/main.c`
- `Build-AltEFI.cmd`

The project is standalone and does not import `WinOS.default.props`, `WinOS.props`, or `WinOS.DebugFlags.props`. It explicitly configures the EDK-II include/library roots, uses separate `Build/AltEFI/Out/` and `Build/AltEFI/Obj/` directories, targets an EFI Application with the EDK-II `EfiMain` entry shim, and has no post-build action that writes to the existing default EFI path.

The build script:
- Requires the existing default `Build/VirtualDrive/EFI/BOOT/BOOTX64.EFI` artifact to exist.
- Locates the installed Visual Studio MSBuild through `vswhere`.
- Builds only the isolated EFI-Alt project for the requested Debug or Release x64 configuration.
- Packages the output only at `Build/AltEFI/Package/EFI/WinOSAlt/BOOTX64.EFI`.
- Computes the default EFI SHA-256 before and after the build and fails if it changes.

The initial `UefiMain` is intentionally a fail-closed scaffold returning `EFI_UNSUPPORTED`. No producer components are wired into the entry point yet. The project is not added to `WinOS.sln`, and no default boot path, current EFI source, kernel source, protocol v3 layout, v4 activation, or PMM reclamation policy is changed.

**First-link correction:** the owner's initial Debug build compiled but failed at link time because the standalone project omitted EDK-II glue/debug library instances and the application revision symbol. The isolated project now explicitly links `GlueLib.lib`, `BaseDebugPrintErrorLevelLib.lib`, `BasePrintLib.lib`, and `UefiDebugLibConOut.lib` in addition to its original minimal dependencies; `EFI-Alt/main.c` defines `_gUefiDriverRevision = 0`, matching the existing EFI application's explicit metadata definition. These are explicit project/source dependencies, not an import of `WinOS.props`. The fix is committed, but Debug and Release relinks remain owner-pending.

**Owner validation pending.** Run:
```bat
Build-AltEFI.cmd Debug
Build-AltEFI.cmd Release
```
Both must build successfully and report an unchanged default EFI SHA-256. Also retain the alternate artifact hashes/output paths. This validates only the isolated application build boundary, not boot behavior.

**Next after validation:** 11F-2 will connect the independently implemented owned transition-stack allocation and tested one-way stack trampoline to this application, with stack-usage analysis still required before producer review.


**Second-link correction:** the owner's next Debug link exposed the remaining standalone EDK-II glue dependencies. The working EFI project's explicit library set includes `UefiDevicePathLibDevicePathProtocol.lib` and `UefiHiiServicesLib.lib`; EFI-Alt now links those two instances without importing the shared property sheets. The existing EFI application also defines `gEfiCallerBaseName` and `UefiUnload`, which the selected `GlueLib`/debug library objects reference, so EFI-Alt now defines its own `gEfiCallerBaseName = "WinOS-AltEFI"` and a minimal successful `UefiUnload`. The original EFI source and project remain unchanged. These fixes are committed; Debug and Release relinks are still owner-pending.


**Third-link correction:** after the unresolved EDK-II symbols were addressed, the Debug link reached the EFI subsystem checks and failed because MSVC enabled `/DYNAMICBASE`, which is incompatible with `/SUBSYSTEM:EFI_APPLICATION`. EFI-Alt now explicitly sets `RandomizedBaseAddress` to `false`, requesting `/DYNAMICBASE:NO` for the EFI application. This is scoped to the isolated EFI-Alt project; the original EFI project is unchanged. Debug and Release relinks remain owner-pending.


**Fourth-link correction:** the next Debug link rejected `/NXCOMPAT` as incompatible with `/SUBSYSTEM:EFI_APPLICATION`. EFI-Alt now sets the Visual C++ linker `DataExecutionPrevention` property to `false`, requesting `/NXCOMPAT:NO` for this isolated EFI application. This is separate from CPU page-level NX enforcement configured by the boot producer and does not change kernel memory permissions. Debug and Release relinks remain owner-pending.


## 11F-1 — Isolated EFI-Alt application and build boundary

**Status: CLOSED — owner-validated.** The owner reports successful Debug and Release builds through `Build-AltEFI.cmd`. Both runs preserved the local default EFI artifact SHA-256 exactly:

```text
8B3FCD38099EB1B224947091EFCE8D3CE00AA938882947D0C659232D380C83C
```

Both runs produced the same alternate EFI SHA-256:

```text
49E38B32D4B04793A0D0265E89AE3DB5311B5BB68F33FC035275E0B87FAD7A56
```

The Debug link emitted LNK4281 for the explicit zero image base; this is a warning, not a failed build. Do not change the image base solely to silence it without checking the firmware image-loading and relocation assumptions. The application remains an entry-point scaffold returning `EFI_UNSUPPORTED`; no boot behavior is claimed.

## 11F-2 — Owned transition stack integration (next bounded task)

**Objective:** wire the already-tested transition-stack allocator and one-way assembly trampoline into the isolated EFI-Alt application, without beginning full producer orchestration.

Scope:
- Compile/link `TransitionStack.c` and `TransitionStack.asm` into the isolated project only.
- In `UefiMain`, allocate and validate the 66-page transition-stack allocation before switching; keep the allocation descriptor in persistent producer storage that remains valid after the switch.
- Enter a small non-returning continuation on the 256 KiB usable stack. The continuation must be a deliberate placeholder that reports/records a bounded integration result without attempting memory-map finalization or ExitBootServices yet; returning from it must remain impossible by contract.
- Ensure the allocation remains live and do not free it after switching. The guard pages remain reserved but are not mapped by any producer page tables at this stage (none are installed yet).
- Review the generated assembly/disassembly for the trampoline and the actual call path. Confirm the Microsoft x64 call-site alignment and shadow-space behavior, plus nonvolatile-register preservation requirements. Do not infer that the standalone trampoline harness alone proves the integrated compiler-generated call path.
- Keep the original EFI project/artifact, kernel, v3 protocol, and default boot path untouched.

Acceptance: isolated Debug and Release builds pass; the existing default EFI SHA-256 remains unchanged; the owner runs the alternate image in the disposable QEMU/OVMF test setup and reports that the continuation is reached on the owned stack. This task does not authorize ExitBootServices, CR3 installation, page-table publication, or kernel entry.

**Explicit blocker carried forward:** record compiler stack-usage/call-graph analysis for the complete eventual pre-EBS path before producer integration review. The design requires measured/derived reachable stack use no greater than 128 KiB within the 256 KiB usable stack (or a larger stack at least twice the measured maximum, page-rounded). 11F-2's placeholder-only path does not close that later measurement gate.


## 11F-2 — Owned transition-stack integration (builds passed; runtime pending)

Implemented in the isolated EFI-Alt application:
- The project now compiles `TransitionStack.c` and includes `TransitionStack.asm` through the Visual Studio MASM build customizations.
- `UefiMain` allocates and validates the existing 66-page `EfiLoaderData` transition-stack allocation.
- The allocation descriptor and old-firmware-RSP output slot have static lifetime; the trampoline does not retain a pointer into the expired `UefiMain` frame.
- The one-way trampoline enters a terminal placeholder continuation. The continuation checks a local stack address against the declared 256 KiB usable interval and prints either `OWNED TRANSITION STACK REACHED` or a validation-failure marker through UEFI ConOut, then halts.
- No memory-map finalization, ExitBootServices call, page-table installation, CR3 write, or kernel entry is performed.

**Owner action:** build Debug and Release with `Build-AltEFI.cmd`; preserve and report the default EFI SHA-256. If both build, launch the alternate image only in the disposable QEMU/OVMF test setup and report the exact continuation marker. Do not launch on physical hardware. The terminal continuation intentionally leaves the allocated stack reserved until the VM is discarded.

**Review boundary:** the standalone trampoline harness remains a separate prior test; this integration still requires inspection of the linked disassembly and owner runtime evidence. The full pre-EBS compiler stack-usage/call-graph budget remains an outstanding later acceptance gate.


**Owner build result:** Debug and Release builds both succeeded. The owner reports the default EFI SHA-256 remained identical before/after each build:

```text
8B3F6CD38099EB1B224947091EFCE8D3CE00AA938882947D0C659232D380C83C
```

Both builds produced alternate EFI SHA-256:

```text
115A9ADA33CD6A22537209066DA91DB9FA81907517CD0A9452861122B494B0A5
```

Debug emitted the existing LNK4281 zero-image-base warning; Release emitted no warnings. This is build validation only. The build script's old scaffold note was stale and has been updated. Runtime validation on disposable QEMU/OVMF and linked-disassembly inspection remain open.

## 11F-2 address-safety follow-up — owner validation pending

The integrated transition-stack allocator now requires the exclusive physical-address limit from a validated WINOS_ALT_CPU_STATE snapshot. UefiMain calls WinOSAltCpuReadAndValidate before allocation and fails closed if the CPU/paging policy is unsupported.

The allocator now:
- Uses AllocateMaxAddress with EfiLoaderData and exactly 66 contiguous pages.
- Caps the effective exclusive limit at the lower-canonical boundary 0x0000800000000000, then passes the UEFI-inclusive upper bound effective_limit - 1. The returned base and complete 66-page extent are independently validated.
- Checks the complete allocation extent, not only its base, against both the CPU physical-address limit and lower-canonical boundary.
- Records the validated CPU physical-address limit and requires the allocation-ownership flag during normal descriptor validation.
- Preserves the exact returned base/page count if rollback after a malformed firmware result fails; WinOSAltReleaseTransitionStack can retry that cleanup without losing ownership metadata.
- Leaves the original EFI producer, kernel, v3 ABI, v4 validation-only policy, and default boot path unchanged.

Added mocked host validation:
- Tests/TransitionStackValidation/TransitionStackValidation.c
- Tests/TransitionStackValidation/TransitionStackValidation.vcxproj
- Tests/TransitionStackValidation/Run-TransitionStackValidation.cmd

Coverage includes allocation mode/type/count/ceiling, the minimum supported physical limit, the lower-canonical boundary, misaligned and out-of-range firmware results, rollback success/failure, retained ownership and explicit cleanup, invalid physical limits, and null inputs.

**Owner action:** run:
```bat
Tests\TransitionStackValidation\Run-TransitionStackValidation.cmd
Build-AltEFI.cmd Debug
Build-AltEFI.cmd Release
```
Both test configurations and both isolated EFI builds must pass. Confirm the default EFI SHA-256 remains unchanged. Then run the alternate image only in the disposable QEMU/OVMF setup and confirm the exact marker WinOS-AltEFI: OWNED TRANSITION STACK REACHED. Do not launch on physical hardware.

**Still open after this checkpoint:** the complete pre-EBS compiler stack-usage/call-graph budget (maximum 128 KiB for the current 256 KiB usable stack, or increase the allocation to at least twice the measured maximum), final-map ownership proof for all 66 pages, and later page-table verification that only the 64 usable pages are mapped RW/NX while both guard pages remain unmapped. No EBS call, CR3 write, page-table publication, or kernel entry is authorized by this task.
## 11F-2 next gate — compiler stack-frame inventory

Owner reported the 11F-2 address-safety test/build/QEMU checkpoint succeeded. The next bounded review is to inventory compiler-generated stack frames for both Debug and Release before changing the transition-stack size or integrating EBS.

EFI-Alt's isolated project now emits MSVC compiler listings (assembly + source) into each configuration's intermediate directory and a linker map into each configuration's output directory. This is evidence collection only; it does not change runtime behavior, the stack size, or the default EFI build.

Owner action:
1. Run `Build-AltEFI.cmd Debug` and `Build-AltEFI.cmd Release` again.
2. Preserve `Build/AltEFI/Obj/x64/Debug/` and `Build/AltEFI/Obj/x64/Release/` compiler listing files (`*.cod`).
3. Preserve `Build/AltEFI/Out/x64/Debug/WinOS-AltEFI.map` and `Build/AltEFI/Out/x64/Release/WinOS-AltEFI.map`.
4. Upload the listings and maps (or a zip containing only those files) for review.

Review will identify each compiler-generated frame size, construct the reachable call graph for the transition-stack continuation, and distinguish code in the EFI image from opaque firmware protocol calls. The current continuation calls firmware `ConOut->OutputString`; its implementation is not linked into EFI-Alt, so compiler listings alone cannot establish its stack consumption. The audit must keep that external call explicitly unbounded unless separately measured on the relevant firmware or removed from the final pre-EBS path.

Acceptance remains <=128 KiB measured/derived reachable stack use within the current 256 KiB usable stack, or an allocation at least twice the measured maximum (page-rounded). Debug and Release are reviewed separately. This inventory is provisional for the current placeholder path; the full budget must be repeated after the actual pre-EBS producer call path is integrated. No EBS call, CR3 write, page-table publication, or kernel entry is authorized by this gate.

## 11F-2 stack-return refinement — implementation committed; owner validation pending

The transition-stack continuation no longer calls UEFI ConOut. It performs only a bounded stack-local-address check against the persistent transition-stack descriptor and returns `EFI_SUCCESS` or `EFI_COMPROMISED_DATA`.

The assembly trampoline now:
- Saves the original firmware RSP in the persistent descriptor.
- Switches to the aligned owned stack.
- Reserves 64 bytes: 32 bytes of Microsoft x64 shadow space plus a private saved-RSP slot outside that shadow area.
- Calls the continuation with the normal x64 ABI alignment.
- Restores the exact original firmware RSP and returns the continuation's EFI_STATUS.

`UefiMain` performs the success/failure ConOut call only after the trampoline has restored the firmware stack. The 66-page allocation remains owned and live; no EBS, CR3 write, page-table publication, or kernel entry is introduced.

**Owner validation completed:** build Debug and Release with `Build-AltEFI.cmd`, confirm the default EFI SHA-256 remains unchanged, then run the alternate EFI only in the disposable QEMU/OVMF setup. Confirm the exact marker `WinOS-AltEFI: OWNED TRANSITION STACK REACHED`. Upload the refreshed Debug/Release `.cod` listings and map files so the changed continuation/trampoline path can be re-audited. Do not use physical hardware.

**Stack-budget boundary:** this removes the opaque firmware console call from the transition-stack call path. It does not close the eventual pre-EBS 128 KiB stack-budget gate; that full call graph must be measured again after real pre-EBS orchestration is integrated.


## AllocateMaxAddress ceiling correction — owner validation required

Repository review found that the transition-stack allocator had been passing `effective_limit - allocation_size` as its `AllocateMaxAddress` input. That is unnecessarily restrictive and misstates the UEFI contract: the input is the inclusive upper bound for the complete allocated range, not the maximum allocation base. The bootstrap arena, external table store, map buffer, and PE loader already use the correct `effective_limit - 1` convention.

Corrected `EFI-Alt/TransitionStack.c` to pass `effective_limit - 1`, while retaining independent checks that the returned base is aligned and the entire allocation ends at or below the exclusive limit. Updated `Tests/TransitionStackValidation` to assert the exact inclusive ceiling.

**Owner validation required:** rerun `Tests\\TransitionStackValidation\\Run-TransitionStackValidation.cmd`, then `Build-AltEFI.cmd Debug` and `Build-AltEFI.cmd Release`, verify the default EFI hash is unchanged, and rerun the disposable QEMU/OVMF transition-stack test. This correction changes only the requested maximum ceiling; it does not change the 66-page layout or stack-switch ABI.


## 11F-3G — bootstrap arena allocation and bitmap-coverage validation

**Status: CLOSED — owner-validated.** Owner reported the Debug and Release BootstrapArenaSizingValidation and MemoryMapSizingValidation harnesses passed, both EFI-Alt configurations built, and disposable QEMU reached:

`WinOS-AltEFI: BOOTSTRAP ARENA ALLOCATED; BITMAP COVERAGE VERIFIED`

## 11F-3H — external table store and page-table hierarchy

Implemented on `main`; owner validation pending.

- Added the external table-store allocator to EFI-Alt. Its inventory is caller-owned persistent producer storage; the external table pages remain a separate allocation from the bootstrap arena.
- After allocating the external store, EFI-Alt refreshes the memory map and verifies the arena and complete external store against that same snapshot. It rechecks bitmap coverage after the refreshed map.- Selects bootstrap pool page zero as the producer PML4 root.
- Builds the four-level, 4 KiB-leaf hierarchy from the combined producer/kernel/transition-stack mapping plan using recursive slot 509. The root remains in the bootstrap pool; all non-root tables come from the external store.
- Independently verifies the completed hierarchy, including exact translations and permissions, table-page ownership/accounting, unused reserve pages, and both unmapped transition-stack guard pages.
- On pre-EBS failure, the external store is released before the bootstrap arena. On success both allocations remain owned.
- No CR3 write, ExitBootServices call, protocol-v3 change, v4 activation, or kernel entry is introduced.
- The isolated EFI-Alt project now compiles the root selector, external-store allocator, page-table builder, and independent verifier.

**Owner validation:** build Debug and Release with `Build-AltEFI.cmd`, verify the default EFI SHA-256 remains unchanged, then run `Run-AltEFI-QEMU.cmd` in the disposable QEMU/OVMF setup. Expected marker:

`WinOS-AltEFI: PAGE-TABLE HIERARCHY BUILT AND VERIFIED`

Reply only `pass` or `failed`. If failed, the displayed `MAPPING PLAN FAILED AT` stage is enough to start diagnosis.

**Boundary:** this validates construction and independent verification before handoff. It does not authorize CR3 activation, EBS, or kernel entry.


## 11F-3I-1 — final no-grow memory-map and page-table proof

Implemented on `main`; owner validation pending.

- The source-file buffer is released before the final map snapshot. The final `GetMemoryMap` call uses the already-owned map buffer and has no growth path; insufficient capacity fails closed. The producer performs no further allocations after this snapshot. The later EBS orchestration must reacquire its own map key and repeat reservation checks immediately before EBS.
- The final snapshot is validated for descriptor stride/version, physical extents, overlap, and bitmap coverage.
- A combined reservation proof validates the bootstrap arena and external table store, then validates the complete map-buffer allocation, transition-stack allocation, kernel PE allocation, and EFI-Alt producer image allocation against exactly one descriptor of the expected UEFI memory type each.
- Owned extents are checked for pairwise overlap and for overlap with the arena/external store.
- The page-table hierarchy is independently walked again after the final snapshot, including the transition-stack guard-page restrictions and table ownership accounting.
- No CR3 write, ExitBootServices attempt, protocol change, or kernel entry is made.
- Added adversarial coverage to `EbsOrchestrationValidation` for correct typed reservations, wrong type, missing reservation, partial coverage, and overlapping ownership records.

**Owner validation:** run `Tests\\EbsOrchestrationValidation\\Run-EbsOrchestrationValidation.cmd Debug` and `... Release`, then build `Build-AltEFI.cmd Debug` and `... Release`, verify the default EFI SHA-256, and run `Run-AltEFI-QEMU.cmd`. Expected marker: `WinOS-AltEFI: FINAL HANDOFF MEMORY MAP AND PAGE TABLES VERIFIED`.

**Remaining in 11F-3I:** inspect linked Debug/Release disassembly and map/listing evidence for the complete owned-stack pre-EBS call path. The 128 KiB stack budget is not closed by source-level estimates alone.
## 11F-3I-2 — owned-stack budget evidence

**Status: CLOSED — owner-validated in disposable QEMU/OVMF.**

- Reviewed refreshed linked Debug and Release disassembly for the full internal pre-EBS continuation path. The largest individual internal frames are approximately 4.9 KiB; the deepest known internal call path is approximately 10 KiB in Debug and 9.3 KiB in Release, including the trampoline reservation and call return addresses.
- Added a runtime stack watermark to `EFI-Alt/main.c`. The 256 KiB usable transition stack is patterned before the trampoline switch and scanned after the trampoline restores the firmware RSP. The measured high-water use must not exceed 128 KiB or the application fails closed.
- Owner reports Debug and Release builds and disposable QEMU/OVMF runs passed with the new gate.
- The runtime watermark includes writes made by firmware routines invoked from the continuation, so it supplements the application disassembly where those routines are opaque. It is a measurement of observed runs, not a universal proof of worst-case firmware stack use.
- No CR3 activation, ExitBootServices attempt, protocol change, or kernel entry was introduced.

**Next:** 11F-3J — final ExitBootServices orchestration integration and audit. Before the first EBS attempt, freeze all producer allocations and validate the final snapshot. After the monotonic attempt latch is set, no allocation, free, console I/O, or other Boot Services call is permitted; only the specified memory-map/EBS retry sequence may execute. CR3 activation and kernel entry remain separate later gates.
## 11F-3J-1 — live ExitBootServices orchestration wiring

**Status: CLOSED — owner-validated.**

- Linked the existing `EbsAttemptState.c` and `EbsOrchestration.c` into the isolated EFI-Alt application.
- Connected the real `BootServices->GetMemoryMap` and `BootServices->ExitBootServices` function pointers to the bounded orchestration loop.
- Added a producer-only snapshot-validation callback. On every initial attempt and stale-key retry it revalidates memory-map sizing/bitmap coverage, the complete owned allocations (map buffer, transition stack, kernel image, producer image), and the page-table hierarchy including unmapped stack guards.
- The callback is constrained to producer-side validation: no firmware calls, allocation, freeing, or logging.
- The same preallocated map buffer is reused for all retries. Its monotonic EBS-attempt latch is set immediately before the first ExitBootServices call.
- If any EBS attempt occurs, the continuation never returns to UefiMain. Success and terminal failure both remain on the owned transition stack; no firmware-stack cleanup or console path is reachable after the latch.
- Stack high-water is checked inside the live snapshot-validation callback while the orchestration frames are active, before each EBS attempt.
- Extended `EbsOrchestrationValidation` to verify the full validator runs for every snapshot, blocks an initial EBS attempt on validation failure, and blocks retry after a stale key when the refreshed snapshot fails.
- No CR3 write, kernel entry, v3 protocol change, or v4 activation is introduced.

**Owner validation required:**
```bat
Tests\\EbsOrchestrationValidation\\Run-EbsOrchestrationValidation.cmd Debug
Tests\\EbsOrchestrationValidation\\Run-EbsOrchestrationValidation.cmd Release
Build-AltEFI.cmd Debug
Build-AltEFI.cmd Release
```
Both validation harness configurations and both EFI-Alt builds must pass. Confirm the default EFI SHA-256 remains unchanged. Do not launch on physical hardware.

**Runtime boundary:** after a successful EBS call, EFI-Alt deliberately remains in a non-returning owned-stack checkpoint because CR3 activation and kernel entry are not yet part of this task. A stale-key retry or terminal EBS failure also remains fail-closed on the owned stack. QEMU runtime acceptance remains open and needs a dedicated observable checkpoint before it can be claimed; build and host-harness validation alone do not prove live firmware EBS success.

**Next:** 11F-3J-2 — add a minimal post-EBS QEMU diagnostic checkpoint that does not call UEFI services, then verify the real EBS transition in the disposable AltEFI QEMU image. Do not switch CR3 or enter the kernel in this subtask.
## 11F-3J-2 — post-EBS diagnostic checkpoint

**Status: CLOSED — owner-validated in disposable QEMU/OVMF.**

- Added a minimal MSVC `__outbyte` debug-conduit writer using QEMU debugcon port `0xE9`. It performs direct port I/O only and does not call UEFI or another firmware service.
- After the live EBS orchestration returns with `WinOSAltEbsOutcomeExited`, EFI-Alt emits `WINOS_ALT_EBS_SUCCESS: BOOT_SERVICES_EXITED` to the configured debugcon, then halts on the owned transition stack.
- A terminal failure after the irreversible attempt latch emits `WINOS_ALT_EBS_TERMINAL_FAILURE`, then halts on the owned stack. Pre-attempt validation failures retain the existing firmware-stack cleanup/console path.
- Updated `Run-AltEFI-QEMU.cmd` to point out `Build\\AltEFI\\QemuRun\\kernel-debug.log`; QEMU already routes debugcon port `0xE9` to this file.
- Tightened the orchestration latch order: mark the monotonic EBS attempt state first, then freeze the map-buffer allocation record, then invoke ExitBootServices. If buffer-latch recording unexpectedly fails after the attempt state is committed, the caller still remains fail-closed and cannot return to UefiMain.
- No CR3 switch, page-table activation, kernel entry, protocol-v3 change, or v4 activation.

**Owner validation completed:**
```bat
Tests\\EbsOrchestrationValidation\\Run-EbsOrchestrationValidation.cmd Debug
Tests\\EbsOrchestrationValidation\\Run-EbsOrchestrationValidation.cmd Release
Build-AltEFI.cmd Debug
Build-AltEFI.cmd Release
Run-AltEFI-QEMU.cmd
```
Confirm the default EFI SHA-256 remains unchanged. Run only in the disposable QEMU/OVMF environment. After the VM halts, close QEMU and inspect `Build\\AltEFI\\QemuRun\\kernel-debug.log`.

**Success criterion:** the log contains `WINOS_ALT_EBS_SUCCESS: BOOT_SERVICES_EXITED`.

**Failure criterion:** the log contains `WINOS_ALT_EBS_TERMINAL_FAILURE`, or no success marker appears. Do not infer success merely from a frozen VM; report the marker/log result. Do not launch on physical hardware.

**Owner result:** the QEMU debugcon log contained `WINOS_ALT_EBS_SUCCESS: BOOT_SERVICES_EXITED`. This confirms the live EFI-Alt ExitBootServices path succeeded under the tested QEMU/OVMF configuration. It does not yet prove CR3 activation or kernel entry; those remain separate gates.

**Next:** 11F-3K — independently audit the post-EBS execution boundary and prepare a controlled kernel-entry design. Do not switch CR3 or enter the kernel until the audit and explicit task gate are complete.


## 11F-3K — post-EBS execution-boundary audit

**Status: CLOSED — source audit complete; kernel-entry implementation remains blocked.**

- Audited the live EBS orchestration, monotonic attempt latch, stale-key retry, snapshot validator, post-success QEMU debugcon marker, and terminal halt path.
- Confirmed by source inspection that after EBS success the producer performs only direct QEMU debugcon port I/O and enters `CpuDeadLoop`; it does not call UEFI ConOut, Boot Services, Runtime Services, allocate, or free.
- Confirmed stale-key retries are limited to a fresh `GetMemoryMap`, producer-only snapshot validation, and another `ExitBootServices` call with the same frozen map buffer.
- Audited the existing v3 kernel entry envelope: RCX=boot-info pointer, RDX=root physical address, R8=kernel stack top, R9=recursive mapping index. KernelMain forwards these to KernelStartV2 without first dereferencing boot-info; KernelStartV2 installs CR3 and then validates the handoff.
- Identified a hard blocker: current EFI-Alt mapping plan includes kernel PE, producer PE, and usable transition stack, but not the full bootstrap arena identity mapping, boot-info, architecture state, final WinOS memory map, dedicated kernel stack, or framebuffer mapping/descriptor. The root PML4 lives in the bootstrap arena and must be identity-mapped as the kernel's trust anchor.
- Consequently, current page tables are a producer execution hierarchy, not a complete protocol-v3 kernel-handoff hierarchy. No CR3 switch or KernelMain call is safe yet.
- Added `docs/architecture/POST-EBS-EXECUTION-BOUNDARY-AUDIT.md` with the source findings, current ABI contract, missing prerequisites, and controlled handoff requirements.
- Protocol v3 remains active; v4 remains validation-only.

**Next:** 11F-3L — construct and validate the complete protocol-v3 handoff resources and mappings (metadata, final WinOS memory map, dedicated kernel stack, bootstrap arena, and framebuffer availability policy). This is preparation only; CR3 activation and kernel entry remain separately gated.


## 11F-3L-1 — protocol-v3 handoff resource layout planner

**Status: CLOSED — owner-validated.**

- Added `EFI-Alt/HandoffLayout.h/.c`, a pure checked planner for page-isolated v3 handoff resources.
- Plans one page each for `WINOS_BOOT_INFO` and `WINOS_BOOT_X86_64_STATE`.
- Derives memory-map array capacity from the already-owned EFI map buffer capacity and descriptor stride, then sizes a contiguous array of `WINOS_MEMORY_REGION` entries with checked multiplication and page rounding.
- Defines a dedicated kernel stack as 64 usable pages with one guard page at each end. The guards are reserved in the allocation but must remain absent from the page-table mapping plan.
- Uses checked addition for the aggregate allocation-page count. The planner allocates nothing and does not alter the current EBS path, mapping plan, CR3, or kernel entry.
- Added `Tests/HandoffLayoutValidation` with eleven assertions covering valid sizing, descriptor-capacity conversion, stack guard layout, aggregate page count, malformed descriptor sizes, insufficient map-buffer capacity, and null input.
- This is only the sizing contract. A subsequent subtask must implement failure-atomic UEFI allocation/cleanup, final-map reservation proof, metadata population, and mapping-plan integration before the hierarchy can be considered handoff-ready.

**Owner validation:** run:
```bat
Tests\HandoffLayoutValidation\Run-HandoffLayoutValidation.cmd Debug
Tests\HandoffLayoutValidation\Run-HandoffLayoutValidation.cmd Release
```
Both configurations must report zero failures. No QEMU run is required for this pure planner.


## 11F-3L-2 — UEFI handoff-resource allocation and cleanup wrapper

**Status: CLOSED — owner-validated.**

- Added `EFI-Alt/HandoffResources.h/.c`.
- Allocates four distinct contiguous `EfiLoaderData` extents: one boot-info page, one x86-64 architecture-state page, final `WINOS_MEMORY_REGION` storage sized from the planned EFI descriptor capacity, and a 66-page dedicated kernel stack (64 usable pages plus one guard reservation at each end).
- Uses `AllocateMaxAddress` with the inclusive upper bound derived from the validated exclusive CPU physical-address limit, then independently checks the complete returned extent against that limit and the lower canonical boundary.
- Clears allocations before use. Records exact ownership for every successful allocation. If firmware returns an invalid extent and rollback fails, ownership metadata is retained. Multi-allocation failure cleanup attempts every owned range and preserves any range whose `FreePages` call fails.
- Validates exact metadata/stack allocation shapes, arithmetic bounds, pairwise disjointness, and separation from caller-supplied existing producer allocations.
- Added `Tests/HandoffResourcesValidation` for range validation, forbidden overlap, exact guarded-stack shape, memory-map storage capacity, and failed/successful cleanup ownership semantics.
- Owner reported Debug/Release harnesses and EFI-Alt Debug/Release builds passed.

## 11F-3L-3 — final memory-map ownership integration

**Status: CLOSED — owner-validated.**

- EFI-Alt now allocates the four protocol-v3 handoff resources after the current producer page-table hierarchy has been built and verified, while still before the final no-grow memory-map snapshot.
- Allocation planning uses the owned EFI memory-map buffer capacity and descriptor stride. The new extents are checked against the map buffer, transition stack, kernel PE, producer PE, bootstrap arena, and external page-table store before allocation is accepted.
- Expanded the final preparation snapshot and every live EBS/retry snapshot to require exact typed descriptor coverage for all eight separately owned allocations: map buffer, transition stack, kernel image, producer image, boot info, architecture state, final WinOS memory-map storage, and dedicated kernel stack.
- Existing final-map validation also enforces pairwise disjointness and separation from the bootstrap arena and external table store. The handoff-resource validator is rerun in the EBS snapshot callback.
- Pre-EBS error cleanup releases the new allocations and preserves failure-atomic ownership behavior. The new resources are not yet added to the page-table mapping plan or populated with protocol-v3 metadata.
- No CR3 switch, kernel entry, or framebuffer policy change is included.

**Owner validation:** run:
```bat
Build-AltEFI.cmd Debug
Build-AltEFI.cmd Release
Run-AltEFI-QEMU.cmd
```
Verify the default EFI SHA-256 remains unchanged. In the disposable QEMU/OVMF log, confirm the existing `WINOS_ALT_EBS_SUCCESS: BOOT_SERVICES_EXITED` marker. Do not run on physical hardware. Reply `pass` or `failed`.

**Next:** 11F-3L-4 — add the bootstrap arena and handoff resources to the mapping inventory, retaining unmapped guard pages. Protocol-v3 metadata population and framebuffer availability remain later tasks.

- Added `EFI-Alt/HandoffResources.h/.c`.
- Allocates four distinct contiguous `EfiLoaderData` extents: one boot-info page, one x86-64 architecture-state page, final `WINOS_MEMORY_REGION` storage sized from the planned EFI descriptor capacity, and a 66-page dedicated kernel stack (64 usable pages plus one guard reservation at each end).
- Uses `AllocateMaxAddress` with the inclusive upper bound derived from the validated exclusive CPU physical-address limit, then independently checks the complete returned extent against that limit and the lower canonical boundary.
- Clears allocations before use. Records exact ownership for every successful allocation. If firmware returns an invalid extent and rollback fails, ownership metadata is retained. Multi-allocation failure cleanup attempts every owned range and preserves any range whose `FreePages` call fails.
- Validates exact metadata/stack allocation shapes, arithmetic bounds, pairwise disjointness, and separation from caller-supplied existing producer allocations.
- Added `Tests/HandoffResourcesValidation` for range validation, forbidden overlap, exact guarded-stack shape, memory-map storage capacity, and failed/successful cleanup ownership semantics.
- Added the source/header to the isolated EFI-Alt project. The wrapper is not yet wired into `main.c`; no mapping plan, final reservation proof, EBS, CR3, or kernel-entry behavior changes in this slice.
- Owner action:
  1. Run `Tests\\HandoffResourcesValidation\\Run-HandoffResourcesValidation.cmd Debug`.
  2. Run `Tests\\HandoffResourcesValidation\\Run-HandoffResourcesValidation.cmd Release`.
  3. Run `Build-AltEFI.cmd Debug` and `Build-AltEFI.cmd Release`.
  4. Report `pass` or `failed`.


## 11F-3L-4 — bootstrap arena and protocol-v3 handoff mapping inventory

**Status: IMPLEMENTED — owner validation pending.**

- Moved the four protocol-v3 handoff allocations ahead of bootstrap-arena sizing so their actual identity addresses and extents are present in the mapping inventory before page-table capacity is selected.
- Added identity RW/NX mappings for boot info, x86-64 architecture state, final WinOS memory-map storage, and the dedicated kernel stack's 64 usable pages. Both kernel-stack guard pages remain unmapped.
- Added one identity RW/NX mapping covering the complete bootstrap arena, including bitmap backing and the page-table pool/root. External page-table storage remains a separate allocation and is intentionally not added as an ordinary leaf mapping.
- Re-analyzes the full mapping inventory after the arena allocation, then checks the analyzed clone requirement fits the reserved bootstrap pool before building.
- Added a bounded 64-page extra reserve to both the bootstrap pool and external page-table store to absorb the additional handoff/arena mapping hierarchy. The external store still must provide at least the analyzer's required pages plus the greater of 25% or four pages. The builder and independent verifier now record and validate the actual allocated reserve rather than assuming the minimum-only capacity.
- Expanded independent verifier forbidden ranges to cover both transition-stack guards and both dedicated kernel-stack guards.
- Added a per-snapshot capacity gate proving the allocated final WinOS memory-map storage can hold every descriptor in the exact EFI snapshot, including EBS retries.
- Extended `PageTableBuilderValidation` to exercise an overprovisioned external table store and verify the additional pages remain unused reserve.
- No framebuffer mapping/descriptor, metadata population, CR3 switch, or kernel entry is included.

**Owner validation:** run:
```bat
Tests\PageTableBuilderValidation\Run-PageTableBuilderValidation.cmd
Build-AltEFI.cmd Debug
Build-AltEFI.cmd Release
Run-AltEFI-QEMU.cmd
```
The validation runner must pass in Debug and Release. Confirm the default EFI SHA-256 is unchanged and the disposable QEMU/OVMF log contains `WINOS_ALT_EBS_SUCCESS: BOOT_SERVICES_EXITED`. Do not run on physical hardware. **Owner result:** `pass`. The owner confirmed the validation runner, EFI-Alt Debug/Release builds, unchanged default EFI SHA-256, and the disposable QEMU/OVMF `WINOS_ALT_EBS_SUCCESS: BOOT_SERVICES_EXITED` marker.

**Next:** 11F-3L-5 — populate the protocol-v3 boot-info and architecture-state records, convert the exact EFI descriptor snapshot into the final WinOS memory-map array, and validate every handoff field against the mapped resources. Framebuffer policy remains a separate later slice; CR3 activation and kernel entry remain blocked.

## 11F-3L-5 — protocol-v3 metadata and final memory-map population

**Status: CLOSED — owner-validated.**

- Added `EFI-Alt/HandoffPopulation.h/.c` to translate the exact EFI memory-map snapshot into the v3 `WINOS_MEMORY_REGION[]` array. It preserves the existing v3 type policy: conventional memory is usable; Boot Services code/data are bootloader-reclaimable; ACPI reclaim memory, MMIO, unusable memory, and all other types retain their established classifications. Region `Reserved` and `Attributes` fields are zero.
- The population routine validates descriptor version/stride/extent/overlap, the allocated region-array capacity, the handoff resource shapes, the bootstrap arena layout, the selected root page, and the producer transition-stack extent before publishing metadata.
- It fills `WINOS_BOOT_INFO` with the v3 magic/version/header size, x86-64 architecture, memory-map pointer/count/stride, complete bootstrap-arena layout, and architecture-state reference. Framebuffer remains explicitly unavailable (all-zero fields and flags) in this slice.
- It fills `WINOS_BOOT_X86_64_STATE` with the selected root physical/virtual addresses, producer transition-stack range, 64-page usable kernel-stack range, recursive index 509, and zero flags. No v3 structure layout or ABI constant changed.
- `WinOSAltValidateEbsSnapshot` now populates the handoff from every exact snapshot immediately before its corresponding `ExitBootServices` attempt, including stale-key retries. The same snapshot is translated each time, so a retry cannot leave the memory-map array stale.
- Added an explicit mapping-inventory check for the boot-info page, architecture-state page, complete memory-map allocation, bootstrap arena, transition-stack usable range, and kernel-stack usable range. Each must have exactly one identity RW/NX mapping. Guard pages remain excluded by the existing independent verifier.
- Added `Tests/HandoffPopulationValidation` for descriptor-type translation, metadata fields, zeroed reserved fields, malformed/overlapping snapshots, insufficient capacities, invalid root and stack records, and framebuffer-unavailable policy.
- No framebuffer mapping, CR3 activation, kernel entry, v4 activation, or change to the original EFI producer is included.

**Owner validation completed:** the owner reported `pass` after running the Debug and Release handoff-population validation harnesses, EFI-Alt Debug and Release builds, and disposable QEMU. Both `WINOS_ALT_V3_HANDOFF_POPULATED: PROTOCOL_V3_READY` and `WINOS_ALT_EBS_SUCCESS: BOOT_SERVICES_EXITED` were confirmed, and the original EFI SHA-256 check remained unchanged.

## 11F-3M-1 — independent GOP discovery and framebuffer snapshot

**Status: CLOSED — owner-validated.**

- Added `EFI-Alt/GopSnapshot.h/.c`. The module independently locates the standard GOP protocol before ExitBootServices and copies the current mode into a persistent, firmware-pointer-free snapshot.
- The snapshot captures framebuffer physical base and byte span, horizontal/vertical resolution, pixels-per-scan-line, pixel format, and all four pixel masks.
- Validation accepts only RGB-reserved-8, BGR-reserved-8, and nonempty bit-mask formats supported by the current kernel. BLT-only and unknown formats fail closed.
- Checked arithmetic proves the pixel storage requirement fits the GOP framebuffer span. The complete framebuffer span is rounded to a page-sized mapping extent and checked against both the CPU physical-address limit and the lower canonical identity-mapping boundary.
- Integrated snapshot capture on the owned transition stack before final memory-map acquisition/EBS. No GOP protocol pointer is retained or used after EBS. A QEMU debugcon marker is emitted only after successful EBS.
- Added `Tests/FramebufferSnapshotValidation` for supported formats, BLT-only rejection, zero/unaligned base, dimensions/stride, undersized span, multiplication/rounding overflow, physical limit, and canonical identity limit.
- This slice does not yet add framebuffer page-table mappings, populate `WINOS_BOOT_INFO.Framebuffer`, or claim kernel-entry readiness. The original EFI producer and protocol-v3 ABI remain unchanged.

**Owner validation:** PASSED. The owner reports Debug and Release snapshot harnesses, EFI-Alt Debug and Release builds, QEMU/OVMF execution, the GOP snapshot marker, successful ExitBootServices marker, and unchanged original EFI SHA-256.


## 11F-3M-2 — framebuffer memory-map coverage, mapping-plan integration, and v3 descriptor population

**Status: CLOSED — owner Debug/Release host validation and integrated QEMU runtime passed; original EFI artifact hash reconciled on 2026-12-21.**

- Added `EFI-Alt/FramebufferMap.h/.c`. The validator proves the complete page-rounded GOP framebuffer extent is covered by one or more `EfiMemoryMappedIO` descriptors in the exact EFI memory-map snapshot.
- The validator rejects gaps, invalid/overflowing descriptors, non-MMIO overlaps, and page overlap with any supplied independently owned producer range.
- Wired the proof into the EBS snapshot callback. Each initial attempt and stale-key retry rechecks the framebuffer against that exact snapshot and against the map buffer, transition stack, kernel image, producer image, boot-info, architecture state, memory-map storage, kernel stack, bootstrap arena, and external page-table store.
- Added a dedicated identity mapping for the page-rounded framebuffer extent with `PRESENT | WRITABLE | NX | PCD`. PCD matches the existing EFI producer and the kernel's pre-VMM framebuffer contract; PWT is not set.
- Extended the independent mapping inventory check to require exactly one framebuffer mapping with those flags. The page-table builder/verifier therefore checks the actual hierarchy against the framebuffer range and cache policy.
- Extended protocol-v3 population to fill physical/virtual address, byte size, dimensions, pixel stride, pixel format, masks, and `PRESENT | MAPPED | WRITABLE` flags from the validated GOP snapshot. The public v3 ABI is unchanged.
- Added `Tests/FramebufferMapValidation` for exact/containing/adjacent MMIO coverage, missing extent, wrong descriptor type, forbidden-range overlap and adjacency, and invalid map/snapshot input. Updated `HandoffPopulationValidation` to assert the populated framebuffer descriptor.
- Owner-reported Debug and Release runs passed for both `FramebufferMapValidation` and `HandoffPopulationValidation`, each with zero failures.
- The subsequent integrated EFI-Alt QEMU serial run reached kernel entry, PMM/VMM initialization, VMM ownership switch and active audit, framebuffer/pixel checks, and `KM:CPU:FAULTTEST:COMPLETE`.
- The original EFI producer remains unchanged by design. The user has not yet supplied a post-run SHA-256 comparison against the recorded baseline.

**Owner validation: CLOSED.** The owner reported Debug and Release passes for both framebuffer-map and handoff-population harnesses, plus integrated EFI-Alt QEMU runtime through kernel entry, PMM/VMM, ownership audit, framebuffer/pixel checks, and CPU fault tests. The independent source audit found no blocker. SHA reconciliation: the prior tracked binary at parent `bd60bdae...` hashes to `8B3F6CD3...`; current GitHub `main` and the owner's local artifact both hash to `1066B52A...`. The current hash change is accounted for by commit `d3a7822`, which updates generated outputs and records the MSVC toolset update. The original EFI source was not changed in that commit.

**Independent source audit:** reviewed framebuffer memory-map validation, GCD/MMIO evidence, producer-range overlap rejection, framebuffer mapping flags, protocol-v3 descriptor population, recursive NX policy, and kernel-side handoff verification. No blocking defect identified. A harmless duplicate failure-stage assignment was observed; no source change warranted.

**Closure:** 11F-3M-2 is closed. The remaining design-level acceptance gates are listed in the current authorization section above; no physical-machine test is authorized yet.





## 11F-3M-3 — one-way post-EBS kernel PE entry transfer

**Status: CLOSED — owner Debug/Release builds and integrated QEMU/OVMF kernel-entry validation passed.**

- Audited the live kernel PE entry: the configured PE entry is KernelMain, which forwards the four Microsoft x64 ABI arguments to KernelStartV2 without dereferencing boot-info.
- Added a typed EFIAPI kernel-entry function pointer in EFI-Alt/main.c. No second assembly trampoline is needed; the compiler emits the normal Microsoft x64 call with the required home space and alignment.
- Added pre-EBS envelope validation for the loaded PE entry address, selected identity-addressed PML4 root, boot-info page, exact 66-page dedicated-stack allocation, derived stack top, and recursive index 509.
- After successful ExitBootServices only, EFI-Alt calls the loaded PE AddressOfEntryPoint with RCX=boot-info, RDX=producer root, R8=dedicated kernel-stack top, and R9=509. The call remains on the identity-mapped transition stack; KernelStartV2 owns CR3 activation and the later dedicated-stack switch.
- Added WINOS_ALT_KERNEL_TRANSFER: BEGIN immediately before the call and WINOS_ALT_KERNEL_RETURNED_UNEXPECTEDLY if the specified non-returning kernel entry ever returns. No UEFI service, console, allocation, free, or separate CR3 write is introduced after EBS.
- Updated docs/architecture/POST-EBS-EXECUTION-BOUNDARY-AUDIT.md with the implemented transfer and validation gate.

**Owner validation: CLOSED.** Owner-reported Debug and Release EFI-Alt builds passed. The checked-in `Build/AltEFI/QemuRun/kernel-debug.log` records `WINOS_ALT_EBS_SUCCESS: BOOT_SERVICES_EXITED`, the loaded kernel entry address, boot-info/root/stack values, recursive index 509, and `WINOS_ALT_KERNEL_TRANSFER: BEGIN`. The corresponding serial log reaches `KM:KERNELSTART:CR3:OK`, `KM:KERNELSTART:HANDOFF:OK`, `KM:BOOTVMM:VERIFIED`, `KM:ENTRY`, `KM:PMM:OK`, `KM:VMM:OWNERSHIP:ACTIVEAUDIT:PASS`, `KM:FB:OK`, `KM:PIXEL:AFTER`, and `KM:CPU:FAULTTEST:COMPLETE`. No unexpected kernel-return marker is present.

The logged PE entry is `0x3E1F3F40`. The tracked kernel PE has preferred ImageBase `0x140000000` and entry RVA `0x1AF40`, implying an actual load base of `0x3E1D9000` and a nonzero relocation delta. The boot therefore exercised a non-preferred load address; the final acceptance package should still retain an explicit relocation/delta trace.

The checked-in QEMU serial log is the Debug run (it includes Debug startup-fixture and CPU-fault-test markers). Release runtime and six-pixel visual readback remain separate overall design acceptance gates. No physical-machine test was performed.