# WinOS x86-64 Boot Producer Conformance — Protocol v3

Status: source-derived conformance document for the current x86-64 kernel path. This document does not change the protocol ABI and does not claim that a non-EFI loader has been implemented or tested.

## 1. Scope and status

This document records the machine-entry and mapping requirements observable in the current kernel sources. It is intended to let a future independent producer target the existing protocol-v3 handoff without guessing at implementation-specific behavior.

The current kernel implementation supports:
- x86-64 long mode with four-level paging;
- the Microsoft x64 calling convention at the PE kernel entry and the internal stack-switch call;
- a producer-supplied active page-table root and recursive PML4 mapping;
- a mapped, writable framebuffer in one of the formats accepted by the kernel.

The current kernel does not provide an AArch64 entry path. The WINOS_BOOT_ARCH_AARCH64 enum value must not be treated as an implemented target.

This is a source-derived contract, not yet a separately versioned normative protocol specification. Where this document distinguishes an observed kernel check from a producer-side recommendation, the distinction is intentional.

## 2. Entry-point invocation

The kernel PE image's configured entry symbol is KernelMain. The current producer loads and relocates the PE image, computes its entry-point address, and invokes it using the Microsoft x64 ABI with four arguments. A future producer must implement compatible PE loading/relocation or provide an equivalent PE-capable loading stage.

The private entry envelope is:
1. RCX: pointer to protocol-v3 WINOS_BOOT_INFO;
2. RDX: producer page-table root physical address;
3. R8: exclusive top of the dedicated kernel stack;
4. R9: recursive mapping index.

These four values are producer-owned scalars. The producer obtains the root, stack top, and recursive index from its own trusted state and passes them independently of the boot-info structure. KernelMain must not dereference the boot-info pointer or inspect its magic; it forwards the arguments to KernelStartV2.

At the function-call boundary, the Microsoft x64 ABI requires the caller to provide the 32-byte home/shadow space and required stack alignment. The normal nonvolatile-register preservation rules apply. The four arguments occupy RCX, RDX, R8, and R9; no stack-passed arguments are used. This private entry envelope does not change the v3 in-memory structure layout or public protocol version.

KernelStartV2 validates scalar form, installs the producer CR3 while retaining the transition stack, and uses the recursive page-table mapping to prove boot-info and nested mapping ranges before reading them. The root page itself is the explicit trust anchor: the current v3 producer must identity-map it at its physical address. A merely canonical boot-info pointer is not sufficient.

## 3. CPU and paging state

### 3.1 Required execution mode

The current entry code is compiled for x86-64 and assumes that it is already executing in 64-bit mode with paging active. It does not establish long mode from real mode or compatibility mode.

The address checks use 48-bit canonical-address rules. The current virtual-memory implementation is four-level paging, not five-level paging.

### 3.2 CR4 restrictions and handling

Before installing the producer's root, KernelStartV2 validates the supported CPU state and halts if:
- CR4.LA57 (bit 12) is set;
- CR4.PCIDE (bit 17) is set;
- CR4.PKE (bit 22), CET (bit 23), or PKS (bit 24) is set.

If CR4.PGE (bit 7) is set, the kernel temporarily clears it around the CR3 write and restores it afterward to discard stale global translations.

A producer must supply a four-level paging configuration and enter with LA57, PCIDE, PKE, CET, and PKS clear. The current code does not support those modes during the initial handoff.

### 3.3 CR0 and EFER

The transition scalar preflight requires:
- CR0.PG (bit 31) and CR0.WP (bit 16) set;
- EFER.LMA (bit 10) and EFER.NXE (bit 11) set.

The later CPU-permission prerequisite test repeats the CR0.WP and EFER.NXE checks. The transition does not enable these features on behalf of the producer.

Paging and protected execution must remain enabled throughout the handoff. The producer must not enter with a CPU state that would make the current 64-bit kernel mappings or NX page attributes invalid.

### 3.4 Interrupt state

The current KernelStartV2 path performs synthetic preflight and scalar checks before executing _disable(). It then disables maskable interrupts immediately before changing CR3. The source does not establish a complete interrupt-controller or NMI policy at the handoff boundary.

For a robust external producer, entering with maskable interrupts disabled is the conservative choice. This is a producer-side safety recommendation, not a check currently enforced at the PE entry. NMI behavior remains outside the documented v3 contract.

## 4. Address-space and mapping obligations

The producer's page tables must remain active and usable while the kernel validates the handoff and prepares to switch roots.

