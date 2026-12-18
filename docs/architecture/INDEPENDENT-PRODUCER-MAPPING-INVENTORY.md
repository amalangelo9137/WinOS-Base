# Independent Producer Mapping Inventory

**Scope:** This document enumerates every virtual-to-physical mapping that must exist at the independent-producer / kernel-consumer handoff, as currently implemented in the WinOS-Base codebase (second-architect review baseline). It is traceable to source with exact permission, backing, lifetime, and ownership descriptions.

**Conventions:**
- All addresses are canonical 48-bit x86-64 (sign-extended from bit 47).
- All pages are 4 KiB unless explicitly noted.
- "Identity-mapped" means `Virtual == Physical` for every page in the range.
- "Producer" = UEFI boot loader / boot-services environment. "Kernel" = WinOS kernel VMM.
- Permissions are expressed as effective leaf permissions after four-level walk (accumulated RW/US/NX).

---

## Part A — Mapping Inventory

Each required mapping is identified by its logical role, the structure that describes it, the validation gate that proves it, and the lifetime/ownership contract.

---

### A.1  Producer Page-Table Hierarchy (Mapping Plan)

| Field | Value |
|-------|-------|
| **Logical Role** | Complete set of virtual-to-physical mappings the producer installs and the kernel must clone. |
| **Describing Structure** | `WINOS_ALT_X64_MAPPING_RANGE[]` array passed to `WinOSAltX64AnalyzeMappingPlan` (EFI-Alt/X64PageTables.h:27). Each element: `VirtualBase`, `PhysicalBase`, `Length`, `LeafFlags`. |
| **Validation Gate** | `WinOSAltX64AnalyzeMappingPlan` (EFI-Alt/X64PageTables.c:141). Checks: canonical ranges, page alignment, physical limit (CPUID 0x80000008, 36–52 bits), recursive slot 509 exclusion, flag mask (`AllowedFlags`), no user mappings, W^X (writable ⇒ NX), no conflicting virtual overlaps, physical aliases only when `LeafFlags` match exactly. |
| **Boot-Time Proof** | `PreVmmValidateIdentityRangeWithReader` / `PreVmmValidateBootInfoBackingWithReader` / `PreVmmValidateMemoryMapBackingWithReader` / `PreVmmValidateResourceMapBackingWithReader` (KernelEntryV2.cpp:286–458). Each validates that every page in the range is present, identity-mapped, and carries the required effective permissions (writable + NX for metadata; writable + NX + PCD for framebuffer). |
| **Permissions (Effective)** | Per-range `LeafFlags` from producer. Required subset: `Present | Writable | NoExecute` for all kernel metadata. Framebuffer adds `CacheDisable`. `User` bit rejected by analyzer. |
| **Backing** | **Two distinct sources:** (1) **Root PML4 page** resides in the bootstrap arena's **page-table pool** sub-range (see A.2). (2) **All non-root producer table pages** (PDPT, PD, PT) are allocated separately by the producer from EfiLoaderData/boot-services memory — **not** from the pool. Leaf frames are similarly producer-allocated (framebuffer, stacks, etc.). |
| **Lifetime** | Established by producer before `ExitBootServices`. Cloned by kernel during `BuildKernelOwnedAddressSpace`. Producer hierarchy becomes inert after CR3 switch; kernel never writes back into it. |
| **Ownership** | Producer owns the original hierarchy: root page is donated to pool; non-root table pages and leaf frames are separate producer allocations. Kernel owns the **clone** — every clone table page (including root) is allocated from the pool via `AllocateTable`. |

---

### A.2  Bootstrap Arena (Identity-Mapped)

| Field | Value |
|-------|-------|
| **Logical Role** | Contiguous physical region donated by producer; contains bitmap backing + page-table pool. Identity-mapped so kernel can use physical addresses directly as virtual pointers during early bootstrap. |
| **Describing Structure** | `WINOS_BOOTSTRAP_MEMORY` inside `WINOS_BOOT_INFO` (Boot/WinOSBootProtocol.h). Fields: `PhysicalAddress`, `VirtualAddress` (== PhysicalAddress), `Size`, `BitmapOffset`, `BitmapSize`, `PageTablePoolOffset`, `PageTablePoolSize`. |
| **Validation Gate** | `ValidateBootstrapMemoryLayout` (Kernel/Memory/BootstrapMemoryLayout.h:39). Checks: page-aligned base/size/offsets, canonical virtual range, within CPU physical limit, bitmap and pool sub-ranges disjoint, bitmap backing rounded up to page size, pool ≥ 1 page, root page table inside pool. |
| **Boot-Time Proof** | `PreVmmValidateIdentityRangeWithReader(arena.VirtualAddress, arena.Size, 4096, ..., true, true)` (KernelEntryV2.cpp:1342–1346). Proves every arena page is present, writable, NX, identity-mapped. |
| **Permissions (Effective)** | `Present | Writable | NoExecute` (kernel metadata policy). No `User`, no `CacheDisable`. |
| **Backing** | Producer-reserved physical pages (type ≠ `WINOS_MEMORY_USABLE`). Bitmap backing pages explicitly validated as non-USABLE (PhysicalMemoryManager.cpp:228–258). **Pool pages** are the sole source for kernel page-table allocations (root + all clone targets). |
| **Lifetime** | Persists for kernel lifetime. Bitmap backing never freed (marked allocated in PMM). Pool pages allocated by kernel VMM `AllocateTable` (skips producer root page initially, then allocates all clone pages including new kernel root). |
| **Ownership** | Producer donates the physical range and **places the producer's root PML4 page inside the pool**. Kernel owns allocation decisions within the pool (bitmap, all page-table pages for clone hierarchy). Non-root producer table pages and leaf frames are **not** in the pool — they are separate producer allocations. |

---

**Arena layout planning primitive (EFI-Alt):**
- `WinOSAltPlanBootstrapArena` (`EFI-Alt/BootstrapArena.c`) accepts the logical bitmap byte count and the already-derived page-table-pool page count.
- It rounds bitmap backing upward to 4 KiB, places the pool immediately after the bitmap backing, and returns the total contiguous allocation size/page count.
- The resulting `BitmapOffset` and `PageTablePoolOffset` are page-aligned; bitmap backing and pool are adjacent and non-overlapping.
- This is a pure checked layout calculation only. It does **not** allocate EFI pages, select the root page, derive bitmap size from the final EFI map, track allocation lifetime, or emit a v3 memory-map reservation. Those remain required integration steps.

### A.3  Boot Info Structure (`WINOS_BOOT_INFO`)

| Field | Value |
|-------|-------|
| **Logical Role** | Primary handoff header. Contains magic, version, pointers to all other metadata, bootstrap arena descriptor, framebuffer descriptor, memory map pointer. |
| **Describing Structure** | `WINOS_BOOT_INFO` (Boot/WinOSBootProtocol.h). 184 bytes, 8-byte aligned. |
| **Validation Gate** | `PreVmmValidateBootInfoBackingWithReader` (KernelEntryV2.cpp:355–368). Requires `object_size ≥ sizeof(WINOS_BOOT_INFO)` and identity range with `writable=true, no_execute=true`. Called **before any header field is read**. |
| **Boot-Time Proof** | Same as validation gate. |
| **Permissions (Effective)** | `Present | Writable | NoExecute`. |
| **Backing** | Single page (or straddles two) inside bootstrap arena or separate producer-reserved page. Must be non-USABLE in memory map. |
| **Lifetime** | Read once during handoff verification. Kernel copies fields into stack locals; structure itself not retained. |
| **Ownership** | Producer writes; kernel reads once. |

---

### A.4  Architecture State (`WINOS_BOOT_X86_64_STATE`)

| Field | Value |
|-------|-------|
| **Logical Role** | x86-64 specific handoff: page-table root physical/virtual, recursive mapping index, firmware/transition stack, kernel stack. |
| **Describing Structure** | `WINOS_BOOT_X86_64_STATE` (Boot/WinOSBootProtocol.h). |
| **Validation Gate** | `PreVmmValidateIdentityRangeWithReader(ArchitectureDataAddress, sizeof(...), alignof(...), ..., true, true)` (KernelEntryV2.cpp:1288–1294). Called after boot-info magic/version verified, before state fields read. |
| **Boot-Time Proof** | Same as validation gate. |
| **Permissions (Effective)** | `Present | Writable | NoExecute`. |
| **Backing** | Producer-reserved page(s), non-USABLE. |
| **Lifetime** | Read once during handoff. Fields copied into kernel VMM initialization. |
| **Ownership** | Producer writes; kernel reads once. |

---

### A.5  Memory Map Array (`WINOS_MEMORY_REGION[]`)

