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
| **Backing** | Producer-allocated page-table pages (PML4, PDPT, PD, PT) plus leaf frames. All page-table pages reside in the bootstrap arena's **page-table pool** sub-range (see A.2). |
| **Lifetime** | Established by producer before `ExitBootServices`. Cloned by kernel during `BuildKernelOwnedAddressSpace`. Producer hierarchy becomes inert after CR3 switch; kernel never writes back into it. |
| **Ownership** | Producer owns the original hierarchy and its page-table storage. Kernel owns the **clone** and the pool pages that back it. |

---

### A.2  Bootstrap Arena (Identity-Mapped)

| Field | Value |
|-------|-------|
| **Logical Role** | Contiguous physical region donated by producer; contains bitmap backing + page-table pool. Identity-mapped so kernel can use physical addresses directly as virtual pointers during early bootstrap. |
| **Describing Structure** | `WINOS_BOOTSTRAP_MEMORY` inside `WINOS_BOOT_INFO` (Boot/WinOSBootProtocol.h). Fields: `PhysicalAddress`, `VirtualAddress` (== PhysicalAddress), `Size`, `BitmapOffset`, `BitmapSize`, `PageTablePoolOffset`, `PageTablePoolSize`. |
| **Validation Gate** | `ValidateBootstrapMemoryLayout` (Kernel/Memory/BootstrapMemoryLayout.h:39). Checks: page-aligned base/size/offsets, canonical virtual range, within CPU physical limit, bitmap and pool sub-ranges disjoint, bitmap backing rounded up to page size, pool ≥ 1 page, root page table inside pool. |
| **Boot-Time Proof** | `PreVmmValidateIdentityRangeWithReader(arena.VirtualAddress, arena.Size, 4096, ..., true, true)` (KernelEntryV2.cpp:1342–1346). Proves every arena page is present, writable, NX, identity-mapped. |
| **Permissions (Effective)** | `Present | Writable | NoExecute` (kernel metadata policy). No `User`, no `CacheDisable`. |
| **Backing** | Producer-reserved physical pages (type ≠ `WINOS_MEMORY_USABLE`). Bitmap backing pages explicitly validated as non-USABLE (PhysicalMemoryManager.cpp:228–258). |
| **Lifetime** | Persists for kernel lifetime. Bitmap backing never freed (marked allocated in PMM). Pool pages allocated by kernel VMM `AllocateTable` (skips root page). |
| **Ownership** | Producer donates the physical range. Kernel owns allocation decisions within it (bitmap, pool). |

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
| **Describing Structure** | `ArchitectureState.StackBase` + `StackSize` (WINOS_BOOT_X86_64_STATE). |
| **Validation Gate** | `PreVmmValidateIdentityRangeWithReader(StackBase, StackSize, 4096, ..., true, true)` (KernelEntryV2.cpp:1321–1329). |
| **Boot-Time Proof** | Same as validation gate. |
| **Permissions (Effective)** | `Present | Writable | NoExecute`. |
| **Backing** | Producer-reserved pages, non-USABLE. |
| **Lifetime** | Used until kernel switches to `KernelStackBase` (immediately after CR3 transition). Then unused. |
| **Ownership** | Producer allocates; kernel uses briefly. |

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

### A.10  Kernel VMM Clone Hierarchy (Post-Activation)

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
| **External Producer Tables** | `PdptPagesRequired + PdPagesRequired + PtPagesRequired` (X64PageTables.c:266–269). Distinct ancestor paths after interval union. |
| **Reserve** | `ceil(external / 4)`, minimum 4 pages (X64PageTables.c:272–276). |
| **External Capacity** | `external + reserve`. |
| **Kernel Clone Targets** | `KernelClonePagesRequired = external` (one destination page per producer table). |
| **Bootstrap Pool Minimum** | `1 (root) + external` (X64PageTables.c:292–294). |
| **Future-Growth Reserve** | **Not included** in analyzer budget. Separate policy decision required at pool creation time. |
| **Pool Allocator Skip** | `AllocateTable` skips `m_root_physical` (VirtualMemoryManager.cpp:593), so root page is never reallocated as child table. |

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
| `RootPagesRequired` | 1 | Producer PML4 (root). |
| `ExternalPagesRequired` | `Pdpt + Pd + Pt` | **Total non-root producer table pages**. |
| `ExternalReservePages` | `ceil(ExternalPagesRequired / 4)`, min 4 | **≥25% reserve** for allocator fragmentation / growth. |
| `ExternalCapacityPages` | `ExternalPagesRequired + ExternalReservePages` | Total pages producer hierarchy may consume from bootstrap pool. |
| `KernelClonePagesRequired` | `ExternalPagesRequired` | One kernel pool page per producer table (clone target). |
| `BootstrapPoolMinimumPages` | `1 + KernelClonePagesRequired` | **Absolute minimum** pool size to clone current hierarchy. |

