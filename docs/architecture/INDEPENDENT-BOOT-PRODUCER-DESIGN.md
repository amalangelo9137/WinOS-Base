# Independent x86-64 Boot Producer — Design Proposal

Status: design APPROVED by Claude after focused re-review of the final amendment. C-01…C-11 and B-New-1/A-1/A-2 are incorporated. Implementation is authorized within the staged sequence in §6. The isolated owned-stack trampoline has now passed its QEMU/OVMF runtime checks; see `docs/architecture/INDEPENDENT-PRODUCER-TRAMPOLINE-RUNTIME-VALIDATION.md`.

## 1. Objective

Implement a second, standalone x86-64 UEFI application that boots the existing WinOS kernel image through the existing protocol-v3 contract. The purpose is to test whether a separately implemented producer can satisfy the kernel's documented handoff requirements without relying on the current EFI producer's implementation.

This is a second producer implementation under UEFI. It is **not** a claim of non-UEFI loader support, firmware diversity, universal cross-loader compatibility, or physical-machine compatibility.

## 2. Why a standalone UEFI application

The current kernel artifact is a PE image with a private Microsoft x64 four-register entry envelope:

- RCX: v3 boot-info pointer;
- RDX: producer page-table root physical address;
- R8: dedicated kernel-stack exclusive top;
- R9: recursive mapping index.

The current kernel requires x86-64 long mode, four-level paging, a recursive PML4 mapping, a bootstrap arena, a WinOS memory-region array, and a mapped writable framebuffer. Common external loaders such as GRUB or Limine normally target ELF/Multiboot-style entry contracts, not this existing PE/private-entry contract. Using one directly would require an additional format/ABI adaptation and broaden the task.

A separate UEFI application can load the same PE kernel while independently constructing every producer-owned part of the handoff. Both producers use UEFI as the common platform API. The test target is the **producer-construction contract** recorded in `WINOS_BOOTLOADER_CONFORMANCE_X64.md`: PE loading, physical allocation, memory classification, page-table topology and permissions, stack placement, framebuffer description, and final handoff construction. Sharing UEFI services does not share those construction decisions.

This test says nothing about non-UEFI loaders, other firmware implementations, GOP format diversity, physical memory-top/fragmentation diversity, or physical hardware.

## 3. Independence boundary

### Allowed shared inputs and platform utilities

- `Boot/WinOSBootProtocol.h` for public v3 structure definitions, constants, and ABI layout only.
- UEFI specification and standard EDK-II headers/libraries needed to build a UEFI application.
- Generic byte-fill/copy primitives such as EDK-II `SetMem`, `CopyMem`, and `ZeroMem`.
- Compiler/runtime support strictly required by the UEFI project, provided it does not pull in current producer logic.
- The same kernel PE image, documentation, and QEMU/OVMF test environment.

The following are **not** generic primitives and must be independently implemented: validated/bounds-checked copies, overflow-checked extent arithmetic, PE parsing and relocation validation, EFI descriptor validation/translation, duplicate mapping detection, permission derivation, allocation ownership tracking, page-table construction, and handoff validation/construction.

### Must be independently implemented

- Kernel file discovery and reading.
- PE32+ validation, section loading, allocation, BSS zero-fill, and base relocations.
- Kernel image/header/section page permissions and W^X mapping policy.
- CPU feature/state checks and producer policy for required paging features.
- Physical allocation and lifetime tracking for boot-info, architecture state, memory map, bootstrap arena, owned transition stack, dedicated kernel stack, page-table pages, and framebuffer mappings.
- Four-level page-table construction, recursive PML4 entry, identity mappings, parent-entry policy, duplicate-map rejection, and effective page-permission self-verification.
- GOP discovery and a complete framebuffer snapshot before ExitBootServices attempts.
- EFI descriptor validation, final-map WinOS translation, live-allocation reservation, and bitmap coverage.
- ExitBootServices retry sequencing and final v3 metadata construction.
- Microsoft x64 PE-entry invocation with the exact RCX/RDX/R8/R9 values, shadow space, alignment, and nonvolatile-register rules.

### Explicitly prohibited reuse and clone-review requirements

The new producer must not include, link, call, or copy implementation from:

- `EFI/main.c`;
- `EFI/X64Paging.h`;
- existing producer-specific PE loading, relocation, memory-map translation, allocation, page-table, resource-inventory, stack-window, or handoff helper functions.

In particular, the alternate implementation must not be a renamed clone of these current producer choices/algorithms:

