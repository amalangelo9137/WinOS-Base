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
| **Lifetime** | Persists for kernel lifetime. Bitmap backing never freed (marked allocated in PMM). Pool pages allocated by kernel VMM `AllocateTable` (skips root page initially, then allocates all clone pages including new root). |
| **Ownership** | Producer donates the physical range and **places the producer's root PML4 page inside the pool**. Kernel owns allocation decisions within the pool (bitmap, all page-table pages for clone hierarchy). Non-root producer table pages and leaf frames are **not** in the pool — they are separate producer allocations. |

---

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
| **Boot-Time Proof** | Kernel validates usable range identity-mapping. Producer allocation ensures guard pages exist but **are not mapped** in producer page tables. |
| **Permissions (Effective)** | Usable range: `Present | Writable | NoExecute`. **Guard pages: unmapped (not present in producer page tables)**. |
| **Backing** | Producer allocates 66 contiguous pages via `AllocateAnyPages` (EfiLoaderData): 1 lower guard, 64 usable (256 KiB), 1 upper guard. All pages reserved in memory map (non-USABLE). Only usable 64 pages are identity-mapped in producer page tables. |
| **Lifetime** | Used until kernel switches to `KernelStackBase` (immediately after CR3 transition). Guard pages remain allocated but unmapped throughout. |
| **Ownership** | Producer allocates full 66-page range; kernel uses only usable range briefly. Guard pages never mapped by producer. |

---
### A.8  Kernel Stack

| Field | Value |
|-------|-------|
| **Logical Role** | Permanent kernel stack for the bootstrap processor. Top (`KernelStackBase + KernelStackSize`) passed in R8 at entry. |
| **Describing Structure** | `ArchitectureState.KernelStackBase` + `KernelStackSize`. |
| **Validation Gate** | `PreVmmValidateIdentityRangeWithReader(KernelStackBase, KernelStackSize, 4096, ..., true, true)` (KernelEntryV2.cpp:1325–1329). Entry scalar validation also checks 16-byte alignment of stack top (KernelEntryV2.cpp:1056–1058). |
| **Boot-Time Proof** | Same as validation gate. |
| **Permissions (Effective)** | `Present | Writable | NoExecute`. **No guard page implemented**. |
| **Backing** | Producer-reserved pages, non-USABLE. |
| **Lifetime** | Kernel lifetime (bootstrap processor). |
| **Ownership** | Producer allocates; kernel owns exclusively after entry. |
| **Guard Page Status** | **Unimplemented**. No guard page at `KernelStackBase - 4096` (bottom of stack growing down). Could be added post-activation via `UnmapPage(KernelStackBase - 4096)` once kernel VMM is active. Current validation does not reserve or check for guard page. |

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
| **Boot-Time Proof** | `WinOSAltPeLoadImage` succeeds; kernel entry finds `EntryPoint` at `AllocationBase + EntryPointRva` (PeLoader.c:266). |
| **Permissions (Effective)** | Per-section, enforced by mapping plan: `.text` → `Present | NoExecute` (RX). `.rdata`/`.data` → `Present | Writable | NoExecute` (RW, NX). `.reloc` → `Present | NoExecute` (R, NX) if read-only. **W^X enforced**: no section may have both Write and Execute. Analyzer rejects `Writable` without `NX`. |
| **Backing** | Producer-allocated via `AllocateAddress` (preferred base) or `AllocateMaxAddress` (bounded fallback below physical limit). Identity-mapped at allocation base. Non-USABLE in memory map. |
| **Lifetime** | Kernel lifetime. Relocations applied once at load. Entry point called after CR3 transition. |
| **Ownership** | Producer allocates and maps; kernel executes. |
| **Mapping Topology** | Contiguous virtual range `[AllocationBase, AllocationBase + SizeOfImage)` identity-mapped to physical pages. Section alignment = `SectionAlignment` (power of two, ≥ 4 KiB, multiple of 4 KiB). Each section occupies page-aligned spans: `PageStart = VirtualAddress & ~0xFFF`, `PageEnd = AlignUp(VirtualAddress + MappedSize, 4096)`. Gaps between sections and section tails (VirtualSize > RawSize) are zero-filled by loader (PeLoader.c:234). |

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
| **Allocation** | One `AllocateTable` call per non-leaf producer table page. Pool allocator skips root physical page. |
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
| **Reserve** | `ceil(external / 4)`, minimum 4 pages (X64PageTables.c:272–276). **Pool reserve for kernel's clone allocation fragmentation.** |
| **External Capacity** | `external + reserve`. **Total pool capacity needed for kernel's clone of producer tables.** |
| **Kernel Clone Targets** | `KernelClonePagesRequired = external` (one destination pool page per producer non-root table). |
| **Bootstrap Pool Minimum** | `1 (kernel root) + external` (X64PageTables.c:292–294). **Absolute minimum pool size: 1 for kernel root + clone targets.** |
| **Future-Growth Reserve** | **Not included** in analyzer budget. Separate policy decision required at pool creation time. |
| **Pool Allocator Skip** | `AllocateTable` skips `m_root_physical` (VirtualMemoryManager.cpp:593) — **kernel's** root page is never reallocated as child table. The **producer's** root page is in the pool but becomes inert after CR3 switch; the kernel's new root is allocated from pool via `AllocateTable`. |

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
- **Pre-activation**: `1 (kernel root) + ExternalPagesRequired` pages consumed deterministically by clone.
- **Post-activation**: Each *new* virtual mapping that crosses an unmapped page-table boundary consumes 1 pool page per missing level (max 3: PDPT→PD→PT). First mapping in a new 512 GiB region (PML4 index) consumes 3 pages; subsequent in same PDPT consume ≤2, etc.