The following must be mapped and accessible under the incoming address space:
- the kernel PE image, including the entry path and code/data touched before the CR3 switch;
- the complete WINOS_BOOT_INFO object;
- the complete architecture-state object;
- the complete memory-region array described by MemoryMapAddress, MemoryMapCount, and MemoryMapEntrySize;
- the complete bootstrap arena at its declared virtual address;
- the retained producer transition-stack range described by StackBase and StackSize;
- the framebuffer range, when supplied.

The same critical objects must remain accessible after the kernel installs PageTableRootPhysicalAddress as CR3. The kernel continues executing at its existing image virtual address and retains the producer transition stack while it verifies the active root, boot-info, architecture state, transition stack, dedicated kernel stack, bootstrap arena, memory map, and framebuffer. Only after those checks pass does the assembly transition stub switch to the dedicated kernel stack.

The kernel's permission audit expects the following effective mappings:
- kernel code: present, read-only, executable;
- kernel read-only data: present, read-only, non-executable;
- kernel writable data: present, writable, non-executable;
- boot info, memory map, architecture state, bootstrap arena, transition stack, and dedicated kernel stack: present, writable, non-executable;
- framebuffer: present, writable, non-executable.

The audit checks effective page permissions, not merely leaf-entry bits. Parent paging entries must not accidentally widen access or hide required permissions.

## 5. x86-64 architecture state

For WINOS_BOOT_X86_64_STATE:

- PageTableRootPhysicalAddress must be nonzero, page-aligned, within the CPU physical-address limit, and identify the active PML4 root that the kernel will install.
- PageTableRootVirtualAddress must equal PageTableRootPhysicalAddress for the current v3 entry transition. The root page must be identity-mapped, writable, supervisor, and NX so the kernel can inspect the recursive self-reference before reading metadata.
- The root page must be inside the producer-supplied page-table pool in the bootstrap arena.
- RecursiveMappingIndex must be in the range 1 through 511. The producer must install a recursive PML4 mapping at that index before entry. The current VMM checks that the recursive entry is present, writable, non-executable, not a large-page entry, and points back to PageTableRootPhysicalAddress.
- The root physical address must lie inside the declared page-table pool, and PageTableRootVirtualAddress must equal the pool virtual base plus the root's offset within the pool. The pool must be page-aligned, large enough for at least one page, and wholly inside the bootstrap arena and supported physical-address range.
- The bitmap backing and page-table pool must not overlap. The root page is reserved for the active root; other live page-table pages must remain outside the pool, while unused pool pages are reserved for VMM allocations.
- Flags must be zero.
- StackBase and StackSize describe a page-aligned, nonempty, canonical virtual range. The current validator requires at least one page and checks range overflow. The range must remain mapped and writable while the kernel is still executing on the incoming stack and across the CR3 transition.
- KernelStackBase and KernelStackSize describe a page-aligned, nonempty, canonical virtual range. Their sum must not overflow, and the exclusive end must be 16-byte aligned. The current validator requires at least one page.
- The dedicated kernel stack must be mapped writable and non-executable. The current producer allocates a 64 KiB usable stack with one unmapped guard page on each side. The validator does not require exactly 64 KiB; guard pages are a recommended producer-side hardening measure.

The current source uses the stack base and end as virtual addresses for validation and mapping checks. Do not assume that supplying a physical address alone is sufficient.

## 6. Assembly stack transition and internal call ABI

The current transition stub is Kernel/Architecture/x86_64/Stack.asm.

Its observed behavior is:
1. It is called only after KernelStartV2 has installed the producer CR3 and verified the complete dedicated kernel-stack mapping.
2. Receives WINOS_BOOT_INFO* in RCX.
3. Receives the exclusive top of the dedicated kernel stack in RDX.
3. Saves the boot-info pointer temporarily in RAX.
4. Replaces RSP with the supplied stack top and rounds it down to a 16-byte boundary.
5. Reserves 32 bytes of Microsoft x64 shadow space.
6. Restores the boot-info pointer to RCX and calls KernelMainV2.
7. If that call returns, disables interrupts and enters a permanent halt loop.

The stack top passed by KernelStartV2 is computed as KernelStackBase + KernelStackSize. The kernel validates that this exclusive top is canonical and 16-byte aligned before using it.

The stub does not preserve or return to the producer's incoming stack. It is a one-way transition. The producer must not expect the kernel entry to return.

## 7. Framebuffer requirement in the current implementation