- relocation-block and relocation-target bounds audit;
- duplicate-mapping rejection;
- section-page-sharing rejection;
- firmware-stack-window derivation;
- region-capacity growth arithmetic;
- fixed recursive-index/table-store constants copied without independent justification.

Textbook algorithms may naturally resemble one another. Independence is judged by separately derived bounds, overflow handling, allocation/lifetime decisions, permission decisions, and tests—not by superficial novelty. The alternate implementation should choose a recursive index other than 510 (proposed: 509) and calculate its page-table-store capacity from its own mapping plan, with an explicit exhaustion halt, rather than copying the current producer's fixed table count.

For the implementation review, provide a **consulted-code declaration** listing every current-producer source file or behavior consulted. The second architect must inspect the alternate source diff for renamed clones, identical unexplained constants, or hidden project/link dependencies. Any unavoidable reuse beyond the allowed generic primitives must be declared and approved before it is introduced.

### Transition-stack decision — owned stack, not firmware-stack discovery

The alternate producer will allocate its own page-backed transition stack as `EfiLoaderData`, track it as a live allocation, and switch RSP to it **before** final memory-map acquisition and ExitBootServices attempts. It will not scan EFI descriptors to derive a firmware-stack window and will not reproduce the current producer's stack-window algorithm.

Requirements:

- Allocate the stack and its guard-page address space before the final-map/ExitBootServices phase.
- Switch to the owned stack through a small assembly trampoline with an explicit register-save/restore contract. The trampoline must preserve every nonvolatile register it uses (RBX, RBP, RDI, RSI, and R12–R15), preserve the caller's required live nonvolatile values across the switch, establish the new stack top with correct alignment, and retain a recoverable old-stack value until the switch is complete. The transition is one-way for this producer path; it must not return to the old firmware stack after the final-map phase begins.
- **Every Boot Services call after the switch must obey the Microsoft x64 ABI.** At each CALL instruction, the caller's RSP must be 16-byte aligned (RSP % 16 == 0); after the processor pushes the return address, the callee observes RSP % 16 == 8. The caller must reserve the 32-byte shadow/home area and any stack arguments. The firmware callee is required to preserve RBX, RBP, RDI, RSI, and R12–R15; the producer must preserve any live values it needs across calls. This distinction between call-site and callee-entry alignment must be checked in generated code/disassembly for every GetMemoryMap and ExitBootServices call, including retry paths. Do not interpret the callee-entry RSP % 16 == 8 rule as the call-site alignment.
- Document the trampoline's exact save/restore sequence, stack alignment calculation, shadow-space ownership, and frame/unwind behavior. Preserve RBP and maintain a valid frame chain for any assembly frame that is required to participate in unwinding; provide the toolchain-required unwind metadata where applicable. Do not assume that firmware requires a frame-pointer chain if its ABI/unwind contract does not.
- Before integrating the trampoline into the boot path, test it in isolation in a UEFI Shell application. From the switched stack, exercise AllocatePages and GetMemoryMap, verify alignment and shadow-space at the call boundaries, and verify that nonvolatile register sentinels survive each call.
- Keep the stack mapped and writable under the firmware address space while Boot Services calls are still made.
- Map its usable range identity-backed, writable, supervisor, and NX in the producer page tables. Leave the guard pages unmapped in the producer page tables.
- Keep the usable range and backing allocation live and non-USABLE in the final WinOS memory map.
- Prove immediately before the kernel entry call that the actual RSP lies within the declared `StackBase/StackSize` range.
- **Design minimum: 256 KiB usable stack**, exclusive of guard pages. This is an initial minimum, not permission to skip measurement. The implementation's compiler stack-usage/call-graph analysis must show that the maximum reachable preflight path—including the trampoline, PE loading/relocation, allocation tracking, page-table construction/self-walk, final-map construction, and all retry-path frames—uses no more than 128 KiB. The remaining 128 KiB is a 100% safety margin. Add one unmapped guard page at each end; guard pages are additional to the 256 KiB usable range. Record the compiler report, call-path calculation, and measured/derived maximum in the implementation review. If the analyzed maximum exceeds 128 KiB, increase usable capacity to at least twice that maximum, rounded up to a page boundary; do not reduce the 256 KiB minimum. Implementation review is blocked until the concrete compiler/call-path analysis and margin are recorded. Do not copy the current producer's fixed window/minimum values.
- The kernel retains this stack across the CR3 write and later switches one-way to the dedicated kernel stack. The alternate producer must not expect the kernel entry to return.