**Bounded Reserve Analysis**:
- **No finite upper bound exists** in current implementation. `MapPage` can be called arbitrarily many times with distinct virtual addresses, each potentially allocating new table pages until pool exhaustion.
- The analyzer's `ExternalReservePages` (25%/min 4) is a *heuristic* for kernel's post-activation growth, not a proven bound.
- **Why no finite bound**: Kernel VMM exposes general-purpose `MapPage`/`UnmapPage` API with no quota. Any kernel component could create mappings in unused canonical regions. The 512 PML4 entries × 512 PDPT × 512 PD × 512 PT theoretical maximum is astronomically larger than any practical pool.
- **Practical limit**: Pool size is fixed at producer donation time (`arena.PageTablePoolSize`). Growth stops at pool exhaustion (`AllocateTable` returns false). The reserve is a policy choice at pool creation, not a derived bound.

**Recommendation**: If a strict bound is required, either:
1. Cap `MapPage` calls via explicit quota per subsystem, or
2. Pre-allocate all anticipated page-table pages during `BuildKernelOwnedAddressSpace` and disable `EnsureTable` allocation thereafter.

### B.4  Activation & Post-Activation Validation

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
| `ExternalReservePages` | `ceil(ExternalPagesRequired / 4)`, min 4 | **≥25% reserve** for allocator fragmentation / growth **within the pool**. |
| `ExternalCapacityPages` | `ExternalPagesRequired + ExternalReservePages` | **Total pool capacity needed for kernel's clone of producer tables** (not producer consumption). |
| `KernelClonePagesRequired` | `ExternalPagesRequired` | One kernel pool page per producer non-root table (clone target). |
| `BootstrapPoolMinimumPages` | `1 + KernelClonePagesRequired` | **Absolute minimum** pool size: 1 for kernel root + clone targets for all producer non-root tables. |

**Key Invariants:**
- All counts use **flattened index intervals** with union-of-overlapping-ranges semantics (X64PageTables.c:93–139). Shared ancestors counted once.
- Physical alias rule: overlapping physical ranges allowed **only when `LeafFlags` match exactly** (X64PageTables.c:244–246). Prevents W^X or cache-policy weakening via aliasing.
- Recursive slot (509) excluded from mapping ranges (X64PageTables.c:214–215).
- Pool allocator in VMM skips `m_root_physical` (VirtualMemoryManager.cpp:593) — the **kernel's** root page is never reallocated as a child table. The **producer's** root page is in the pool but becomes inert after CR3 switch; the kernel's new root is allocated from pool via `AllocateTable`.
- **Critical distinction:** `ExternalPagesRequired` counts producer table pages *outside* the pool. `BootstrapPoolMinimumPages` is the *kernel's* pool requirement (root + clone targets), which must be ≤ the pool size donated by producer.