**Key Invariants:**
- All counts use **flattened index intervals** with union-of-overlapping-ranges semantics (X64PageTables.c:93–139). Shared ancestors counted once.
- Physical alias rule: overlapping physical ranges allowed **only when `LeafFlags` match exactly** (X64PageTables.c:244–246). Prevents W^X or cache-policy weakening via aliasing.
- Recursive slot (509) excluded from mapping ranges (X64PageTables.c:214–215).
- Pool allocator in VMM skips root page → effective usable pool = `BootstrapPoolMinimumPages - 1` for child tables.

---

## Part D — Consistency & Unresolved Decisions

### D.1  Verified Consistent

| Area | Status |
|------|--------|
| **Identity-Mapping Contract** | All handoff metadata (boot info, arch state, memory map, framebuffer, stacks, bootstrap arena) validated as identity-mapped with `Present | Writable | NoExecute` (+ `CacheDisable` for framebuffer). |
| **Recursive Slot Uniqueness** | Producer fixed at 509 (X64PageTables.h:10). Kernel selects different unused PML4 index (VirtualMemoryManager.cpp:393–400). Both validated present+writable+NX. |
| **W^X Enforcement** | Analyzer rejects `Writable` without `NX` (X64PageTables.c:202–204). Kernel `MapPage` rejects `Writable` without `NX` (VirtualMemoryManager.cpp:679–681). Clone preserves NX. |
| **Physical Alias Policy** | Analyzer requires exact `LeafFlags` match (X64PageTables.c:244–246). Kernel `CompareTables` enforces identical leaf policy bits. |
| **Pool Backing** | Bootstrap arena layout validates bitmap + pool disjoint, root in pool (BootstrapMemoryLayout.h:76–81). PMM validates bitmap backing non-USABLE (PhysicalMemoryManager.cpp:228–258). VMM pool allocator skips root, allocates from pool. Post-activation validator re-proves every intermediate table in pool. |
| **Large-Page Rejection** | Analyzer doesn't emit large pages. Kernel `CloneTable`/`EnsureTable`/`MapPage` all reject `EntryLargePage`. |
| **Canonical Address Enforcement** | All validation gates use `IsCanonical` / `IsCanonicalRange` (sign-bit check, no cross-hole ranges). |
| **Single-Core Atomicity** | `UnmapRange` disables local interrupts, validates full range before any PTE write, protects stack/caller/method continuation addresses. |

### D.2  Unresolved / Deferred Decisions

| Decision | Current State | Notes |
|----------|---------------|-------|
| **Large Page Support** | Explicitly rejected everywhere. | Kernel VMM is 4 KiB-only. Adding 2 MiB/1 GiB support would require changes to `CloneTable`, `CompareTables`, `EnsureTable`, `MapPage`, analyzer. |
| **PCID / LA57 / 5-Level Paging** | Refused at activation (`ValidateActiveKernelOwnedAddressSpace` checks CR4.LA57=0, CR4.PCIDE=0). | No path to enable without redesign of recursive mapping and pool tracking. |
| **Future-Growth Pool Reserve** | Not included in analyzer budget (`BootstrapPoolMinimumPages` is clone-only minimum). | Pool creation policy (in `Initialize`) must add reserve explicitly. Current `Initialize` passes `arena.PageTablePoolSize` as-is from producer. |
| **SMP / Multi-CPU Page-Table Sync** | Not addressed. `UnmapRange` assumes single-core with interrupts disabled. | `InvalidatePage` uses `__invlpg` (local only). No IPI shootdown, no shared PTE locking. |
| **v4 Protocol Resource Reclamation** | v4 resource map validated for backing only; `WINOS_BOOT_RELEASE_*` conditions not acted upon. | Kernel treats v4 as diagnostic metadata. No reclamation of producer-owned pages implemented. |
| **Framebuffer Transition to Driver** | Framebuffer pages remain in kernel page tables with `CacheDisable`. | Graphics driver takeover protocol not specified. |
| **Page-Table Page Reclamation** | `UnmapRange` explicitly does **not** reclaim intermediate table pages (VirtualMemoryManager.h:60–62). | Pool fragmentation over time; no compaction or free-list for table pages. |
| **Kernel Stack Guard Pages** | Not implemented. Kernel stack validated as present+writable+NX but no guard page at bottom. | Could add via `UnmapPage` at `KernelStackBase - 4096` after activation. |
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