## 4. Repository layout, build isolation, and launch safety

Keep the existing EFI producer and its default boot path unchanged. Add a separate project and source directory, provisionally:

- `EFI-Alt/WinOS-AltEFI.vcxproj`
- `EFI-Alt/main.c`
- `EFI-Alt/PeImage.c` / `.h`
- `EFI-Alt/X64PageTables.c` / `.h`
- `EFI-Alt/MemoryMap.c` / `.h`
- `EFI-Alt/BootHandoff.c` / `.h`
- `Build-AltEFI.cmd`

Exact file splitting is an implementation detail. Keep the first version small and freestanding; avoid CRT dependencies and unnecessary libraries.

Build isolation is an acceptance gate, not merely a project-layout preference:

- Use a distinct `OutDir`, intermediate directory, and post-build destination. No alternate build step may write to `EFI/BOOT/BOOTX64.EFI`.
- Record SHA-256 of the existing default `EFI/BOOT/BOOTX64.EFI` before the alternate build and after the alternate build/boot. The hashes must be bit-identical.
- Package the alternate executable only under a distinct path such as `EFI/WinOSAlt/BOOTX64.EFI`.
- Launch it explicitly from a UEFI Shell path (for example, `fs0:\EFI\WinOSAlt\BOOTX64.EFI`) using a separate test disk/image. Do not create a persistent Boot Manager entry or change BootOrder.
- Use a disposable per-run OVMF variable-store/pflash copy. Do not mutate the developer's standing OVMF NVRAM image.
- Record QEMU and OVMF versions and the SHA-256 of the exact kernel PE image used by each producer run. Both producer runs must use the same kernel SHA-256.
- The test firmware must permit launching the alternate image (Secure Boot disabled or suitable test keys enrolled). A Secure Boot policy rejection is an environment/setup failure, not evidence about the producer handoff.
- After a failed or partially completed ExitBootServices attempt, discard that VM session and start a fresh QEMU process with a fresh disposable variable store. Do not warm-reboot a potentially partially shut-down firmware session.

## 5. Full current x86-64 v3 producer contract

The alternate producer must satisfy the source-derived contract in `WINOS_BOOTLOADER_CONFORMANCE_X64.md`. This section expands the critical obligations; the conformance document remains the source of truth for the current kernel-consumer checks.

### 5.1 CPU preparation

- Detect physical-address width with CPUID leaf `0x80000008`; accept only the current supported range of 36–52 bits and use that limit for all physical extent checks.
- Require NX support before constructing NX mappings.
- Enter in x86-64 long mode with paging already active. The producer does not ask the kernel to establish long mode.
- Ensure CR4.LA57, PCIDE, PKE, CET, and PKS are clear. Read and validate these bits before attempting any transition. Do not assume that an active unsupported mode can safely be cleared; unless a separately reviewed transition is proven safe for the exact firmware/CPU state, an active bit is a hard pre-handoff failure. Do not enter with five-level paging or unsupported protection modes active.
- Ensure CR0.PG and CR0.WP are set, and EFER.LMA and EFER.NXE are set. The kernel does not enable PG, WP, LMA, or NXE for the producer. Verify all four explicitly and fail closed if any required state is absent; do not silently modify control registers as a convenience. If a required feature/state cannot be established safely, halt before handoff.
- Maskable interrupts disabled before the final handoff/CR3 transition is the conservative producer policy. NMI policy is outside this v3 target.

### 5.2 Page-table topology, permissions, and self-verification