---
### C.1  Analyzer Count Verification (Test Harness)

The test harness (`Tests/X64PageTablePlanValidation/X64PageTablePlanValidation.c`) validates distinct ancestor counting:

| Test Case | Ranges | Expected Distinct Counts | Assertion |
|-----------|--------|-------------------------|-----------|
| Single page | 1 page at 0x100000 | PML4=1, PDPT=1, PD=1, PT=1, External=3 | Lines 46–58 |
| Cross 2 MiB boundary | 2 pages spanning 2 MiB | PDPT=1, PD=1, PT=2 | Lines 60–65 |
| Cross 1 GiB boundary | 2 pages spanning 1 GiB | PDPT=1, PD=2, PT=2 | Lines 67–72 |
| Cross 512 GiB boundary | 2 pages spanning 512 GiB | PDPT=2, PD=2, PT=2 | Lines 74–79 |
| Adjacent ranges (same PT) | 2 pages at 0x400000, 0x401000 | External=3 (shared all ancestors) | Lines 81–86 |
| Separate PT regions | 2 pages at 0x400000, 0x600000 | PDPT=1, PD=1, PT=2 | Lines 88–95 |
| Different PML4 slots | 2 pages at 0x4000000000, 0x10000000000 | PDPT=2, PD=2, PT=2 | Lines 97–104 |

**64-Range Limit Sufficiency:**
- `WINOS_ALT_X64_MAX_MAPPING_RANGES = 64` (X64PageTables.h:9)
- Typical producer mappings: kernel PE (1), bootstrap arena (1), framebuffer (1), transition stack (1), kernel stack (1), boot info + arch state + memory map (3), resource map v4 (1) = **~9 ranges maximum**.
- The 64-range limit provides >7× headroom for additional metadata ranges.
- Each range can span arbitrary length (entire framebuffer, multi-MiB stack), so limit is on *distinct mapping descriptors*, not coverage.
- Test harness uses array of 3 ranges for boundary-crossing tests; real producer uses ≤10 distinct ranges.

---

## Part D — Consistency & Unresolved Decisions

### D.1  Verified Consistent

| Area | Status |
|------|--------|
| **Identity-Mapping Contract** | All handoff metadata (boot info, arch state, memory map, framebuffer, stacks, bootstrap arena) validated as identity-mapped with `Present | Writable | NoExecute` (+ `CacheDisable` for framebuffer). |
| **Recursive Slot Uniqueness** | Producer fixed at 509 (X64PageTables.h:10). Kernel selects different unused PML4 index (VirtualMemoryManager.cpp:393–400). Both validated present+writable+NX. |
| **W^X Enforcement** | Analyzer rejects `Writable` without `NX` (X64PageTables.c:202–204). Kernel `MapPage` rejects `Writable` without `NX` (VirtualMemoryManager.cpp:679–681). Clone preserves NX. |
| **Physical Alias Policy** | Analyzer requires exact `LeafFlags` match (X64PageTables.c:244–246). Kernel `CompareTables` enforces identical leaf policy bits. |
| **Pool Backing** | Bootstrap arena layout validates bitmap + pool disjoint, **producer's root in pool** (BootstrapMemoryLayout.h:76–81). PMM validates bitmap backing non-USABLE (PhysicalMemoryManager.cpp:228–258). VMM pool allocator skips **kernel's** root (m_root_physical), allocates all clone pages (including new kernel root) from pool. Post-activation validator re-proves every intermediate table in pool. **Non-root producer tables and leaf frames are separate producer allocations outside the pool.** |
| **Large-Page Rejection** | Analyzer doesn't emit large pages. Kernel `CloneTable`/`EnsureTable`/`MapPage` all reject `EntryLargePage`. |
| **Canonical Address Enforcement** | All validation gates use `IsCanonical` / `IsCanonicalRange` (sign-bit check, no cross-hole ranges). |
| **Single-Core Atomicity** | `UnmapRange` disables local interrupts, validates full range before any PTE write, protects stack/caller/method continuation addresses. |

