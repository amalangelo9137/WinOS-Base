# Independent x86-64 Boot Producer — Design Proposal

Status: proposed design; implementation is not authorized until second-architect review approves the independence boundary and acceptance criteria.

## 1. Objective

Implement a second, standalone x86-64 UEFI application that boots the existing WinOS kernel image through the existing protocol-v3 contract. The purpose is to test whether a separately implemented producer can satisfy the kernel's documented handoff requirements without relying on the current EFI producer's implementation.

This is a second producer implementation under UEFI. It is **not** a claim of non-UEFI loader support, firmware diversity, or universal cross-loader compatibility.

## 2. Why a standalone UEFI application

The current kernel artifact is a PE image with a private Microsoft x64 four-register entry envelope:

- RCX: v3 boot-info pointer;
- RDX: producer page-table root physical address;
- R8: dedicated kernel-stack top;
- R9: recursive mapping index.

The kernel currently requires x86-64 long mode, four-level paging, a recursive PML4 mapping, a bootstrap arena, a WinOS memory-region array, and a mapped writable framebuffer. Common external loaders such as GRUB or Limine normally target ELF/Multiboot-style entry contracts, not this existing PE/private-entry contract. Using one directly would require an additional format/ABI adaptation and would broaden the task.

A separate UEFI application can load the same PE kernel while independently constructing every producer-owned part of the handoff. Both producers use UEFI as the firmware interface, but they do not share producer implementation.

## 3. Independence boundary

### Allowed shared inputs

- `Boot/WinOSBootProtocol.h` for the public v3 structure definitions and constants.
- UEFI specification and standard EDK-II headers/libraries needed to build a UEFI application.
- The same kernel PE image and the same QEMU/OVMF test environment.
- Documentation describing the v3 contract.

### Must be independently implemented

- Kernel file discovery and reading.
- PE32+ validation, section loading, allocation, and base relocations.
- Kernel image page permissions and W^X mapping policy.
- Physical allocations for boot-info, architecture state, memory map, bootstrap arena, transition stack, and dedicated kernel stack.
- Four-level page-table construction, recursive PML4 entry, identity mappings, and effective page permissions.
- GOP discovery and framebuffer mapping/descriptor construction.
- EFI memory-map acquisition, WinOS memory-region translation, and live-allocation reservation policy.
- ExitBootServices retry sequencing and final v3 metadata construction.
- Microsoft x64 entry invocation with the exact RCX/RDX/R8/R9 values and required call-stack ABI.

### Explicitly prohibited reuse

The new producer must not include, link, call, or copy implementation from:

- `EFI/main.c`;
- `EFI/X64Paging.h`;
- existing producer-specific PE loading, memory-map translation, allocation, page-table, resource-inventory, or handoff helper functions.

The new project may import common build-property files that provide compiler/EDK-II include and library paths. Build configuration reuse is not producer-logic reuse. Any copied algorithm must be identified and justified in the review; the goal is an independently authored implementation, not a renamed duplicate.

## 4. Proposed repository layout

Keep the existing EFI producer and its default boot path unchanged. Add a separate project and source directory, provisionally:

- `EFI-Alt/WinOS-AltEFI.vcxproj`
- `EFI-Alt/main.c`
- `EFI-Alt/PeImage.c` / `.h`
- `EFI-Alt/X64PageTables.c` / `.h`
- `EFI-Alt/MemoryMap.c` / `.h`
- `EFI-Alt/BootHandoff.c` / `.h`
- `Build-AltEFI.cmd`

Exact file splitting is an implementation detail. Keep the first version small and freestanding; avoid CRT dependencies and unnecessary libraries.

Package the alternate executable under a distinct path such as `EFI/WinOSAlt/BOOTX64.EFI`. Do not overwrite `EFI/BOOT/BOOTX64.EFI` or alter the existing default QEMU boot flow. Launch the alternate application explicitly through the OVMF boot manager or UEFI shell using a separate test image/disk configuration.

## 5. Contract requirements

The alternate producer must satisfy the current source-derived x86-64 v3 contract in `WINOS_BOOTLOADER_CONFORMANCE_X64.md`, including:

- x86-64 long mode, four-level paging, required CR0/EFER state, and supported CR4 configuration;
- a valid identity-mapped producer root and recursive mapping at a valid index;
- a page-aligned bootstrap arena with valid bitmap and page-table-pool layout, with the root inside the pool;
- complete, identity-backed, writable, supervisor-only, NX metadata, arena, and stack ranges as required by the live verifier;
- page-granular disjointness of boot-info, architecture state, memory map, arena, transition stack, dedicated kernel stack, and framebuffer;
- kernel PE section permissions and the expected effective W^X policy;
- a structurally valid WinOS memory map in which every still-live producer allocation remains non-USABLE;
- a mapped writable framebuffer in a format accepted by the current kernel;
- a final v3 boot-info object and exact four-register entry envelope.

The alternate producer must not infer that v4 resource descriptors authorize reclamation. It must not emit v4, enable v4 dispatch, or reclaim bootloader/ACPI pages. The current PMM policy remains unchanged.

## 6. Implementation sequence

1. Second-architect review of this proposal, especially the independence boundary and whether the standalone UEFI strategy is a valid compatibility test.
2. Audit existing build properties and packaging so the new project is isolated and cannot replace the current default EFI artifact.
3. Implement PE image loading and relocation independently; validate malformed-image handling before attempting a kernel boot.
4. Implement independent physical allocation tracking, page-table construction, and effective mapping permissions.
5. Implement GOP/framebuffer and v3 boot-info/memory-map construction.
6. Implement ExitBootServices sequencing and the exact private entry call.
7. Build the alternate application without changing the existing producer.
8. Boot the same kernel image using the alternate application under QEMU/OVMF.
9. Compare the alternate producer's emitted handoff and kernel logs against the documented v3 contract; run the full established kernel path.

Keep tasks narrow. Ask for a source review before integrating the first complete alternate boot path. Do not modify the kernel ABI to accommodate the alternate producer.

## 7. Acceptance criteria

The independent-producer task passes only when:

- A distinct alternate UEFI executable exists and is built from its own producer source.
- A source audit confirms no dependency on current producer implementation files or helpers.
- The existing EFI producer and its default boot path remain unchanged.
- The alternate producer loads and relocates the same kernel image successfully.
- The kernel accepts its v3 handoff and reaches `KM:BOOTVMM:VERIFIED` and `KM:ENTRY`.
- The complete PMM/VMM ownership and permission audits pass.
- The framebuffer initializes and all six expected pixels are confirmed.
- Debug and Release configurations are tested as appropriate; test-only instrumentation remains absent from Release.
- The second architect reviews the implementation and actual owner-provided QEMU/OVMF log.

A successful QEMU/OVMF run establishes compatibility with this second UEFI producer implementation. It does not prove compatibility with every UEFI implementation, non-UEFI loaders, or physical hardware.

## 8. Non-goals and preserved guardrails

- No public v3 structure-layout or entry-envelope changes.
- No v4 activation, resource reclamation, or PMM policy changes.
- No modification to the current EFI producer as part of the alternate producer implementation.
- No kernel PE-to-ELF conversion.
- No GRUB/Limine/Multiboot2 compatibility layer in this task.
- No ARM64 path.
- No claim of physical-machine validation.

Physical-machine validation remains a separate Phase 1 closeout gate.