- Use four-level paging and 48-bit canonical virtual-address rules.
- Choose a recursive index in 1..511; proposed alternate value is 509. The recursive PML4 entry, `WINOS_BOOT_X86_64_STATE.RecursiveMappingIndex`, and R9 must agree exactly.
- The root page must be identity-mapped, writable, supervisor, and NX; `PageTableRootVirtualAddress == PageTableRootPhysicalAddress`.
- The root must lie inside the bootstrap arena's page-table pool. The pool virtual base must equal its physical base, and the root's virtual address must equal pool virtual base plus its physical offset. This yields the required identity relationship.
- **Only the active root page may be a live page-table page inside the bootstrap pool. Every other live page-table page used by the incoming hierarchy must be allocated outside the pool.** Unused pool pages remain available for the kernel's VMM allocator. Never place the entire live hierarchy inside the pool.
- Every ordinary intermediate paging entry on paths used by mapped ranges must be present, writable, supervisor (U/S=0), NX-clear, and not a large-page entry. Leaf entries carry the final mapping policy. Parent entries must not accidentally narrow effective permissions for unrelated ranges sharing those parents.
- The recursive self-reference is a deliberate exception: its PML4 entry must be PRESENT|WRITABLE|NX, supervisor, non-large, and point exactly to the root. The recursive walk makes that same entry a leaf mapping of the root page, so NX is mandatory to prevent a writable-executable alias of page-table memory.
- Reject any attempt to map the same virtual page to a different physical page or with conflicting flags. Reject PE sections that share a page while requiring different permissions. Do not silently merge permissions.
- Map PE headers as read-only and NX. Map code present/read-only/executable, read-only data present/read-only/NX, and writable data present/writable/NX. BSS must be zero-filled before entry.
- Map boot-info, architecture state, memory map, arena, transition stack, and dedicated kernel stack present/writable/supervisor/NX. Map framebuffer present/writable/supervisor/NX with the required cache policy.
- Independently walk the completed page tables before handoff and verify every required mapping, effective parent/leaf permissions, physical backing, recursive mapping, and root identity. Halt on table-store exhaustion or any failed mapping; never silently omit a mapping.
- Maintain two separate page-table capacity budgets; never combine them into one generic “table store” count:
  1. **Bootstrap arena page-table pool:** this is the kernel's VMM allocation pool. It contains the single active producer PML4 root page plus the remaining unused pages reserved for future kernel VMM table allocation. The producer must calculate and record the pool size from the kernel-facing VMM capacity requirement and the root page; only the root is live as a page-table page inside this pool at handoff. Unused pool pages are reserved backing, not active hierarchy pages. The pool must satisfy the current `WINOS_BOOTSTRAP_MEMORY.PageTablePoolOffset/PageTablePoolSize` and `BootstrapMemoryLayout` contract.
  2. **External producer page-table store:** every other live PDPT/PD/PT page required by the incoming hierarchy is allocated outside the bootstrap pool and tracked as a separate live allocation class. Derive the distinct total hierarchy-page count from the mapping plan after shared-ancestor and recursive-slot accounting; subtract the one root page to obtain the external live-table requirement. Add an explicit guard reserve of at least 25% (rounded up to whole pages, minimum four pages) to that external requirement. Allocate/track this external capacity independently; do not count unused bootstrap-pool pages toward it.
- For both budgets, use checked arithmetic and record inputs, derived counts, reserves, and final capacities. The external-store worksheet must enumerate planned virtual mappings, split them at page-size/large-page eligibility and canonical-region boundaries, and count distinct PML4/PDP/PD/PT pages after shared-ancestor and recursive-slot accounting. The pool worksheet must separately show the kernel VMM reserve plus the root page. Demonstrate that changing the mapping plan changes external capacity, and that changing the kernel VMM reserve changes pool capacity. Track planned and consumed external table pages; halt before any out-of-capacity write. Keep all non-root live table pages outside the pool and mark every live external table page reserved/non-USABLE in the final map.

### 5.3 Bootstrap arena, bitmap, and range separation

- Supply one contiguous, page-aligned bootstrap arena with a valid bitmap and page-table-pool layout.
- Bitmap rounded backing must be wholly inside the arena, disjoint from the page-table pool, and contained within one non-USABLE WinOS memory-map region.
- Size bitmap capacity against the **final** memory map's highest physical end, not an earlier sizing snapshot. If any later high-address allocation raises that end, resize/rebuild before the first ExitBootServices attempt; after the first attempt begins, no allocation-based growth is allowed.
- The root must be inside the pool; other live page-table pages must remain outside it as stated above.
- Prove pairwise page-granular backing separation for the kernel-validated handoff ranges: boot-info, architecture state, memory-map storage, bootstrap arena, transition stack, dedicated kernel stack, and framebuffer. The producer must reason about the page-rounded backing extent of each range—not only its logical byte interval—and reject any pair whose rounded extents share even one 4 KiB backing page. Boot-info, architecture state, and memory-map storage must each use dedicated page-isolated backing; sub-page metadata packing is prohibited, even when the logical objects do not overlap. Allocate/map the bootstrap arena, transition stack, and dedicated kernel stack with page-granular extents that do not alias any other listed range. The framebuffer's page-rounded physical backing must also be disjoint from every other listed range; if the GOP framebuffer extent shares a backing page with another required range, fail closed rather than weakening the kernel's check. Include the dedicated stack's guard-page reservations in the producer's own virtual/physical allocation-overlap audit. Guard pages must remain unmapped.
- Each required range must be identity-backed with the exact effective permissions expected by the kernel before its metadata is consumed.
- Keep all live producer allocations reserved. No live kernel image, page-table page, metadata object, arena, stack, or framebuffer backing may be advertised as USABLE.