### D.2  Unresolved / Deferred Decisions

| Decision | Current State | Notes |
|----------|---------------|-------|
| **Large Page Support** | Explicitly rejected everywhere. | Kernel VMM is 4 KiB-only. Adding 2 MiB/1 GiB support would require changes to `CloneTable`, `CompareTables`, `EnsureTable`, `MapPage`, analyzer. |
| **PCID / LA57 / 5-Level Paging** | Refused at activation (`ValidateActiveKernelOwnedAddressSpace` checks CR4.LA57=0, CR4.PCIDE=0). | No path to enable without redesign of recursive mapping and pool tracking. |
| **Future-Growth Pool Reserve** | Not included in analyzer budget (`BootstrapPoolMinimumPages` is clone-only minimum). | Pool creation policy (in `Initialize`) must add reserve explicitly. Current `Initialize` passes `arena.PageTablePoolSize` as-is from producer. **No finite bound on post-activation growth** — `MapPage` allocates on-demand via `EnsureTable`/`AllocateTable` until pool exhaustion. Reserve is a heuristic, not a derived limit. |
| **SMP / Multi-CPU Page-Table Sync** | Not addressed. `UnmapRange` assumes single-core with interrupts disabled. | `InvalidatePage` uses `__invlpg` (local only). No IPI shootdown, no shared PTE locking. |
| **v4 Protocol Resource Reclamation** | v4 resource map validated for backing only; `WINOS_BOOT_RELEASE_*` conditions not acted upon. | Kernel treats v4 as diagnostic metadata. No reclamation of producer-owned pages implemented. |
| **Framebuffer Transition to Driver** | Framebuffer pages remain in kernel page tables with `CacheDisable`. | Graphics driver takeover protocol not specified. |
| **Page-Table Page Reclamation** | `UnmapRange` explicitly does **not** reclaim intermediate table pages (VirtualMemoryManager.h:60–62). | Pool fragmentation over time; no compaction or free-list for table pages. |
| **Transition Stack Guard Pages** | **Implemented by producer, not mapped.** `WinOSAltAllocateTransitionStack` allocates 1 lower + 1 upper guard page; only 64 usable pages identity-mapped. Kernel validation covers usable range only. | Guard pages remain allocated (reserved in memory map) but never mapped. |
| **Kernel Stack Guard Pages** | Not implemented. Kernel stack validated as present+writable+NX but no guard page at bottom. | Could add via `UnmapPage` at `KernelStackBase - 4096` after activation. Current producer allocation does not reserve guard page. |
| **Memory Map Growth Handling** | Producer memory map is static snapshot at `ExitBootServices`. | No hot-plug or runtime memory map update path. |

### D.3  Cross-Cutting Invariants to Audit on Any Change

1. **Every mapping validated before first read** — all `PreVmmValidate*BackingWithReader` gates called prior to metadata access.
2. **No producer page-table page is ever freed or reused by kernel** — pool allocator skips root; clone allocates fresh pages; producer hierarchy abandoned.
3. **Effective permissions are accumulator (RW=AND, US=OR, NX=OR)** — `QueryEffectivePageFlags` and `PreVmmTranslatePageWithReader` implement this consistently.
4. **Physical limit from CPUID 0x80000008 is the sole authority** — used by analyzer, PMM, VMM initialization, bootstrap layout validation.
5. **Recursive mapping is the only self-referential mechanism** — no other virtual aliases to page-table pages exist.
6. **All handoff ranges are page-disjoint** — `AreBootHandoffRangesDisjoint` (KernelEntryV2.cpp:1094–1130) enforces inclusive page-bound separation.

---

**End of Inventory.** This document reflects the codebase state as of the second-architect review baseline. Any change to mapping topology, validation gates, or pool policy must update the corresponding section above.