| Field | Value |
|-------|-------|
| **Logical Role** | Complete physical memory map as seen by producer (EFI GetMemoryMap). Drives PMM bitmap initialization. |
| **Describing Structure** | `WINOS_MEMORY_REGION` array at `BootInfo.MemoryMapAddress`, count `MemoryMapCount`, stride `MemoryMapEntrySize` (≥ `sizeof(WINOS_MEMORY_REGION)`). |
| **Validation Gate** | `PreVmmValidateMemoryMapBackingWithReader` (KernelEntryV2.cpp:385–420). Validates full byte range (`count * stride`) with `writable=true, no_execute=true`. Called **before any region is read**. |
| **Boot-Time Proof** | Same as validation gate. |
| **Permissions (Effective)** | `Present | Writable | NoExecute`. |
| **Backing** | Contiguous (or strided) producer-reserved pages, non-USABLE. |
| **Lifetime** | Iterated once during `PhysicalMemoryManager::Initialize` to build PMM bitmap. Not retained. |
| **Ownership** | Producer writes; kernel reads once. |

---

### A.6  Framebuffer (`WINOS_FRAMEBUFFER`)

| Field | Value |
|-------|-------|
| **Logical Role** | Linear framebuffer for early graphics output. Must be writable and cache-disabled (uncached/MMIO semantics). |
| **Describing Structure** | `WINOS_FRAMEBUFFER` inside `WINOS_BOOT_INFO` (Boot/WinOSBootProtocol.h). Fields: `PhysicalAddress`, `VirtualAddress` (== Physical), `Size`, `Width`, `Height`, `PixelsPerScanLine`, `PixelFormat`, `Flags`. |
| **Validation Gate** | `PreVmmValidateIdentityRangeWithReader(..., true, true, true)` with `require_cache_disable=true` (KernelEntryV2.cpp:1354–1364). Also checks `Flags == PRESENT | MAPPED | WRITABLE` and `Virtual == Physical`. |
| **Boot-Time Proof** | Same as validation gate. |
| **Permissions (Effective)** | `Present | Writable | NoExecute | CacheDisable`. |
| **Backing** | Producer-reserved MMIO or system RAM pages, non-USABLE. |
| **Lifetime** | Active for kernel lifetime (early console, then handed to graphics driver). |
| **Ownership** | Producer maps; kernel writes; graphics driver eventually takes over. |

---

### A.7  Transition Stack (Firmware Stack)

| Field | Value |
|-------|-------|
| **Logical Role** | Stack used by producer during `ExitBootServices` and early kernel entry (before kernel stack switch). |
| **Describing Structure** | `WINOS_ALT_TRANSITION_STACK` (EFI-Alt/TransitionStack.h:13). Fields: `AllocationBase`, `AllocationPages` (66), `UsablePhysicalBase`, `UsableSize` (256 KiB), `UsableTop`, `LowerGuardPhysicalBase`, `UpperGuardPhysicalBase`. `ArchitectureState.StackBase`/`StackSize` in boot protocol refers to the **usable** range. |
| **Validation Gate** | Producer: `WinOSAltValidateTransitionStack` (TransitionStack.c:81–113) validates structure integrity. Kernel: `PreVmmValidateIdentityRangeWithReader(StackBase, StackSize, 4096, ..., true, true)` (KernelEntryV2.cpp:1321–1329) validates usable range only. |
| **Boot-Time Proof** | Kernel validates usable range identity-mapping. Producer allocation ensures guard pages exist. **Mapping omission of guard pages is a design requirement; verification of producer page-table construction is pending.** |
| **Permissions (Effective)** | Usable range: `Present | Writable | NoExecute`. **Guard pages: intended unmapped (not present in producer page tables); verification pending.** |
| **Backing** | Producer allocates 66 contiguous pages via `AllocateAnyPages` (EfiLoaderData): 1 lower guard, 64 usable (256 KiB), 1 upper guard. All pages reserved in memory map (non-USABLE). Only usable 64 pages are identity-mapped in producer page tables. |
| **Lifetime** | Used until kernel switches to `KernelStackBase` (immediately after CR3 transition). Guard pages remain allocated throughout. |
| **Ownership** | Producer allocates full 66-page range; kernel uses only usable range briefly. Guard pages allocation is implemented; mapping omission enforcement is pending. |

---

### A.8  Kernel Stack

| Field | Value |
|-------|-------|
| **Logical Role** | Permanent kernel stack for the bootstrap processor. Top (`KernelStackBase + KernelStackSize`) passed in R8 at entry. |
| **Describing Structure** | `ArchitectureState.KernelStackBase` + `KernelStackSize`. |
| **Validation Gate** | `PreVmmValidateIdentityRangeWithReader(KernelStackBase, KernelStackSize, 4096, ..., true, true)` (KernelEntryV2.cpp:1325–1329). Entry scalar validation also checks 16-byte alignment of stack top (KernelEntryV2.cpp:1056–1058). |
| **Boot-Time Proof** | Same as validation gate. |
| **Permissions (Effective)** | `Present | Writable | NoExecute`. |
| **Backing** | Producer-reserved pages, non-USABLE. |
| **Lifetime** | Kernel lifetime (bootstrap processor). |
| **Ownership** | Producer allocates; kernel owns exclusively after entry. |
| **Guard Page Status** | **Unimplemented**. No guard page at `KernelStackBase - 4096` (bottom of stack growing down). Could be added post-activation via `UnmapPage(KernelStackBase - 4096)` once kernel VMM is active. |

---

### A.9  Resource Map (`WINOS_BOOT_RESOURCE[]`) — v4 Diagnostic Only

| Field | Value |
|-------|-------|
| **Logical Role** | v4 protocol: describes every physical resource range with ownership/release policy. **Not consumed by current kernel VMM**; validated only for diagnostic metadata integrity. |
| **Describing Structure** | `WINOS_BOOT_RESOURCE` array at `BootInfoV4.ResourceMapAddress`, count `ResourceMapCount`, stride `ResourceDescriptorSize` (== `sizeof(WINOS_BOOT_RESOURCE)`). |
| **Validation Gate** | `PreVmmValidateResourceMapBackingWithReader` (KernelEntryV2.cpp:422–458). Validates full byte range with `writable=true, no_execute=true`. Max 64 descriptors. |
| **Boot-Time Proof** | Same as validation gate. |
| **Permissions (Effective)** | `Present | Writable | NoExecute`. |
| **Backing** | Producer-reserved pages, non-USABLE. |
| **Lifetime** | Validated once; not interpreted by current kernel. |
| **Ownership** | Producer writes; kernel validates backing only. |

---

### A.10  Kernel PE Image (`WINOS_ALT_PE_LOADED_IMAGE`)

| Field | Value |
|-------|-------|
| **Logical Role** | The kernel executable loaded by the producer (PE32+ AMD64). Must be identity-mapped at the allocation base returned by `WinOSAltPeLoadImage`. Producer maps it before `ExitBootServices`; kernel uses it immediately after CR3 transition. |
| **Describing Structure** | `WINOS_ALT_PE_IMAGE_PLAN` (EFI-Alt/PeImage.h:22) returned by `WinOSAltPeInspectFile`. `WINOS_ALT_PE_LOADED_IMAGE` (EFI-Alt/PeLoader.h) returned by `WinOSAltPeLoadImage` with `AllocationBase`, `AllocationPages`, `AllocationSize`, `EntryPoint`. |
| **Validation Gate** | Producer: `WinOSAltPeInspectFile` validates PE structure (PeImage.c:198–408). Loader: `WinOSAltAllocateImage` bounds allocation to canonical lower half (PeLoader.c:92–183). `WinOSAltPeApplyRelocations` validates entire relocation stream before any write (PeImage.c:118–196). Kernel: identity-mapping validated by mapping plan analyzer when kernel image range is included in `WINOS_ALT_X64_MAPPING_RANGE[]`. |
| **Role Distinction** | **`PeImage` inspection (`PeImage.c`) produces static section metadata and validates PE structure.** **Mapping-plan analyzer (`X64PageTables.c`) only validates and counts supplied mapping ranges.** **Neither currently installs page tables.** |
| **Boot-Time Proof** | `WinOSAltPeLoadImage` succeeds; kernel entry finds `EntryPoint` at `AllocationBase + EntryPointRva` (PeLoader.c:266). |
| **Permissions (Effective)** | Per-section, enforced by mapping plan: `.text` → `Present | NoExecute` (RX). `.rdata`/`.data` → `Present | Writable | NoExecute` (RW, NX). `.reloc` → `Present | NoExecute` (R, NX) if read-only. **W^X enforced**: no section may have both Write and Execute. Analyzer rejects `Writable` without `NX`. |
| **Backing** | Producer-allocated via `AllocateAddress` (preferred base) or `AllocateMaxAddress` (bounded fallback below physical limit). Identity-mapped at allocation base. Non-USABLE in memory map. |
| **Lifetime** | Kernel lifetime. Relocations applied once at load. Entry point called after CR3 transition. |
| **Ownership** | Producer allocates and maps; kernel executes. |
| **Mapping Topology** | Contiguous virtual range `[AllocationBase, AllocationBase + SizeOfImage)` identity-mapped to physical pages. Section alignment = `SectionAlignment` (power of two, ≥ 4 KiB, multiple of 4 KiB). Each section occupies page-aligned spans: `PageStart = VirtualAddress & ~0xFFF`, `PageEnd = AlignUp(VirtualAddress + MappedSize, 4096)`. Gaps between sections and section tails (VirtualSize > RawSize) are zero-filled by loader (PeLoader.c:234). **Note:** Exact built-kernel PE artifact section inventory is **pending** until built and linked against final target; inspection validates plan structure only. |