### 5.4 EFI descriptor validation and WinOS memory map

Build the WinOS region array from the exact EFI memory-map snapshot used by the successful ExitBootServices attempt. Never translate an earlier sizing snapshot.

Validate every firmware descriptor before use:

- descriptor version is exactly the supported version (currently 1);
- descriptor stride is at least `sizeof(EFI_MEMORY_DESCRIPTOR)`;
- map size is an exact multiple of descriptor stride;
- descriptor physical base is page-aligned;
- page count is nonzero for accepted nonempty descriptors;
- page-count multiplication and end arithmetic are overflow-safe;
- descriptor end does not exceed the detected physical-address limit.

Use an explicit EFI-to-WinOS translation table:

| EFI memory type | WinOS type |
|---|---|
| Conventional | `WINOS_MEMORY_USABLE` |
| Boot Services Code/Data | `WINOS_MEMORY_BOOTLOADER_RECLAIMABLE` |
| Loader Code/Data | `WINOS_MEMORY_RESERVED` |
| MMIO / MMIO Port Space | `WINOS_MEMORY_MMIO` |
| Unusable | `WINOS_MEMORY_BAD` |
| All other or unknown types | `WINOS_MEMORY_RESERVED` |

The exact enum names and any type availability must be checked against the current EDK-II headers and v3 definitions during implementation. Unknown types remain unavailable; do not guess that they are usable.

Add an explicit live-allocation reservation/carve-out pass before emitting the WinOS map. Compare every tracked live physical allocation against the final EFI descriptors and emitted WinOS regions. Assert that boot-info, architecture state, map storage, arena/bitmap, root and other page tables, transition and dedicated stacks, kernel image, and any other still-live producer allocations are never classified USABLE. A live allocation that cannot be reconciled with the final descriptor map is a hard failure.

The bitmap backing must be covered by one non-USABLE WinOS region. All entries must satisfy the PMM-facing v3 structural rules in `WINOS_BOOTLOADER_CONFORMANCE_X64.md`; do not rely on sorting or gap-filling. Uncovered and unknown physical ranges remain unavailable.

Staging discipline is explicit: free PE staging buffers and superseded map/region buffers before the final map if they are no longer needed. Never free a buffer that remains referenced or live at handoff. Pages freed before the final map may legitimately reappear as Conventional/USABLE; pages still live may not.

The current PMM frees only `WINOS_MEMORY_USABLE`. Do not activate v4, infer reclamation from resource descriptors, or reclaim bootloader/ACPI pages.

### 5.5 ExitBootServices window and retry rules

Treat the first call to `ExitBootServices` as an irreversible state-machine boundary, regardless of whether firmware returns success or `EFI_INVALID_PARAMETER`. Maintain an explicit `ExitBootServicesAttempted` latch and set it **immediately before** issuing the first `ExitBootServices` call. The latch is monotonic and is never cleared during that boot attempt.

**Pre-attempt preparation (latch is false):**
- Discover GOP and snapshot all framebuffer base/size/format/stride/resolution data. No GOP protocol calls are permitted after the first attempt begins.
- Obtain sizing `GetMemoryMap` snapshots and complete all map-buffer growth before the first attempt. Handle `EFI_BUFFER_TOO_SMALL` here by growing the map buffer and retrying the sizing call.
- Allocate the final map buffer and the WinOS region array before the first attempt. Size region-array capacity against the maximum descriptor count the allocated map buffer can hold, using the minimum supported descriptor stride (`sizeof(EFI_MEMORY_DESCRIPTOR)`) as the conservative divisor; check all multiply/divide/round-up arithmetic. At every later snapshot, validate the actual descriptor stride and prove `descriptor_count <= preallocated_region_capacity` before writing any region. The map buffer and region array are a coupled preallocation pair: neither may grow after the latch is set.
- Complete all other allocations, frees, allocation tracking, PE loading/relocation, page-table construction/self-verification, bitmap sizing against the final anticipated physical extent, boot-info preparation, and owned transition-stack allocation/switch before the first attempt. Any allocation/free needed to recover from a failed attempt is prohibited.
- The pre-attempt sizing phase may repeat `GetMemoryMap` and adjust capacities. It must finish only when both buffers have sufficient preallocated capacity and all non-map preparation is complete.

