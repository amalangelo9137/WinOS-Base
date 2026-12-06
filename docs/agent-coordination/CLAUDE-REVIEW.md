# Second-Architect Review — WinOS-Base Phase 1 Boot Architecture

**Review date:** 2026-12-06
**Agent/model:** local second-architect agent (Claude)
**Repository:** `amalangelo9137/WinOS-Base`
**Branch:** `main`
**Active handoff:** protocol v3
**v4 status:** ABI declarations present; EFI internal v4 resource inventory and v4 memory-map translator implemented as validation-only; kernel v4 consumer not implemented; v4 emission not enabled; reclamation not implemented.

## Commit SHA and working-tree state

Git is not available on this machine, so the exact HEAD SHA could not be instrumentally verified. The coordination documents reference `0fd006d3e04ff01e240b0864bdb4c3fa993e6d48` as the latest known implementation commit; this SHA could not be confirmed against the local working tree. No `git status` was possible for the same reason. All findings below are based on the file contents present in the working tree at the time of review. The human owner should record the actual HEAD SHA and any uncommitted changes before acting on this review.

## Files inspected

- `docs/agent-coordination/ARCHITECTURE.md`
- `docs/agent-coordination/CURRENT-TASK.md`
- `docs/agent-coordination/GPT-PROPOSAL.md`
- `docs/architecture/BOOT-PROTOCOL-V4-ABI-DESIGN.md`
- `docs/architecture/BOOT-RESOURCE-OWNERSHIP.md`
- `docs/architecture/EFI-BOOT-PRODUCER-INVENTORY.md`
- `WINOS_BOOTLOADER_CONFORMANCE_X64.md`
- `WINOS_DEV_CONTEXT.md`
- `Boot/WinOSBootProtocol.h`
- `EFI/main.c`
- `EFI/X64Paging.h`
- `Kernel/Boot/KernelEntryV2.cpp`
- `Kernel/Memory/PhysicalMemoryManager.cpp`
- `Kernel/Architecture/x86_64/VirtualMemoryManager.cpp`

---

## Findings

### [Critical] v4 validation failure is fatal and can brick an otherwise-working v3 boot

**Location:** `EFI/main.c`, `ExitBootServices` retry loop (the v4 `TranslateEfiMemoryMapV4` call inside the loop, approximately lines 2004–2013).

**Evidence:** The final boot loop calls `TranslateEfiMemoryMapV4` on every iteration. On failure it calls `DEBUG_PRINT` (only when no exit attempt has been made) then unconditionally executes `while (TRUE) __halt()`. Because v4 is validation-only and its output is immediately overwritten by the unchanged v3 translation before the active handoff is built, a v4 translator bug or a capacity overflow can halt boot even though v3 would succeed.

**Failure scenario:** `TranslateEfiMemoryMapV4` splits each EFI descriptor at resource boundaries. With up to 16 resource descriptors, a single EFI descriptor can be split into many output segments. The output buffer capacity is `DescriptorCapacity + 32` (via `WINOS_EFI_MEMORY_REGION_CAPACITY_EXTRA`), which is exactly `2 * 16` extra segments — tight headroom. If splitting produces more segments than capacity, `AppendTranslatedMemoryRegion` returns false, `TranslateEfiMemoryMapV4` returns false, and the loader halts. A working v3 boot is lost to a validation-only path.

**Impact:** Boot failure with no fallback to v3. The v3 path is known-good; the v4 path is not yet validated in a real boot.

**Recommendation:** Make v4 validation non-fatal. On `TranslateEfiMemoryMapV4` failure, log a warning (before any exit attempt) and continue with the v3 handoff. Do not let a validation-only path block the production boot. Alternatively, size the v4 output buffer with headroom well beyond `2 * ResourceCount`.

**Confidence:** Confirmed (code path read; halt-on-failure is unconditional).

---

### [Critical] v4 output buffer capacity is exactly at the split-segment limit

**Location:** `EFI/main.c`, `CalculateWinOSRegionCapacity` and `TranslateEfiMemoryMapV4`; `WINOS_EFI_MEMORY_REGION_CAPACITY_EXTRA` defined as `WINOS_EFI_BOOT_RESOURCE_CAPACITY * 2` (32).