---

### A.11  Kernel VMM Clone Hierarchy (Post-Activation)

| Field | Value |
|-------|-------|
| **Logical Role** | Kernel-owned page-table hierarchy cloned from producer hierarchy. Becomes active CR3 after `ActivateKernelOwnedAddressSpace`. |
| **Describing Structure** | Internal to `VirtualMemoryManager`: `m_kernel_root`, `m_kernel_root_physical`, `m_kernel_recursive_index`, `m_kernel_owned_mapped_page_count`. |
| **Validation Gate** | `ValidateKernelOwnedAddressSpace` (VirtualMemoryManager.cpp:419–451): recursive entry correct, `CompareTables` proves fidelity vs producer hierarchy (ignoring hardware A/D bits). `ValidateActiveKernelOwnedAddressSpace` (VirtualMemoryManager.cpp:508–559): re-validates after CR3 switch via live recursive walk, enforces pool-backing for all intermediate tables. |
| **Boot-Time Proof** | Both validation gates run before and after activation. |
| **Permissions (Effective)** | Identical to producer hierarchy for every mapping (all policy bits preserved by `CloneTable`). Recursive slot: `Present | Writable | NoExecute`. |
| **Backing** | **All non-root pages allocated from kernel's page-table pool** (sub-range of bootstrap arena). Root page is the pool page allocated for candidate PML4. Pool allocator `AllocateTable` **skips `m_root_physical`** (VirtualMemoryManager.cpp:593–594). |
| **Lifetime** | Active from CR3 switch until kernel tears down (never in current implementation). |
| **Ownership** | Kernel exclusively owns the clone hierarchy and its pool backing. Producer hierarchy abandoned. |

---

## Part B — Kernel VMM Clone / Growth Analysis

### B.1  Clone Algorithm (`CloneTable`, VirtualMemoryManager.cpp:183–263)