**Attempt/retry phase (latch is true):**
- From the moment the latch is set until `ExitBootServices` succeeds or the attempt is abandoned, the only permitted Boot Services calls are `GetMemoryMap` and `ExitBootServices`. No `AllocatePages`, `FreePages`, pool allocation/free, protocol/file access, GOP query, event/timer service, or other `gBS` call is permitted. No console output, serial logging that depends on firmware, printing, or diagnostic protocol activity is permitted; keep retry diagnostics in preallocated memory only if needed.
- Before each attempt, call `GetMemoryMap` into the already allocated map buffer. If it reports `EFI_BUFFER_TOO_SMALL`, or if the returned descriptor count exceeds the preallocated region-array capacity, fail closed immediately; do not grow either buffer. Abandon the boot attempt and restart from a fresh VM/firmware session.
- After a successful `GetMemoryMap`, perform only bounded local computation and writes to the already allocated region array, boot-info, and other preallocated metadata. Validate descriptor stride/count and all extents before writing. Rebuild the complete WinOS region array from this exact snapshot, repeat live-allocation carve-outs and bitmap-coverage checks, and pass the map key returned by this same `GetMemoryMap` call to the immediately following `ExitBootServices` call. Do not print, log through firmware, call helpers that may allocate, or invoke any other firmware service in this interval.
- Set/retain the latch before the first `ExitBootServices` invocation. If firmware returns `EFI_INVALID_PARAMETER`, loop directly to a fresh `GetMemoryMap` and reconstruct all dependent metadata from that new snapshot using the same preallocated capacities. Do not reuse the previous map key or stale translated region array.
- Any other error, failed local validation, arithmetic/capacity failure, or inability to complete the next pair without a forbidden service is a hard failure. Do not attempt cleanup through Boot Services after the latch; discard the firmware/VM session and restart fresh.
- After `ExitBootServices` succeeds, no Boot Services or firmware protocol calls are permitted. Transfer directly to the loaded PE entry point; the kernel call is one-way and must not return.

The retry loop must be auditable as a small state machine. Its source review must identify every call reachable after the latch and prove that only the permitted `GetMemoryMap`/`ExitBootServices` calls are Boot Services calls. Logging macros and error helpers must be inspected for hidden `ConOut`, `gBS`, allocation, or protocol dependencies.

### 5.6 PE image loading and entry invocation

- Validate DOS and PE/COFF headers, signatures, machine type, optional-header magic, header sizes, image size, section-table bounds, section raw-data bounds, virtual extents, and entry RVA before copying or jumping.
- Allocate the preferred image base with the appropriate exact-address request when available. If unavailable, use a bounded fallback allocation and apply the PE base-relocation delta.
- If the load delta is nonzero, require a valid relocation directory and accept only supported DIR64 relocation entries. Reject unsupported relocation types, malformed block sizes, out-of-image targets, and arithmetic overflow. Do not jump after any malformed-image condition.
- Copy headers and sections with independently validated source/destination extents. Zero-fill each section's virtual tail/BSS. Ensure the entry RVA lies within `SizeOfImage` and resolves to a valid loaded image address.
- Include a negative test suite for truncated DOS/NT headers, bad signatures, wrong machine/magic, section extents beyond file/image bounds, invalid relocation type, and relocation target outside the image.
- Invoke the PE image's configured `AddressOfEntryPoint` (the kernel's `KernelMain` entry), **not** the internal `KernelStartV2` symbol.
- Use a normal Microsoft x64 function call with 32-byte shadow/home space, required stack alignment, and nonvolatile-register preservation. Supply RCX/RDX/R8/R9 from producer-owned trusted locals, independently of boot-info contents.
- Record the kernel PE SHA-256 in the producer log so it can be compared with the current producer's test run.

### 5.7 Boot-info, architecture state, and framebuffer

Populate and validate the current v3 header fields before entry, including the expected magic, protocol version, header size, architecture identifier, zero flags/reserved fields, memory-map stride, and architecture-data size. The architecture state must describe the active root, identity virtual root, pool, recursive index, transition stack, and dedicated kernel stack consistently.

For the current kernel framebuffer consumer:

- Flags must be exactly PRESENT | MAPPED | WRITABLE; no unknown flags.
- Virtual address must be canonical and 4-byte aligned.
- Declared size must safely cover stride × height × 4-byte pixels, with overflow-safe arithmetic.
- Pixel format must be one of the accepted RGB-reserved-8, BGR-reserved-8, or supported bit-mask formats with at least one color mask.
- The mapping must be writable, supervisor, NX, identity-backed as required by the current verifier, and use the required cache-disable policy.
- The framebuffer physical range must be classified MMIO/non-USABLE in the emitted WinOS memory map.
- The exact framebuffer data must come from the pre-ExitBootServices GOP snapshot.