Although protocol v3 can represent an unavailable framebuffer, the current x86-64 kernel path requires one:
- KernelMainV2 unconditionally validates and uses the framebuffer.
- The descriptor must advertise PRESENT, MAPPED, and WRITABLE, with no unknown flags.
- The virtual address must be canonical and 4-byte aligned; the declared span must cover the stride multiplied by height and the 32-bit pixel storage.
- The pixel format must be RGB-reserved-8, BGR-reserved-8, or bit-mask with at least one color mask set.

Any producer targeting the current kernel must provide a mapped, writable framebuffer matching these checks. A headless boot path requires a future kernel change and is not part of this conformance target.

## 8. Memory map and bootstrap storage

The producer must supply the WinOS memory-region array, not an EFI descriptor array. Each entry uses the v3 WINOS_MEMORY_REGION layout and WinOS memory-type classifications.

The bootstrap arena must satisfy the v3 header's requirements:
- one contiguous, page-aligned physical allocation;
- a corresponding mapped virtual range, read/write for the initial handoff;
- valid bitmap and page-table-pool offsets and sizes;
- the active root inside the page-table pool;
- every other live page-table page used at handoff outside the pool;
- unused pool pages reserved for kernel page-table allocation.

The PMM's current producer-facing memory-map checks are more specific:
- MemoryMapCount must be nonzero. The entry stride must be at least sizeof(WINOS_MEMORY_REGION), be a multiple of the structure alignment, and the array address must be suitably aligned and canonical for the full count/stride span.
- Every entry must use a defined memory type from WINOS_MEMORY_USABLE through WINOS_MEMORY_BAD. Reserved and Attributes fields must be zero. Zero-length entries are ignored; nonempty ranges must have non-overflowing ends, page-aligned bases and lengths, and must not overlap one another.
- The map need not be sorted or gap-free. The PMM initializes all pages as reserved and frees pages only inside entries explicitly classified WINOS_MEMORY_USABLE. Uncovered gaps therefore remain unavailable. Every page marked USABLE must genuinely be safe for immediate allocation.
- The highest described physical end must be nonzero and no greater than the detected physical-address limit. The map's highest end determines bitmap coverage.
- The bitmap must be large enough to cover every page up to that highest end. Its physical backing must be page-aligned and contained wholly within one non-USABLE region. The rounded backing range must fit inside the bootstrap arena and must not overlap the page-table pool.

The current EFI adapter maps conventional memory to WINOS_MEMORY_USABLE, boot-services code/data to WINOS_MEMORY_BOOTLOADER_RECLAIMABLE, ACPI reclaim memory to WINOS_MEMORY_ACPI_RECLAIMABLE, MMIO to WINOS_MEMORY_MMIO, unusable memory to WINOS_MEMORY_BAD, and other EFI memory types to WINOS_MEMORY_RESERVED. These are EFI-adapter translation choices, not protocol requirements. The PMM currently frees only WINOS_MEMORY_USABLE pages; WINOS_MEMORY_BOOTLOADER_RECLAIMABLE and WINOS_MEMORY_ACPI_RECLAIMABLE are not automatically reclaimed after handoff. Every producer must preserve that conservative ownership rule and must not classify its own still-live image, stack, tables, metadata, or allocations as WINOS_MEMORY_USABLE.

This describes current kernel-consumer behavior, not a complete cross-platform memory-map policy. The current producer-conformance contract deliberately requires unknown, unclassified, or uncovered physical ranges to remain unavailable to the PMM. More complete physical-coverage and resource-reclamation semantics belong in a future versioned protocol specification; they must not be inferred from EFI descriptor types.

## 9. Current limitations and non-claims

- No non-EFI bootloader has been implemented or validated by this source audit.
- No AArch64 entry implementation exists in the current kernel path.
- No headless/framebuffer-optional boot path exists in the current x86-64 initialization.
- The source review does not prove behavior for every possible CPU feature combination or firmware/loader environment.
- The document records current implementation requirements; it does not amend protocol-v3 structure layouts, field meanings, magic, or version.

## 10. Source basis

The contract above was derived from these current main sources:
- Boot/WinOSBootProtocol.h
- the current EFI producer implementation (`EFI/main.c`, `EFI/X64Paging.h`)
- Kernel/main.cpp
- Kernel/Boot/KernelEntryV2.cpp
- Kernel/Architecture/x86_64/Stack.asm
- Kernel/WinOS-Kernel.vcxproj

Key implementation details to re-check when this document is revised:
- the PE entry symbol and calling convention in the kernel project;
- the CR4 checks and CR3 transition in KernelStartV2;
- the register/stack behavior in Stack.asm;
- the post-switch mapping/permission checks in KernelMainV2;
- the producer's actual mapping and framebuffer setup in EFI/main.c.