| Aspect | Behavior |
|--------|----------|
| **Traversal** | Recursive depth-first from PML4 (level 3) → PT (level 0). |
| **Recursive Slot Handling** | Source recursive entry (`m_recursive_index`) is **skipped** (not cloned). Candidate hierarchy gets a **new** recursive slot at a different unused PML4 index (not 509, not producer's index). |
| **Large Pages** | Rejected at all non-leaf levels (`EntryLargePage` bit → failure). Kernel VMM is 4 KiB-only. |
| **Leaf Entries (PT level)** | Copied verbatim (all bits including PAT, Accessed, Dirty, NX, cache policy). |
| **Non-Leaf Entries** | Physical address replaced with newly allocated pool page; all non-address bits preserved (Present, RW, US, NX, PWT, PCD, PAT, Global, Accessed). |
| **Allocation** | One `AllocateTable` call per non-leaf producer table page. Pool allocator skips producer root physical page. |
| **Failure Mode** | Any allocation failure or large-page encounter → full abort, no partial clone committed. |

### B.2  Clone Fidelity Verification (`CompareTables`, VirtualMemoryManager.cpp:265–374)

| Check | Detail |
|-------|--------|
| **Present Bit** | Must match at every level. |
| **Leaf Entries** | All bits must match **except** hardware-updated `Accessed` (bit 5) and `Dirty` (bit 6). Mapped page count incremented. |
| **Non-Leaf Entries** | Mapping-policy bits must match (Present, RW, US, NX, PWT, PCD, PAT, Global). `Accessed` bit ignored. Physical address must resolve to a page inside kernel's pool (`m_pool_physical ≤ addr < m_pool_physical + m_pool_size`, page-aligned). |
| **Recursive Slots** | Both producer's (`m_recursive_index`) and kernel's (`m_kernel_recursive_index`) are **excluded** from comparison (intentionally differ). |
| **Large Pages** | Presence in either hierarchy → failure. |

### B.3  Growth Capacity & Pool Budget

| Metric | Source / Formula |
|--------|------------------|
| **External Producer Tables** | `PdptPagesRequired + PdPagesRequired + PtPagesRequired` (X64PageTables.c:266–269). Distinct ancestor paths after interval union. **These are producer-allocated pages outside the pool.** |
| **External Table-Store Reserve** | `ceil(external / 4)`, minimum 4 pages (X64PageTables.c:272–276). **Reserve for the producer's external non-root page-table store; it is not part of the bootstrap pool.** |
| **External Table-Store Capacity** | `external + reserve`. **Total capacity the producer must provide outside the bootstrap pool for its non-root page-table pages, including reserve.** |
| **Kernel Clone Targets** | `KernelClonePagesRequired = external` (one destination pool page per producer non-root table). |
| **Bootstrap Pool Minimum** | `2 + external` (X64PageTables.c:292–294). **Absolute minimum pool size: 2 for producer root + candidate kernel root + clone targets.** The producer root is donated to the pool; the candidate kernel root is allocated separately by `AllocateTable` which skips the producer root physical page. |
| **Future-Growth Reserve** | **Not included** in analyzer budget. Separate policy decision required at pool creation time. |
| **Pool Allocator Skip** | `AllocateTable` skips `m_root_physical` (VirtualMemoryManager.cpp:593) — **the producer's** root page physical address. The **candidate kernel root** is allocated from the pool via `AllocateTable`, which skips the producer root and lands on a fresh pool page. |

---

### B.4  Early VMM Growth Audit (Post-Activation)

**Startup Call Sites After CR3 Switch** (`KernelEntryV2.cpp:5324`):
1. `RunKernelOwnedAddressSpaceSmokeTests` → `RunVmmBasicTest` / `RunVmmAddressEdgeTests` / etc. (lines 5332–5369)
2. Each test calls `MapPage` / `UnmapPage` / `Translate` / `QueryEffectivePageFlags`

**`AllocateTable` Callers** (VirtualMemoryManager.cpp):
| Call Site | Context | When Executed |
|-----------|---------|---------------|
| `CloneTable` line 243 | Deep-copy each non-leaf producer table | During `BuildKernelOwnedAddressSpace` (pre-activation) |
| `BuildKernelOwnedAddressSpace` line 383 | Allocate candidate kernel root PML4 | During `BuildKernelOwnedAddressSpace` (pre-activation) |
| `EnsureTable` line 649 | Create missing intermediate table for new mapping | During `MapPage` (post-activation, on-demand) |

**Pool Consumption Timeline**:
- **Pre-activation**: `2 (producer root donated to pool + candidate kernel root allocated separately) + ExternalPagesRequired` pages consumed deterministically by clone. The producer root occupies a pool page but is not a clone destination; `AllocateTable` skips it.
- **Post-activation**: Each *new* virtual mapping that crosses an unmapped page-table boundary consumes 1 pool page per missing level (max 3: PDPT→PD→PT). First mapping in a new 512 GiB region (PML4 index) consumes 3 pages; subsequent in same PDPT consume ≤2, etc.

**Debug Startup-Test Reserve (source-derived)**:
- Before `BuildKernelOwnedAddressSpace`, Debug tests create 15 distinct intermediate producer tables: 9 under `0x0000600000000000` (including 2 MiB, 1 GiB and 512 GiB boundary paths), 3 under `0xFFFF800000000000`, and 3 under `0x0000500000000000`.
- These 15 source tables are allocated from the bootstrap pool by `EnsureTable`; the subsequent clone allocates 15 destination tables from the same pool.
- The Debug tests after CR3 activation repeat those same virtual-address hierarchies. They therefore consume **zero additional intermediate tables**; the earlier source tables are already present in the cloned hierarchy.
- Debug-only additional reserve = **15 + 15 = 30 pages**. Debug total = `BootstrapPoolMinimumPages + 30` = `32 + ExternalPagesRequired`.
- Release excludes `WINOS_DEBUG_RUN_STARTUP_PREFLIGHT_TESTS`, so the additional startup-test reserve is **0**; Release total remains `2 + ExternalPagesRequired`.
- This does not create a general runtime-growth reserve. `MapPage` remains bounded only by pool exhaustion until a separate quota/policy is designed.
- **Separation**: the 30-page Debug reserve is inside the bootstrap pool and is unrelated to the external producer table-store reserve.

---

### B.5  Activation & Post-Activation Validation

| Step | Check |
|------|-------|
| **Pre-Activation** | `ValidateKernelOwnedAddressSpace` proves clone fidelity. |
| **CR3 Switch** | Interrupts disabled, PGE toggled if set, `__writecr3(m_kernel_root_physical)`. |
| **Post-Activation** | `ValidateActiveKernelOwnedAddressSpace` re-walks **active** hierarchy via live recursive aliases: proves active root in pool, root virtual alias matches pool offset, recursive entry correct, every present intermediate table page backed by pool page, mapped page count unchanged. |

---

## Part C — External Producer Table-Store Budget

The analyzer (`WinOSAltX64AnalyzeMappingPlan`) emits a `WINOS_ALT_X64_TABLE_BUDGET` with the following fields (EFI-Alt/X64PageTables.h:34–45, X64PageTables.c:151–297):

| Budget Field | Computation | Meaning |
|--------------|-------------|---------|
| `Pml4EntriesUsed` | = `PdptPagesRequired` | Distinct PML4 indices covered by mapping ranges. |
| `PdptPagesRequired` | Distinct `(PML4, PDPT)` index intervals | Count of PDPT pages needed. |
| `PdPagesRequired` | Distinct `(PML4, PDPT, PD)` index intervals | Count of PD pages needed. |
| `PtPagesRequired` | Distinct `(PML4, PDPT, PD, PT)` index intervals | Count of PT pages needed. |
| `RootPagesRequired` | 1 | Producer PML4 (root) — **this page is donated to the pool**. |
| `ExternalPagesRequired` | `Pdpt + Pd + Pt` | **Total non-root producer table pages (allocated outside the pool by the producer)**. |
| `ExternalReservePages` | `ceil(ExternalPagesRequired / 4)`, min 4 | **≥25% reserve** for the producer's external non-root table store. This reserve is outside the bootstrap pool. |
| `ExternalCapacityPages` | `ExternalPagesRequired + ExternalReservePages` | **Total external producer table-store capacity**: required non-root producer tables plus the producer-side reserve, all outside the bootstrap pool. |
| `KernelClonePagesRequired` | `ExternalPagesRequired` | One kernel pool page per producer non-root table (clone target). |
| `BootstrapPoolMinimumPages` | `2 + KernelClonePagesRequired` | **Absolute minimum** pool size: 2 for producer root + candidate kernel root + clone targets for all producer non-root tables. |

**Three Separate Quantities (Strict Separation):**
1. **External Producer Table-Store Capacity (`ExternalCapacityPages`):** Capacity outside the bootstrap pool for all required non-root producer table pages plus the producer-side 25% / min-4 reserve.
2. **Bootstrap Pool Minimum (`BootstrapPoolMinimumPages`):** Minimum pool pages for the donated producer root + separately allocated candidate kernel root + all non-root clone targets.
3. **Kernel Future VMM Growth Reserve:** Separate policy reserve added to the bootstrap pool at pool creation time (not computed by analyzer); it is distinct from the external producer table-store reserve.

**Key Invariants:**
- All counts use **flattened index intervals** with union-of-overlapping-ranges semantics (X64PageTables.c:93–139). Shared ancestors counted once.
- Physical alias rule: overlapping physical ranges allowed **only when `LeafFlags` match exactly** (X64PageTables.c:244–246). Prevents W^X or cache-policy weakening via aliasing.
- Recursive slot (509) excluded from mapping ranges (X64PageTables.c:214–215).
- Pool allocator in VMM skips `m_root_physical` (VirtualMemoryManager.cpp:593) — the **kernel's** root page is never reallocated as child table. The **producer's** root page is in the pool but becomes inert after CR3 switch; the kernel's new root is allocated from pool via `AllocateTable`.

---

### C.1  Analyzer Count Verification & 64-Range Limit Derivation

**Test Harness Verification:**
The test harness (`Tests/X64PageTablePlanValidation/X64PageTablePlanValidation.c`) validates distinct ancestor counting across boundary crossings (2 MiB, 1 GiB, 512 GiB) and shared ancestor merging.

**Descriptor Count Derivation (97-Range Limit Sufficiency):**
- `WINOS_ALT_X64_MAX_MAPPING_RANGES = 97` (X64PageTables.h:9) — supports 96 PE sections + 1 headers range.
- **Derived Descriptor Count for WinOS Handoff:**
  1. Kernel PE Image (up to 97 ranges: 1 headers + up to 96 sections, merged when contiguous with identical permissions).
  2. Bootstrap Arena (bitmap + pool) (1 range).
  3. Framebuffer (1 range).
  4. Transition Stack usable range (1 range).
  5. Kernel Stack (1 range).
  6. Boot Info + Architecture State + Memory Map (can be merged into 1–3 ranges if contiguous/disjoint, or up to 3 separate ranges).
  7. Resource Map v4 (1 range, optional).
  - **Total required ranges ≈ 9 to 11 ranges** for metadata + up to 97 for kernel image, well within 97 limit.
- **PE Parser vs Analyzer Limits:** The PE parser (`PeImage.h:8`) supports up to `WINOS_ALT_PE_MAX_SECTIONS = 96` sections. The mapping analyzer (`X64PageTables.h:9`) enforces a 97-range limit (96 sections + headers).
- **Safe Merging Rules:** `WinOSAltPeBuildMappingRanges` (PeImage.c) sorts sections by PageStart and merges adjacent ranges only when: (1) previous virtual end equals next virtual base, (2) previous physical end equals next physical base, (3) exact leaf flags match. Gaps and permission boundaries are never bridged. This guarantees output count ≤ SectionCount + 1 ≤ 97.

---

## Part D — Consistency & Unresolved Decisions

### D.1  Verified Consistent

| Area | Status |
|------|--------|
| **Identity-Mapping Contract** | All handoff metadata (boot info, arch state, memory map, framebuffer, stacks, bootstrap arena) validated as identity-mapped with `Present | Writable | NoExecute` (+ `CacheDisable` for framebuffer). |
| **Recursive Slot Uniqueness** | Producer fixed at 509 (X64PageTables.h:10). Kernel selects different unused PML4 index (VirtualMemoryManager.cpp:393–400). Both validated present+writable+NX. |
| **W^X Enforcement** | Analyzer rejects `Writable` without `NX` (X64PageTables.c:202–204). Kernel `MapPage` rejects `Writable` without `NX` (VirtualMemoryManager.cpp:679–681). Clone preserves NX. |
| **Physical Alias Policy** | Analyzer requires exact `LeafFlags` match (X64PageTables.c:244–246). Kernel `CompareTables` enforces identical leaf policy bits. |
| **Pool Backing** | Bootstrap arena layout validates bitmap + pool disjoint, **producer's root in pool** (BootstrapMemoryLayout.h:76–81). PMM validates bitmap backing non-USABLE (PhysicalMemoryManager.cpp:228–258). VMM pool allocator skips **kernel's** root (m_root_physical), allocates all clone pages (including new kernel root) from pool. Post-activation validator re-proves every intermediate table in pool. |
| **Large-Page Rejection** | Analyzer doesn't emit large pages. Kernel `CloneTable`/`EnsureTable`/`MapPage` all reject `EntryLargePage`. |
| **Canonical Address Enforcement** | All validation gates use `IsCanonical` / `IsCanonicalRange` (sign-bit check, no cross-hole ranges). |
| **Single-Core Atomicity** | `UnmapRange` disables local interrupts, validates full range before any PTE write, protects stack/caller/method continuation addresses. |

### D.2  Unresolved / Deferred Decisions

| Decision | Current State | Notes |
|----------|---------------|-------|
| **Large Page Support** | Explicitly rejected everywhere. | Kernel VMM is 4 KiB-only. |
| **PCID / LA57 / 5-Level Paging** | Refused at activation (`ValidateActiveKernelOwnedAddressSpace` checks CR4.LA57=0, CR4.PCIDE=0). | No path to enable without redesign. |
| **Bootstrap Pool Reserve** | Clone-only minimum plus explicit configuration reserve. | Debug startup tests require +30 pages; Release requires +0. General runtime growth remains deferred. |
| **SMP / Multi-CPU Page-Table Sync** | Not addressed. `UnmapRange` assumes single-core with interrupts disabled. | No IPI shootdown implemented. |
| **v4 Protocol Resource Reclamation** | v4 resource map validated for backing only; release conditions not acted upon. | Kernel treats v4 as diagnostic metadata. |
| **Framebuffer Transition to Driver** | Framebuffer pages remain in kernel page tables with `CacheDisable`. | Graphics driver takeover protocol not specified. |
| **Page-Table Page Reclamation** | `UnmapRange` explicitly does **not** reclaim intermediate table pages (VirtualMemoryManager.h:60–62). | Pool fragmentation over time; no compaction. |
| **Transition Stack Guard Pages** | Allocated by producer (66 pages: 1 lower, 64 usable, 1 upper), but **mapping omission verification** is pending. | Guard pages remain reserved in memory map. |
| **Kernel Stack Guard Pages** | Not implemented. Kernel stack validated as present+writable+NX but no guard page at bottom. | Could add via `UnmapPage` at `KernelStackBase - 4096`. |
| **Memory Map Growth Handling** | Producer memory map is static snapshot at `ExitBootServices`. | No hot-plug path. |

### D.3  Cross-Cutting Invariants to Audit on Any Change

1. **Every mapping validated before first read** — all `PreVmmValidate*BackingWithReader` gates called prior to metadata access.
2. **No producer page-table page is ever freed or reused by kernel** — pool allocator skips root; clone allocates fresh pages; producer hierarchy abandoned.
3. **Effective permissions are accumulator (RW=AND, US=OR, NX=OR)** — `QueryEffectivePageFlags` and `PreVmmTranslatePageWithReader` implement this consistently.
4. **Physical limit from CPUID 0x80000008 is the sole authority** — used by analyzer, PMM, VMM initialization, bootstrap layout validation.
5. **Recursive mapping is the only self-referential mechanism** — no other virtual aliases to page-table pages exist.
6. **All handoff ranges are page-disjoint** — `AreBootHandoffRangesDisjoint` (KernelEntryV2.cpp:1094–1130) enforces inclusive page-bound separation.

---

## Part E — Unresolved Implementation Prerequisites

Before any page-table writer or dynamic memory modification code is implemented, the following prerequisites remain:
1. **Producer Guard-Page Mapping Verification:** Verify that the EFI producer actually omits the transition-stack guard pages from its page tables.
2. **Kernel Stack Guard Page Allocation:** Implement post-activation guard page unmapping (`UnmapPage`) for the kernel stack bottom.
3. **VMM MapPage Quota / Growth Policy:** Establish a finite quota or pre-allocation policy for post-activation page-table pool consumption to prevent uncontrolled pool exhaustion.
4. **PE Section Merging Strategy:** Define standard merging rules for PE sections if section count approaches the 64-range analyzer limit.

**End of Inventory.**


## Part F — Bootstrap Arena Allocation Wrapper (11C-2 source checkpoint)

`EFI-Alt/BootstrapArenaUefi.c` implements the UEFI allocation boundary for the pure arena plan:

- Validates every layout field against checked page-rounding and extent arithmetic, including `BitmapBackingSize`, pool offset/size, total size, and page count.
- Requests exactly `Plan.TotalPages` contiguous `EfiLoaderData` pages using `AllocateMaxAddress`.
- Uses `min(PhysicalAddressLimitExclusive, 0x0000800000000000)` as the exclusive upper bound; passes the inclusive `effective_limit - 1` ceiling to UEFI and independently validates the returned complete extent.
- Zeroes the complete arena before returning its physical base, allocation page count, and immutable layout copy.
- Provides a release helper intended only before the first `ExitBootServices` attempt.

The wrapper assumes the firmware exposes newly allocated pages at their returned physical address before `ExitBootServices`; the independent producer must later create the explicit identity mapping. The existing EFI producer is untouched.

**Strictly not established by this wrapper:** final-map descriptor containment, one-region non-USABLE bitmap backing, root-page selection, page-table-pool consumption, v3 metadata publication, or any ExitBootServices state transition. The allocation remains an `EfiLoaderData` live allocation and must be reconciled against the exact successful final memory map.

`Tests/BootstrapArenaUefiValidation/` contains a mocked `EFI_BOOT_SERVICES` harness for allocator contract checks. Owner Debug/Release build and execution are pending; source presence is not validation evidence.


## Part G — Final EFI Memory-Map Arena Reservation Proof (11C-3)

`WinOSAltValidateBootstrapArenaMemoryMap` validates the exact successful `GetMemoryMap` snapshot supplied by the producer:

- Requires a non-null map and arena, a nonzero arena allocation, a descriptor stride at least `sizeof(EFI_MEMORY_DESCRIPTOR)`, and a map byte count divisible by that stride.
- Uses the supplied descriptor stride rather than assuming descriptors are tightly packed.
- Checks every descriptor's page count, physical alignment, page-size multiplication, and end-address addition before evaluating overlap.
- Requires the complete arena extent to be contained by exactly one `EfiLoaderData` descriptor.
- Rejects missing coverage, partial coverage, split coverage across descriptors, duplicate/overlapping coverage, and any overlapping descriptor with a different memory type.
- Returns `EFI_NOT_FOUND` when no descriptor covers the arena; malformed or contradictory coverage returns `EFI_COMPROMISED_DATA`.

This is a pure read-only snapshot validator. It does not allocate, mutate the map, call firmware services, select the root page, or perform an `ExitBootServices` transition. It must be called against the exact final map snapshot that is subsequently passed to `ExitBootServices`; any map refresh invalidates the prior proof.

The mocked host harness includes the positive single-descriptor case and negative wrong-type, partial, split, missing, duplicate-overlap, truncated-array, and undersized-stride cases. Owner Debug/Release validation is pending.


## Part H — Producer Root Page Selection and Ownership (11C-4)

`EFI-Alt/BootstrapRoot.h/.c` selects bootstrap pool page index zero as the producer PML4 root and records:
- root physical and virtual addresses (required to be identical);
- bootstrap pool physical base, size, and page count;
- root page index and an explicit selected-state marker.

The arena is validated independently before selection: bitmap rounding, bitmap/pool boundary, total extent/page count, allocation extent, page alignment, and the lower-canonical identity-mapping ceiling are re-derived with checked arithmetic. Selection fails closed for malformed arena metadata.

The root-record validator re-derives the pool bounds from the arena and rejects any record that changes the root page, root index, identity virtual address, pool base, pool extent, pool page count, or selected state. The selected root is guaranteed to be one complete 4 KiB page inside the pool.

The arena allocation path already zeroes the complete allocation, so root selection only establishes ownership metadata; it does not write page-table entries. The selected root is the **only live producer hierarchy page permitted inside the bootstrap pool**. Every non-root live PDPT/PD/PT page must remain in the separate external producer table store. Unused pool pages remain kernel VMM backing and are not counted as external capacity.

The existing `Tests/BootstrapArenaUefiValidation/` harness now compiles `BootstrapRoot.c` and covers successful selection, identity address, deterministic page-zero choice, pool ownership metadata, tampered records, malformed arena layouts, lower-canonical-limit rejection, and null arguments.

**Validation status:** source and test integration committed; owner Debug/Release build and execution pending. This task does not implement a page-table writer, external table allocation, recursive mapping, final-map external-allocation reservation, or protocol publication.


## Part I — Protocol v3 Metadata Layout Proof (11C-5)

`EFI-Alt/BootMetadata.h/.c` adds a producer-side, read-only validation boundary for the three separately allocated v3 metadata objects:

- `WINOS_BOOT_INFO` — exact logical size from the shared public ABI (184 bytes).
- `WINOS_MEMORY_REGION[]` — exact byte extent derived from the nonzero entry count and the v3 region stride (`sizeof(WINOS_MEMORY_REGION)`, 32 bytes).
- `WINOS_BOOT_X86_64_STATE` — exact logical size from the shared public ABI (56 bytes).

Each object must have its own page-aligned allocation with exactly the page count required by its logical size. Each allocation must be identity-addressed, fully below both the detected physical-address limit and the lower-canonical identity-map boundary, and pairwise disjoint at page granularity. Arithmetic for map-array sizing and allocation extents is checked before use.

The helper does not populate fields, allocate pages, inspect the EFI memory map, map pages, or publish the v3 handoff. The public `Boot/WinOSBootProtocol.h` remains unchanged; its existing ABI assertions remain authoritative for field offsets and structure sizes. The v4 declarations are not consumed.

The existing `Tests/BootstrapArenaUefiValidation/` host harness now compiles `BootMetadata.c` and covers valid dedicated allocations, non-identity addressing, shared backing, unaligned state storage, excess map allocation, physical-limit overrun, map-size multiplication overflow, zero count, and null inputs.

**Validation status:** source and test integration committed; owner Debug/Release build and execution pending. This proof is a layout gate only; it does not complete final-map translation, allocation reservation, page-table mapping, or handoff publication.


## Part J — Page-Table Builder Interface, Writer, and Independent Verification (11D-1 through 11D-3)

`EFI-Alt/PageTableBuilder.h` defines the boundary for the later hierarchy writer. It is an interface declaration only; no page-table entries are written by this task.

### Inputs and ownership

- The root is supplied as a validated `WINOS_ALT_BOOTSTRAP_ROOT_PAGE`. It is exactly page zero of the bootstrap arena pool, identity-addressed, and the **only** live producer hierarchy page allowed inside that pool.
- The external store is a caller-owned inventory of individual page descriptors (`PhysicalAddress`, `VirtualAddress`). Physical and virtual addresses must be identical. Every page in the full capacity, including reserve, must be aligned, unique, below the CPU physical limit, and disjoint from the entire bootstrap arena.
- `PageCount` represents the complete allocated external capacity, not just pages consumed. It must equal `Budget.ExternalCapacityPages`. The builder consumes exactly `Budget.ExternalPagesRequired`; the remaining guard-reserve pages stay allocated and reserved but unused.
- Mapping ranges, physical-address limit, and recursive index are passed explicitly. The builder re-runs the pure mapping-plan analyzer rather than trusting a caller-supplied budget.

### Entry and construction rules

- Four-level paging only; 4 KiB leaves only; recursive index exactly 509 for this producer.
- The recursive PML4 entry points to the root page itself. The mapping analyzer must reject any ordinary mapping range that collides with the recursive slot.
- Intermediate entries are PRESENT, WRITABLE, supervisor, non-large, and have NX clear. Leaf entries use the exact analyzed `LeafFlags`; no permission widening or merging is allowed.
- The root is the only in-pool table page. Every non-root PDPT/PD/PT page comes from the external store. The builder never allocates from or consumes spare bootstrap-pool pages.
- All request, root, plan, capacity, and complete external-page inventory checks must finish before the first page-table write. The writer performs no firmware calls or allocation.
- Construction is deterministic and budget-bounded. Build child tables before publishing root entries; the root remains unpublished until all child structures are complete. On any detected pre-publication failure, no partially reachable hierarchy may remain. External pages remain owned/reserved by the caller even if unused.

### Explicitly separate follow-on gates

- 11D-2 implements the writer against this contract.
- 11D-3 independently walks and verifies the resulting hierarchy, including recursive mapping, all requested translations, effective parent/leaf permissions, and the absence of mappings for guard pages.
- Neither gate may collapse the external table-store capacity into the bootstrap-pool capacity.


## Part K — Independent Page-Table Verification (11D-3)

`EFI-Alt/PageTableVerifier.h/.c` adds a read-only verifier that walks the completed hierarchy independently of the builder's construction loops.

The verifier:
- Re-runs the mapping-plan analyzer and checks the builder-reported budget, consumed count, reserve count, and recursive index.
- Revalidates root ownership and the complete external-store inventory, including alignment, identity addressing, ordering/uniqueness, physical/canonical limits, and disjointness from the full bootstrap arena.
- Walks every present PML4/PDPT/PD/PT entry, rejects malformed parent entries and large-page encodings, and requires every referenced non-root table page to belong to the consumed external inventory exactly once.
- Confirms every present leaf is expected, every requested page resolves to its exact physical address and flags, and parent permissions remain supervisor, writable, executable at the parent level (NX clear). Leaf permissions must exactly match the analyzed plan.
- Requires recursive slot 509 to point to the root and requires unused external reserve pages to remain empty.
- Accepts explicit forbidden virtual ranges so transition-stack guard pages can be checked for mapping omission. Forbidden ranges must not overlap any requested mapping.

The host harness now calls the verifier against the builder's output, checks a clean unmapped guard page, deliberately inserts a leaf into that guard page, and requires rejection before restoring the hierarchy.

**Validation status:** implementation and harness integration committed. Owner reported both Debug and Release runs passed. This verifier is not yet connected to an EFI application or live firmware page tables. The actual 66-page transition-stack guard ranges must be supplied by the eventual producer integration; the current host fixture proves the verifier's guard-range mechanism only.


## Part L — Verifier Adversarial Coverage and Workspace Contract (11D-4)

The verifier's external-table ownership tracking uses a caller-provided bitmap sized to `ceil(ExternalPagesRequired / 8)`, rather than a fixed internal page-count ceiling. The verifier clears only the required bitmap bytes and validates that the scratch region does not overlap the bootstrap arena or any external table page before writing to it. The page-table hierarchy itself remains read-only.

The verifier now distinguishes an unexpected virtual-to-physical translation from a leaf permission mismatch. The host harness adds corruption cases for:
- insufficient ownership bitmap capacity;
- missing leaf;
- wrong physical translation;
- wrong leaf permissions;
- user permission on an intermediate entry;
- large-page encoding at an intermediate level;
- duplicate table-page ownership;
- an unowned table-page reference;
- incorrect recursive entry;
- corrupted builder accounting.

Each corruption is restored before the next case. The existing forbidden guard-page test remains.

**Validation status:** owner reported both Debug and Release runs passed. The adversarial cases assert the specific verifier status and restore the fixture between corruptions. The caller must provide a writable scratch bitmap with the required capacity, disjoint from the arena and all table pages. The actual transition-stack guard ranges still need to be supplied by producer integration.


## Part M — External Page-Table Store Allocation Contract (11E-1)

### Allocation model

The external non-root page-table store is one contiguous UEFI page allocation. It is deliberately separate from the bootstrap arena and its page-table pool.

- Run `WinOSAltX64AnalyzeMappingPlan` first and use its exact `Budget.ExternalCapacityPages` value, including the analyzer's reserve. Do not allocate only `ExternalPagesRequired`.
- Allocate exactly that many contiguous pages with `AllocatePages(AllocateMaxAddress, EfiLoaderData, PageCount, &Address)`. The inclusive maximum is `min(PhysicalAddressLimitExclusive, 0x0000800000000000) - 1`; reject a zero effective limit and verify the returned base and complete extent with checked arithmetic.
- Zero the complete allocation before it is handed to the builder. Retain all pages, including unused reserve, as EfiLoaderData through `ExitBootServices` and kernel handoff.
- The allocation must be page-aligned, below both the CPU physical limit and lower-canonical boundary, and disjoint from the complete bootstrap arena. Each inventory entry uses `VirtualAddress == PhysicalAddress` for producer access under the current firmware mapping; this does not require an ordinary identity leaf mapping in the final producer hierarchy. Firmware allocation should already prevent overlap; the wrapper must still verify it.
- Populate the builder inventory in ascending page order: entry `i` is `{PhysicalAddress = Base + i * 4096, VirtualAddress = Base + i * 4096}`. This gives strict ordering and uniqueness without per-page allocations.

### Inventory workspace

`WINOS_ALT_X64_EXTERNAL_TABLE_PAGE[]` remains the builder-facing inventory format. The allocation wrapper does not allocate this array. Its caller supplies writable workspace with capacity for the complete external page count; the wrapper validates capacity and checked byte sizing before allocating pages, then fills the inventory only after the allocation has passed all range checks. The workspace must not overlap the arena or external allocation. It is temporary producer metadata: it must remain valid through builder and verifier calls, but it is not a kernel handoff object and need not be retained after those calls. The producer must ensure the workspace is accessible under the active firmware mapping while it is used.

### Mapping and ownership

- The external allocation is **not** added as an ordinary leaf mapping range. Before CR3 activation, the producer accesses it through the firmware's current mapping using its identity-valued inventory addresses. After CR3 activation, the kernel reads non-root producer tables through the existing recursive aliases (`VirtualMemoryManager::CloneTable` / `CompareTables`); it does not dereference their physical addresses as identity pointers. The root remains identity-mapped inside the bootstrap arena. This avoids a circular dependency in which mapping the external store would itself increase the analyzer budget used to size that store.
- The builder continues to consume exactly `ExternalPagesRequired`; the remainder stays allocated and reserved but unused. It is not required to have an ordinary leaf mapping.
- The external store never borrows pages from the bootstrap pool. The bootstrap root remains the only live producer hierarchy page inside that pool.
- The allocation record owns the base, page count, and validated physical limit needed for later validation/release. The generated inventory is a view over that allocation, not an independent owner.

### Final memory-map proof

After all allocations and metadata preparation are complete, validate the exact successful `GetMemoryMap` snapshot used for the subsequent `ExitBootServices` attempt. The full external allocation must intersect exactly one descriptor, and that descriptor must be `EfiLoaderData` and fully contain the allocation. Reject missing, partial, split, duplicate, overlapping, or wrong-type coverage. A containing descriptor may be larger than the allocation. Descriptor stride, alignment, count, and extent arithmetic must be validated just as for the bootstrap-arena proof.

The validator proves reservation in that snapshot only. Any later allocation or firmware operation that changes the map invalidates the snapshot and requires a fresh `GetMemoryMap` plus revalidation before `ExitBootServices`.

### Failure and lifetime rules

- Validate all caller arguments and workspace capacity before allocating.
- If `AllocatePages` fails, publish no allocation record and leave the caller inventory untouched.
- If firmware returns a malformed/out-of-policy extent, attempt `FreePages` immediately. If rollback succeeds, clear the record and return a compromised-data failure. If rollback fails, retain the exact base/page ownership record and return the firmware cleanup error; never report the pages as released.
- A normal release helper is permitted only before the first `ExitBootServices` attempt. Once the producer sets its monotonic `ExitBootServicesAttempted` latch, it must not call `FreePages` or any other Boot Services service except the permitted memory-map/EBS retry path.
- After a successful `ExitBootServices`, the external store remains reserved and owned by the handoff/kernel. It is not reclaimed by v4 metadata or PMM policy in this phase.

### Required host-harness coverage

Test exact allocation count and type, bounded `AllocateMaxAddress` ceiling, zeroing, ascending identity inventory, insufficient/overflowing workspace, malformed returned base/extent, arena overlap, allocation failure, successful rollback, failed rollback with ownership retained, release-state clearing, and final-map exact/partial/split/missing/duplicate/wrong-type/malformed descriptor cases. Test both Debug and Release.

### 11E-2 implementation status

Added `EFI-Alt/ExternalTableStoreUefi.h/.c` and the isolated `Tests/ExternalTableStoreUefiValidation/` project.

The wrapper validates the analyzer budget shape and caller inventory capacity, allocates exactly the complete external capacity as one bounded contiguous `EfiLoaderData` extent, zeroes it, and fills the caller inventory in ascending identity-addressed order. It verifies disjointness from the full bootstrap arena and inventory workspace. The final-map validator checks the allocation inventory and requires exactly one containing `EfiLoaderData` descriptor. The release helper refuses release after the caller's `ExitBootServicesAttempted` latch is set and preserves ownership on `FreePages` failure.

**Important mapping rule:** external non-root table pages are not ordinary leaf mappings. The producer accesses them through the current firmware mapping before CR3 activation; the kernel accesses them through recursive aliases afterward. The root remains identity-mapped in the bootstrap arena.

Host coverage includes allocation mode/type/count/ceiling, zeroing, inventory order and identity, workspace capacity and overlap, malformed returned extents, allocation and rollback failures, release latch behavior, final-map exact/larger/partial/split/missing/duplicate/wrong-type/malformed cases, and tampered inventory/budget metadata.

**Validation status: CLOSED.** Owner reported that both Debug and Release runs passed. 11E-2 is owner-validated. The external allocation, inventory, memory-map validator, rollback ownership, and post-EBS release gate are covered by the passing host harness.

## Part N — Combined Final Memory-Map Reservation Gate (11E-3)

The producer must validate the bootstrap arena and external page-table store against the **same exact successful GetMemoryMap snapshot** immediately before the first ExitBootServices attempt.

The integration gate must:
- Accept one memory-map pointer, byte size, and descriptor stride, plus the validated bootstrap-arena and external-table-store allocation records.
- Invoke both existing reservation validators against that same snapshot; do not duplicate or weaken their descriptor parsing rules.
- Reject null/malformed records and propagate the first precise validation failure.
- Explicitly prove the two allocation extents are mutually disjoint, even though the allocation wrappers already check this during allocation. The final gate is a fresh proof over the records that will be handed off.
- Perform no allocation, freeing, memory-map mutation, UEFI service call, or metadata write. It is a read-only validation operation.
- Be called after all producer allocations and metadata preparation are complete. If any subsequent operation changes the memory map, the producer must obtain a fresh map and rerun the gate before ExitBootServices.
- Remain separate from the monotonic ExitBootServices-attempt latch and EBS retry loop. The caller sets the latch before the first attempt and may use only the permitted GetMemoryMap/ExitBootServices retry path afterward.
- Keep protocol v3 active, v4 validation-only, the existing EFI producer untouched, and PMM reclamation unchanged.

Host tests must cover a valid shared snapshot, either reservation missing, wrong descriptor type, partial/split/duplicate coverage, malformed descriptor sizing, overlapping allocation records, and invalid allocation metadata. Both Debug and Release must pass before closure.

**11E-3 is an integration proof only.** It does not create the alternate EFI application, acquire the final map itself, call ExitBootServices, publish v3 metadata, or activate the independent producer.


### 11E-3 implementation checkpoint

Added `EFI-Alt/FinalMemoryMap.h/.c` with `WinOSAltValidateFinalMemoryMapReservations`. The helper accepts one map snapshot and both allocation records, checks descriptor-array shape, validates both allocation extents with checked arithmetic, rejects overlap between the arena and external store, then invokes the existing bootstrap-arena and external-store reservation validators against the same map pointer, size, and stride. It performs no allocation, UEFI service call, freeing, or memory-map mutation.

The `ExternalTableStoreUefiValidation` host project now compiles the integration helper and bootstrap-arena validator. Added shared-snapshot success, missing-arena, missing-external-store, overlap, malformed allocation-record, malformed snapshot-size, and propagated wrong-type cases. Existing external-store descriptor adversarial cases remain in the same harness.

**Validation status:** implementation and harness committed; owner Debug/Release build and execution pending. Run `Tests\\ExternalTableStoreUefiValidation\\Run-ExternalTableStoreUefiValidation.cmd Debug` and `Tests\\ExternalTableStoreUefiValidation\\Run-ExternalTableStoreUefiValidation.cmd Release`. Do not close 11E-3 until both pass.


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

Added:
- `EFI-Alt/EbsAttemptState.h`
- `EFI-Alt/EbsAttemptState.c`
- `Tests/EbsAttemptStateValidation/EbsAttemptStateValidation.c`
- `Tests/EbsAttemptStateValidation/EbsAttemptStateValidation.vcxproj`
- `Tests/EbsAttemptStateValidation/Run-EbsAttemptStateValidation.cmd`

The pure state helper tracks the monotonic first-attempt latch, current map key, whether a snapshot is available and validated, whether an ExitBootServices call is in flight, snapshot generation, and terminal outcome. It performs no firmware calls. The caller must call `WinOSAltEbsMarkMapValidated` only after `WinOSAltValidateFinalMemoryMapReservations` succeeds on the exact snapshot associated with that map key.

A successful first `WinOSAltEbsBeginExitAttempt` sets the latch and marks the call in flight. `EFI_INVALID_PARAMETER` invalidates the consumed snapshot and permits only a fresh map/validation cycle; success enters a terminal exited state; other errors enter a terminal failed state. Explicit fail-closed transition is available for map-buffer exhaustion or validation failure. There is no reset transition.

The dedicated host harness covers initial state, map-key matching, validation-before-attempt, monotonic latch through stale-key retry, snapshot invalidation and refresh, success terminality, non-retryable error terminality, and fail-closed paths.

**Validation status:** source and harness committed; owner Debug/Release build and execution pending. Run `Tests\\EbsAttemptStateValidation\\Run-EbsAttemptStateValidation.cmd Debug` and `Tests\\EbsAttemptStateValidation\\Run-EbsAttemptStateValidation.cmd Release`. Do not close 11E-4 until both pass.

**Boundary:** this helper proves state transitions only. It cannot itself enforce firmware call ordering; the eventual producer caller must restrict post-latch Boot Services use to GetMemoryMap and ExitBootServices, pre-size the map buffer before the latch, and run the combined final-map gate for each snapshot.


## Part O — ExitBootServices Attempt-State and Retry Contract (11E-4)

`EFI-Alt/EbsAttemptState.h/.c` provides a pure state machine for the irreversible EBS boundary. It tracks the monotonic attempt latch, current map key, whether the associated snapshot has passed final reservation validation, an in-flight EBS call, snapshot generation, and terminal outcome.

The caller must record each successful `GetMemoryMap` result, run `WinOSAltValidateFinalMemoryMapReservations` against that exact snapshot, and only then mark the snapshot validated and begin an EBS attempt. The first begin operation sets the latch. `EFI_INVALID_PARAMETER` invalidates the consumed snapshot and permits a fresh map/validation cycle; success and all other EBS errors are terminal. Explicit fail-closed transitions cover map-buffer exhaustion and validation failure. No firmware services are called by this helper, and no latch-reset transition exists.

**Validation status: CLOSED.** Owner reported Debug and Release runs passed for `Tests/EbsAttemptStateValidation/Run-EbsAttemptStateValidation.cmd`.

**Boundary:** this is a host-side state-transition proof, not a live firmware service-ordering guarantee. The eventual producer must pre-size and retain its map buffer before the latch, then enforce the restricted post-latch `GetMemoryMap`/`ExitBootServices` sequence.

## Part P — Pre-EBS Memory-Map Buffer Preparation (11E-5)

The eventual producer needs a memory-map buffer that remains at a fixed address and capacity after the first EBS attempt. A stale map key can require another `GetMemoryMap` call, but the producer must not allocate a larger buffer after the attempt latch is set.

11E-5 will define and implement a bounded preparation helper that:
- Uses successful map-sizing information and the firmware-reported descriptor stride, with checked arithmetic.
- Reserves explicit descriptor-growth headroom before the EBS boundary.
- Handles descriptor-stride changes and rejects zero, malformed, or overflowing sizes.
- Establishes stable buffer address/capacity and explicit ownership.
- Permits allocation, growth, and release only before the attempt latch; after latch, buffer identity and capacity are immutable and release is prohibited.
- Fails closed if the prepared capacity is insufficient; it must never allocate a replacement buffer during a stale-key retry.
- Includes Debug/Release host coverage for sizing, headroom, overflow, growth, capacity, stride changes, latch gating, and ownership preservation.

**Scope:** no alternate EFI application, no live `GetMemoryMap`/`ExitBootServices` loop, no v3 ABI change, no v4 activation, and no PMM reclamation.


### 11E-5 implementation checkpoint — owner validation pending

Added `EFI-Alt/MapBufferPreparation.h/.c` as a pure preparation/ownership policy helper. `WinOSAltCalculateMapBufferPlan` derives the required descriptor count using ceiling division, requires explicit nonzero descriptor-growth headroom, uses checked arithmetic for the descriptor capacity, and rounds the final capacity to whole 4 KiB pages.

The caller owns actual UEFI page allocation. `WinOSAltAdoptMapBuffer` records a validated caller allocation in an initialized empty ownership record and checks page alignment, allocation extent, and planned capacity. Before the EBS latch, the caller may prepare a larger replacement plan and perform replacement/release operations. After `WinOSAltMapBufferMarkExitAttempted`, the address/capacity are frozen: release and replacement are denied. `WinOSAltValidateMapBufferResult` requires the prepared descriptor stride and rejects a returned map larger than the fixed capacity. Ownership is cleared only after the caller confirms that pre-latch `FreePages` succeeded.

The dedicated `Tests/MapBufferPreparationValidation` harness covers required-size ceiling division, explicit headroom, page rounding, arithmetic overflow, larger growth planning, descriptor-stride changes, capacity exhaustion, retry against the same buffer, post-latch immutability, and ownership preservation/release policy.

**Validation status:** implementation and host harness committed; owner Debug/Release execution pending. This helper performs no UEFI allocation/free and does not exercise live firmware ordering. The future producer must allocate the planned pages before the latch and coordinate the buffer freeze with the 11E-4 attempt-state transition.


## Part Q — Pre-EBS Memory-Map Buffer Preparation (11E-5)

`EFI-Alt/MapBufferPreparation.h/.c` implements the pure sizing and ownership-policy layer for the eventual map buffer.

- The planner uses descriptor-count ceiling division, explicit nonzero growth headroom, checked arithmetic, and 4 KiB page rounding.
- The caller allocates pages and adopts the resulting page range into an initialized ownership record.
- The policy validates returned map byte count and descriptor stride, rejects insufficient capacity, and freezes buffer identity/capacity after the monotonic EBS-attempt latch.
- Pre-latch replacement/release is permitted by policy; post-latch replacement and release are denied. Ownership is cleared only after the caller confirms successful release.
- The helper makes no UEFI calls and performs no allocation/free.

The dedicated `Tests/MapBufferPreparationValidation` host harness covers sizing, headroom, rounding, overflow, growth planning, malformed stride, capacity exhaustion, stable retry use, latch immutability, and ownership behavior.

**Validation status: CLOSED.** Owner reported both Debug and Release test runs passed.

**Boundary:** this is a validated planner and ownership policy, not an allocator. The next layer must implement real UEFI page allocation, transactional pre-latch growth, rollback ownership, and release. It must not replace or release the buffer after the EBS-attempt latch.


## Part R — UEFI Map-Buffer Allocation and Transactional Growth (11E-6)

`EFI-Alt/MapBufferUefi.h/.c` wraps the pure 11E-5 planner and ownership policy with narrow UEFI page-allocation operations.

- Initial allocation requests exactly the planned page count as `EfiLoaderData` with `AllocateMaxAddress`, capped by the validated physical limit and lower-canonical boundary.
- The complete returned extent is checked for page alignment, physical/canonical bounds, and `UINTN` addressability. The allocation is zeroed before its ownership record is published.
- Pre-latch growth allocates/adopts a replacement first. The old buffer remains active unless the replacement is secured and the old allocation is successfully released.
- If old-buffer release fails, replacement rollback is attempted. If rollback also fails, the replacement is retained in a pending-cleanup ownership record and further growth/EBS-latch entry is blocked.
- Release cleans pending ownership and then active ownership; each record is preserved when its corresponding `FreePages` call fails.
- The wrapper denies growth and release after the 11E-5 monotonic EBS-attempt latch.

The isolated `Tests/MapBufferUefiValidation` mocked harness covers allocation mode/type/count/ceiling, zeroing, malformed extents, rollback success/failure, transactional growth, ownership retention, cleanup, and post-latch denial.

**Validation status: CLOSED.** Owner reported both Debug and Release runs passed for `Tests/MapBufferUefiValidation/Run-MapBufferUefiValidation.cmd`.

**Boundary:** this task validates UEFI page allocation, ownership, rollback, and pre-latch growth through a mocked host harness. It does not call `GetMemoryMap` or `ExitBootServices` and does not create the alternate EFI application.


## Part S — Producer-side Memory-Map and ExitBootServices Orchestration (11E-7)

`EFI-Alt/EbsOrchestration.h/.c` provides a bounded orchestration seam over the previously validated reservation, attempt-state, and map-buffer components.

- The firmware-operation interface exposes exactly two callbacks: `GetMemoryMap` and `ExitBootServices`. The orchestration layer receives no Boot Services table and has no path to allocation, release, logging, console, or unrelated firmware operations.
- Each successful map snapshot is checked against the fixed map-buffer capacity and exact prepared descriptor stride, and must report the supported EFI memory-descriptor version.
- The exact same snapshot is passed through the combined arena/external-table-store reservation proof. A separate proof requires the map buffer allocation itself to be fully contained by exactly one `EfiLoaderData` descriptor and disjoint from the arena and external store.
- Only after all proofs pass is the exact map key recorded and marked validated. The map buffer's monotonic EBS freeze is set immediately before the first attempt.
- `EFI_INVALID_PARAMETER` from EBS invalidates the consumed snapshot; the bounded retry loop obtains a fresh map and repeats every proof using the unchanged map-buffer address and capacity. Success is terminal Exited; every other EBS error is terminal failure.
- Insufficient capacity, malformed descriptor metadata/version, or any missing/partial/split/duplicate/wrong-type reservation fails closed without an EBS call. Retry exhaustion also enters a terminal failed state.
- The isolated `Tests/EbsOrchestrationValidation` harness uses mocked firmware callbacks and exercises stale-key retries, map-key pairing, fixed buffer identity/capacity, operation ordering, retry exhaustion, malformed map results, all three required reservations, and terminal error paths.

**Validation status: CLOSED.** Owner reported that both Debug and Release runs passed for `Tests/EbsOrchestrationValidation/Run-EbsOrchestrationValidation.cmd`. The mocked orchestration harness validates bounded stale-key retries, exact map-key/snapshot pairing, fixed buffer identity/capacity, strict GetMemoryMap/ExitBootServices operation ordering, all three required reservations, malformed map rejection, retry exhaustion, and terminal error paths.

**Boundary:** this is a host-side mocked orchestration proof, not live firmware integration. It does not add an alternate EFI application or modify the original producer, protocol v3, v4 activation, or PMM reclamation policy.