**Evidence:** `TranslateEfiMemoryMapV4` walks each EFI descriptor and splits it at every resource boundary that falls inside it. A single resource extent can split up to two EFI descriptors (at its start and end boundaries). With `ResourceCount` approaching 16, up to 32 extra segments are needed. `ExtraCapacity = 32` leaves zero margin. If `ResourceCount` grows beyond 12 (current inventory) or any descriptor straddles multiple resource boundaries, `AppendTranslatedMemoryRegion` hits `*Count >= Capacity` and fails.

**Failure scenario:** A firmware memory map where a loader allocation straddles an EFI descriptor boundary causes an extra split; with 14–16 resources the capacity is exceeded and `TranslateEfiMemoryMapV4` returns false, triggering the fatal halt described above.

**Impact:** False-positive boot halt on the validation-only v4 path.

**Recommendation:** Increase `WINOS_EFI_MEMORY_REGION_CAPACITY_EXTRA` to a safer multiple (e.g., `4 * WINOS_EFI_BOOT_RESOURCE_CAPACITY`) or make the v4 translator dynamically bounded. Better yet, decouple v4 validation from the boot-critical path entirely (see finding #1).

**Confidence:** Confirmed (arithmetic read from source).

---

### [High] `ValidateResourceMapCoverage` requires all resource extents to be covered by EFI loader/boot-services descriptors only

**Location:** `EFI/main.c`, `ValidateResourceMapCoverage` (approximately lines 361–398).

**Evidence:** The function iterates EFI descriptors covering each resource extent and returns `FALSE` if any covering descriptor's type is not `EfiLoaderCode`, `EfiLoaderData`, `EfiBootServicesCode`, or `EfiBootServicesData`. It also returns `FALSE` on any gap (`Descriptor->PhysicalStart > Cursor`).

**Failure scenario:** If the EFI firmware describes any part of a tracked resource extent (kernel image, bootstrap arena, page-table storage, stack, boot info, region array, architecture state, resource map) as `EfiConventionalMemory` instead of a loader/boot-services type, `ValidateResourceMapCoverage` fails and `TranslateEfiMemoryMapV4` halts the loader. Firmware is permitted to report loader pages as conventional memory; the producer cannot control this.

**Impact:** Boot halt on firmware that classifies loader memory differently than expected. Fail-closed, but potentially over-broad — it conflates "this memory is not a loader allocation type" with "this resource extent is not covered."

**Recommendation:** The coverage check should verify that each resource extent is covered by *some* EFI descriptor (no gaps in physical coverage) rather than restricting to specific EFI types. The EFI type determines classification (`TranslateEfiMemoryType`), not coverage eligibility. Separate the coverage question from the type question.

**Confidence:** Likely (depends on firmware behavior; code path is clear).

---

### [High] v4 translation classifies releasable producer-owned `EfiLoaderData` extents as `WINOS_MEMORY_BOOTLOADER_RECLAIMABLE`, but no kernel-side reclamation exists

**Location:** `EFI/main.c`, `TranslateEfiMemoryMapV4`, `IsReclaimableProducerResource`; `Boot/WinOSBootProtocol.h`, `WINOS_MEMORY_BOOTLOADER_RECLAIMABLE`; `Kernel/Memory/PhysicalMemoryManager.cpp`, PMM only frees `WINOS_MEMORY_USABLE`.

**Evidence:** `TranslateEfiMemoryMapV4` marks a segment `WINOS_MEMORY_BOOTLOADER_RECLAIMABLE` when it is covered by a producer-owned resource with a non-`NEVER_AUTOMATIC` release condition AND the EFI descriptor type is `EfiLoaderData`, `EfiBootServicesCode`, or `EfiBootServicesData`. The raw kernel staging buffer (`WINOS_BOOT_RESOURCE_OTHER`, producer-owned, `RELEASE_AFTER_HANDOFF_CONSUMED`, `EfiLoaderData`) would be classified reclaimable. However, `PhysicalMemoryManager::Initialize` frees only `WINOS_MEMORY_USABLE` regions; `BOOTLOADER_RECLAIMABLE` is never reclaimed in the current kernel.

**Failure scenario:** If v4 handoff is enabled before the kernel implements reclamation, pages classified `BOOTLOADER_RECLAIMABLE` are visible to the kernel as potentially reclaimable but are never actually freed — memory is wasted, not corrupted. Conversely, if a future kernel reclaims them without verifying all dependencies (e.g., the raw staging buffer still referenced, or the producer stack still in use), it could free live memory.

**Impact:** Memory waste in the near term; use-after-free risk in the future if reclamation is added without dependency verification.

**Recommendation:** Keep the v4 translation's conservative classification (it matches the design intent), but do not enable v4 handoff or reclamation until the kernel v4 consumer validates release conditions and dependency gates per `BOOT-RESOURCE-OWNERSHIP.md`. Document that `BOOTLOADER_RECLAIMABLE` in v4 is informational until a kernel reclaim path exists.

**Confidence:** Confirmed (code read; PMM only frees USABLE).

---

### [Medium] Bitmap backing must be contained within a single non-USABLE EFI region (Focus B)

**Location:** `Kernel/Memory/PhysicalMemoryManager.cpp`, `PhysicalMemoryManager::Initialize` (bitmap-is-reserved check, lines 232–248).

**Evidence:** The bitmap's physical backing must lie wholly within one region whose type is not `WINOS_MEMORY_USABLE`. If the bitmap spans a boundary between two adjacent non-USABLE regions (e.g. `WINOS_MEMORY_RESERVED` adjacent to `WINOS_MEMORY_BOOTLOADER_RECLAIMABLE`), `bitmap_is_reserved` remains `false` and initialization returns `false`.

**Failure scenario:** A memory map where the bootstrap arena (containing the bitmap) straddles two adjacent reserved or reclaimable regions (or where v4 descriptor splitting divides the arena at a resource boundary) is rejected even though 100% of the bitmap physical pages are non-USABLE memory.

**Impact:** False-positive PMM initialization failure on certain split or heterogeneous memory maps. Conservative fail-closed behavior, but over-broad rejection.

**Recommendation:** Verify page-by-page that every physical page covering the bitmap backing range `[bitmap_physical_address, bitmap_end)` is covered by a region whose `Type != WINOS_MEMORY_USABLE`, rather than requiring all pages to sit inside a single region entry.

**Confidence:** Confirmed (code read; single-region check `bitmap_physical_address >= region.Base && bitmap_end <= region_end`).

---

### [Informational] Focus A Assessment: Memory-map growth buffer replacement ordering & stale unmap sequence

**Location:** `EFI/main.c`, `ExitBootServices` retry loop, buffer-growth branch (lines 1851–1999).

**Evidence:** When `GetMemoryMap` returns `EFI_BUFFER_TOO_SMALL` before the first `ExitBootServices` attempt, the loader:
1. Allocates replacement region array physical pages.
2. Unmaps old virtual identity range via `WinOSX64UnmapIdentityRange(PageTable, OldPhysical, OldPages)`.
3. Clears physical allocation via `gBS->FreePages(OldPhysical, OldPages)`.
4. Maps new physical pages via `WinOSX64MapRange` & verifies permissions.
5. Frees old map pool `gBS->FreePool(OldMap)`.
6. Updates `WinOSMemoryRegions` and `WinOSMemoryRegionsPhysical`.
7. Rebuilds resource map via `BuildBootResourceMap`.

**Assessment:** The proposed unmap-before-free ordering is confirmed safe and eliminates the latent dangling-mapping window. Specifically:
- `WinOSX64UnmapIdentityRange` verifies expected identity leaf PTEs and executes `__native_invlpg` on unmapped pages prior to freeing physical pages via `FreePages`.
- Rebuilding the resource map via `BuildBootResourceMap` immediately re-registers the new physical allocation and updates resource coverage cleanly.
- No overlap exists between old and replacement physical allocations.

**Recommendation:** Maintain this ordering. Ensure error handling on `WinOSX64MapRange` failure halts boot cleanly without leaving partially-mapped states.

**Confidence:** Confirmed (code path verified).

---

### [Medium] Dangling identity mapping to freed pages after memory-map buffer growth

**Location:** `EFI/main.c`, `ExitBootServices` retry loop, map-growth branch (approximately lines 1904–1963).

**Evidence:** When `GetMemoryMap` returns `EFI_BUFFER_TOO_SMALL` before the first `ExitBootServices` attempt, the code allocates a new region array, frees the old page-backed region array with `gBS->FreePages`, and maps the new array. The old page-table mapping to the old (now freed) physical pages remains in the page tables.

**Failure scenario:** The old virtual address range is no longer referenced after `WinOSMemoryRegions` is updated, so there is no direct use-after-free. However, the stale mapping to freed pages is a latent hazard: if any code path retains a copy of the old `WinOSMemoryRegions` pointer, it would read freed/reused memory. No such path exists in the current code, but it is a fragile invariant.

**Impact:** Low in practice; potential information leak or use-after-free if the invariant is broken in future maintenance.

**Recommendation:** Unmap the old region-array pages after freeing them, or track the old extent and explicitly remove its mapping. Minimal change; low risk.

**Confidence:** Likely (stale mapping exists; no current reader).

---

### [Informational] `TranslateEfiMemoryMapV4` runs on every `ExitBootServices` retry, including after a failed exit attempt

**Location:** `EFI/main.c`, `ExitBootServices` retry loop.

**Evidence:** The v4 translation call is inside the retry loop and executes on every iteration, including retries after `ExitBootServices` returned `EFI_INVALID_PARAMETER` (stale key). If the memory map changed between the failed exit and the retry, v4 coverage validation could fail on a retry that would have passed on the first attempt.

**Failure scenario:** Stale-key retry with a changed memory map causes `TranslateEfiMemoryMapV4` to fail → fatal halt → working v3 boot lost.

**Impact:** Boot halt on a retry path that should be recovering from a transient stale-key condition.

**Recommendation:** Same as finding #1 — make v4 validation non-fatal. Retry logic should not be blocked by a validation-only translation.

**Confidence:** Likely (depends on whether firmware map changes between attempts).

---

## Positive confirmations

1. **Protocol v3 ABI is byte-for-byte preserved.** `Boot/WinOSBootProtocol.h` has compile-time `offsetof`/`sizeof` guards locking `WINOS_BOOT_INFO` at 184 bytes, `WINOS_MEMORY_REGION` at 32 bytes, `WINOS_FRAMEBUFFER` at 64 bytes, `WINOS_BOOTSTRAP_MEMORY` at 56 bytes, `WINOS_BOOT_X86_64_STATE` at 56 bytes, and all v3 magic/version constants unchanged.

2. **PMM validation is fail-closed.** `PhysicalMemoryManager::Initialize` rejects zero-length handling, non-page-aligned bases/lengths, overlapping regions, non-USABLE bitmap backing, overflow in address arithmetic, and requires the bitmap to be backed by a non-USABLE region. All pages start reserved; only explicitly `WINOS_MEMORY_USABLE` regions are freed.

3. **VMM permission model is fail-closed.** `MapPage` enforces W^X (writable requires NX). `EnsureTable` never widens Writable/User on existing parents and never clears inherited NX. Duplicate-mapping rejection is side-effect free (checked before any parent mutation). Large pages are rejected at all three parent levels. Non-present entries with stale bits are correctly treated as unmapped.

4. **Page-table clone preserves all mappings.** `BuildKernelOwnedAddressSpace` deep-copies the producer hierarchy, skips the producer's recursive slot, establishes a new recursive slot at a different PML4 index, and `ValidateKernelOwnedAddressSpace` cross-checks the clone against the original. `ActivateKernelOwnedAddressSpace` verifies CR3 before and after the switch with interrupts disabled.

5. **ExitBootServices retry is fail-closed after the first attempt.** Buffer growth is allowed only before the first `ExitBootServices` call. After an exit attempt, `EFI_BUFFER_TOO_SMALL` from `GetMemoryMap` halts rather than allocating. Framebuffer data is snapshotted before the loop; no firmware logging or protocol calls occur between a successful `GetMemoryMap` and `ExitBootServices`.

6. **Kernel-stack guard pages are verified unmapped.** `PrepareWinOSX64Handoff` checks both guard pages have no present mapping before handoff; the resource map describes them as three separate descriptors (lower guard, usable stack, upper guard).

7. **CPU permission enforcement is tested.** Controlled QEMU fault tests verify CR0.WP (write to read-only page) and EFER.NXE (instruction fetch from NX page) both raise the expected page faults.

8. **x86-64 physical-address limit is now CPUID-derived.** `PhysicalAddressPolicy.h` discovers the implemented width via CPUID leaf `0x80000008` and passes it explicitly to PMM and VMM, replacing the hardcoded 52-bit ceiling.

---

## Open questions

1. What is the exact current HEAD SHA? Git was not available on this machine; the coordination documents reference `0fd006d3e04ff01e240b0864bdb4c3fa993e6d48` but this could not be verified.
2. Are there uncommitted local changes? Could not determine without git.
3. Has the Phase 1.3.5d local build/QEMU run been completed? `STATUS.md` records it as awaiting user report.
4. Should v4 validation failure be non-fatal (per findings #1 and #3), or is the intentional halt preferred to catch v4 regressions early?
5. Should `WINOS_EFI_MEMORY_REGION_CAPACITY_EXTRA` be increased for headroom (per finding #2)?
6. Does the kernel-side v4 consumer exist yet, and what is its implementation schedule? `STATUS.md` says not implemented.
7. Is the raw kernel staging buffer (`KernelRaw`) freed before `ExitBootServices`? It appears to remain allocated until boot services exit (acceptable for v3, but relevant to v4 reclaimability classification).

---

## Prioritized test plan

1. **P0 — Force v4 translation validation failure:** Induce a `TranslateEfiMemoryMapV4` failure (e.g., temporarily reduce `WINOS_EFI_MEMORY_REGION_CAPACITY_EXTRA` or construct a memory map with many resource-boundary splits) and confirm the loader halts. Then, after applying the recommendation to make v4 non-fatal, confirm the v3 boot still completes. This validates finding #1.

2. **P0 — Memory-map buffer growth:** Induce `EFI_BUFFER_TOO_SMALL` on the first `GetMemoryMap` call (small initial buffer) and confirm the growth path works: new buffers allocated, old freed, new region array mapped, `BuildBootResourceMap` rebuilt, and boot proceeds.

3. **P0 — ExitBootServices stale-key retry:** Induce `EFI_INVALID_PARAMETER` on the first `ExitBootServices` call and confirm the retry loop re-queries the map, obtains a new key, and exits successfully on the second attempt.

4. **P0 — v4 output capacity at maximum resources:** Exercise `TranslateEfiMemoryMapV4` with 16 resource descriptors and adversarial descriptor boundaries to confirm the output buffer does not overflow. If it does, increase `WINOS_EFI_MEMORY_REGION_CAPACITY_EXTRA` (finding #2).

5. **P1 — Firmware classifying loader memory as conventional:** Construct (or simulate) an EFI memory map where loader allocations are reported as `EfiConventionalMemory` and confirm `ValidateResourceMapCoverage` behavior. Decide whether coverage should be type-agnostic (finding #3).

6. **P1 — Post-change QEMU/OVMF boot:** Run a clean Release x64 QEMU/OVMF boot after any source changes and confirm all markers through `KM:CPU:FAULTTEST:COMPLETE` pass. This has been the validation baseline for all prior changes and should remain the gate.

7. **P2 — Real-hardware boot:** The user has previously reported real-hardware boots for v3. After changes, request a real-hardware run to confirm no regression outside QEMU/OVMF.

---

## Scope respected

No source files were modified, no commits or pushes were made, no branches were changed. This review covers only the boot architecture (EFI producer, protocol ABI, kernel PMM/VMM, transition path). It does not cover WinOS-Editor, WinOS-SDK, graphics drivers, ARM64, or WDLL.