The kernel's page-granular disjointness check compares boot-info, architecture state, memory-map storage, bootstrap arena, transition stack, dedicated kernel stack, and framebuffer after proving their backing. The producer must satisfy that exact set and separately keep guard pages unmapped and non-overlapping.

## 6. Implementation sequence

1. Obtain second-architect approval of this revised design, including C-01…C-11 and B-New-1/A-1/A-2. No producer code before approval.
2. Audit project imports, link dependencies, output directories, and post-build steps. Record SHA-256 hashes of both the existing default EFI artifact and the exact kernel PE. Inspect the actual kernel dependency headers and project settings before coding: `Kernel/Architecture/x86_64/VirtualMemoryManager.h`, `Kernel/Architecture/x86_64/PhysicalAddressPolicy.h`, `Kernel/Memory/PhysicalMemoryManager.h`, `Kernel/Memory/BootstrapMemoryLayout.h`, `Kernel/Graphics/Graphics.h`, `Boot/WinOSBootProtocol.h`, and the kernel project/import chain. Record the exact constants, field contracts, and build dependencies used; do not infer APIs from this proposal. Prove the alternate build cannot overwrite the default EFI artifact.
3. Before integrating any alternate-producer code, build and run the isolated UEFI Shell trampoline test. Inspect generated disassembly for every tested Boot Services call, including call-site alignment, shadow space, and nonvolatile-register preservation. Record the ABI result and the compiler/toolchain versions. Then implement the owned transition-stack allocation and ABI-correct switch; validate stack alignment, shadow space, nonvolatile preservation, RSP range, guard mappings, and final-map ownership.
4. Implement independent PE validation/loading/relocation and the malformed-image negative suite. Add a forced preferred-base collision so at least one test must take the fallback relocation path.
5. Implement CPU preparation and the independent four-level page-table builder, including parent-entry policy, duplicate-map/section-sharing rejection, root/pool invariants, recursive index 509, calculated table capacity, exhaustion halt, and a producer-side page-table self-walk.
6. Implement independent allocation tracking, descriptor validation/translation, live-allocation reservation, bitmap sizing against the final map, and emitted-map self-audits.
7. Implement GOP snapshot and v3 metadata construction.
8. Implement the preallocated ExitBootServices retry state machine. Add independent fault injection for pre-first-attempt `EFI_BUFFER_TOO_SMALL` growth and an `EFI_INVALID_PARAMETER` retry.
9. Build the alternate application into isolated output/package directories; verify the default EFI artifact hash is unchanged.
10. Launch explicitly from the alternate path using a disposable OVMF variable store. Boot the exact same kernel SHA-256 as the current producer.
11. Run Debug and Release acceptance tests, collect serial logs and QEMU screendumps, then request second-architect source/log review.

Keep tasks narrow. Review each subsystem before integrating the full alternate boot path. Do not modify the kernel ABI or current EFI producer to accommodate the alternate producer.

## 7. Acceptance criteria

The independent-producer task passes only when all of the following are demonstrated.

### Source/build independence and isolation

- A distinct alternate UEFI executable exists and is built from its own producer source.
- A consulted-code declaration and source/project/link-dependency audit show no dependency on current producer implementation files or helpers.
- The second architect reviews the diff for renamed clones, hidden dependencies, and unjustified copied constants.
- The current default `EFI/BOOT/BOOTX64.EFI` SHA-256 is recorded before and after alternate build/boot and remains bit-identical.
- Both producer runs record the same kernel PE SHA-256 and record QEMU/OVMF versions.
- The alternate app is launched by explicit path with disposable OVMF NVRAM; no persistent BootOrder mutation occurs.

### PE and allocation-path tests

- At least one boot forces preferred-image-base allocation failure and takes the fallback path with a nonzero relocation delta. Logs prove relocation was applied.
- Malformed-image negatives halt without jumping for every case listed in §5.6.
- Live-allocation self-audit proves every still-live allocation is non-USABLE in the emitted final map.

### Memory-map and ExitBootServices tests

- At least one run forces `EFI_BUFFER_TOO_SMALL` growth before the first ExitBootServices attempt.
- At least one run forces `EFI_INVALID_PARAMETER` and successfully performs a fresh-map retry without allocation, printing, or protocol calls in the forbidden window.
- The emitted WinOS map is rebuilt from the exact map snapshot paired with the successful ExitBootServices call.
- Descriptor validation, translation, bitmap final-highest coverage, one-region non-USABLE bitmap backing, and live-allocation carve-outs are logged/asserted.

### Kernel boot and visual verification

- Debug boot completes the established preflight suites, including boot-producer fixture, framebuffer, PMM-input, VMM, ownership, and permission checks.
- Debug reaches at least:
  - `KM:BOOTVMM:VERIFIED`
  - `KM:ENTRY`
  - `KM:PMM:OK`
  - `KM:VMM:OK`
  - `KM:MEMPERM:OK`
  - `KM:VMM:OWNERSHIP:VALIDATED`
  - `KM:VMM:OWNERSHIP:ACTIVEAUDIT:PASS`
  - `KM:PIXEL:AFTER`
  - relevant preflight `COMPLETE` markers.
- Release reaches the same normal boot, PMM/VMM, ownership, permission, and framebuffer markers, with Debug startup-preflight and CPU-fault-test instrumentation absent/skipped as designed.
- A QEMU screendump or equivalent framebuffer readback confirms the six expected status/center pixels for both Debug and Release. Serial `KM:PIXEL:AFTER` alone is not sufficient visual proof.
- The same kernel SHA-256 is used for the current and alternate producer comparison.

### Final review and scope

- The second architect reviews the actual alternate source, source-audit declaration, Debug/Release logs, forced relocation and retry logs, and screendumps.
- The existing EFI producer and its default boot path remain unchanged.
- A successful run establishes compatibility with this second UEFI producer implementation only. It does not prove non-UEFI loader support, universal UEFI firmware compatibility, GOP diversity, or physical-machine support.

## 7.3 Transition-stack and capacity implementation evidence

Before the alternate producer can pass implementation review, provide:
- An isolated UEFI Shell trampoline test using AllocatePages and GetMemoryMap from the owned stack, with register sentinels and disassembly evidence for call-site alignment, 32-byte shadow space, and nonvolatile preservation.
- Compiler stack-usage output and a maximum reachable preflight call-path calculation demonstrating the selected usable-stack capacity has at least the specified 100% margin. For the initial 256 KiB minimum, the complete reachable preflight path must be bounded at or below 128 KiB. If it exceeds 128 KiB, increase usable capacity to at least twice the analyzed maximum, rounded up to a page boundary. The analysis must cover the actual integrated implementation, compiler-generated frames, nested calls, and retry paths; a source-level estimate alone is insufficient.
- Two separate capacity worksheets or generated reports: (a) bootstrap pool capacity = active root page plus the reserved kernel VMM table-allocation capacity; and (b) external producer table-store capacity = all distinct non-root live hierarchy pages plus the 25%/minimum-four-page guard reserve. Show shared-ancestor/recursive-slot accounting, overflow checks, live-page ownership, and fail-closed exhaustion behavior. Do not count unused bootstrap-pool pages as external producer capacity.
- A diff audit confirming recursive index 509 agrees in the PML4 entry, architecture-state field, and R9, with all three sourced from one validated local policy value. Confirm the kernel's current accepted range and recursive-root checks against `VirtualMemoryManager.h`/`KernelEntryV2.cpp`; do not assume that selecting 509 alone proves the mapping is correct.

The optional near-guard stress scenario may be added as a separate QEMU-only robustness test after the basic stack proof; it is not a substitute for compiler/call-path sizing or the isolated ABI test.

## 8. Non-goals and preserved guardrails

The dependency inventory in §6 is a pre-implementation source-audit requirement. The currently inspected kernel headers expose the VMM page size and mapping/query API, the CPUID physical-address-limit helper, the PMM's bitmap-backed initialization contract, the bootstrap arena's bitmap/pool layout fields, and the framebuffer initialization interface. The alternate producer must still verify the complete current source/project dependency chain and exact ABI field definitions at implementation time; this design does not authorize guessing at omitted implementation details.

- No public v3 structure-layout or entry-envelope changes.
- No v4 activation, resource reclamation, or PMM policy changes.
- No modification to the current EFI producer as part of alternate-producer implementation.
- No kernel PE-to-ELF conversion.
- No GRUB/Limine/Multiboot2 compatibility layer in this task.
- No ARM64 path.
- No claim of physical-machine validation.

Physical-machine validation remains a separate Phase 1 closeout gate.
