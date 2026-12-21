# Post-EBS Execution Boundary Audit

**Status (2026-12-21):** One-way kernel-entry implementation and owner Debug/Release builds are closed; the checked-in Debug QEMU/OVMF run reaches the kernel and completes the recorded PMM/VMM, ownership/permission, framebuffer/pixel, and CPU fault-test markers. Full independent-producer design acceptance remains open.
**Baseline:** current `main` after 11F-3M-3 and the 2026-12-21 documentation reconciliation.
**Scope:** Current EFI-Alt mapping construction, populated protocol-v3 handoff, exact EBS snapshot validation, and the existing x86-64 kernel entry contract.

## 1. Post-EBS execution boundary

The live producer path acquires a fresh memory-map snapshot, validates it, and passes that exact snapshot through protocol-v3 population and independent consistency validation before the EBS attempt. The orchestration loop repeats the same process after a stale map key. It freezes the preallocated map buffer and uses only the permitted GetMemoryMap/ExitBootServices retry sequence after the attempt latch.

After EBS success, current code emits direct QEMU debugcon markers and calls the loaded kernel PE entry point from the owned transition stack. It does not call Boot Services, Runtime Services, UEFI ConOut, allocate, or free. If the kernel entry unexpectedly returns, EFI-Alt emits a terminal diagnostic and halts.

## 2. Current mapping inventory — source audit

The current `EFI-Alt/main.c` mapping plan includes:

1. Loaded kernel PE image mappings derived from the inspected PE sections.
2. Loaded EFI-Alt producer PE mappings, retained so the producer continuation remains executable until transfer.
3. Boot-info storage, identity-mapped RW/NX.
4. Architecture-state storage, identity-mapped RW/NX.
5. Complete allocated translated memory-map storage, identity-mapped RW/NX.
6. Usable dedicated kernel stack, identity-mapped RW/NX.
7. Complete bootstrap arena, identity-mapped RW/NX, including the producer PML4 root and bitmap backing.
8. Usable producer transition stack, identity-mapped RW/NX.
9. GOP framebuffer extent, identity-mapped RW/NX/PCD.

The four guard pages (two around each stack allocation) are excluded from mappings. The external non-root page-table store is not treated as a leaf mapping; the producer accesses it under the existing firmware address space, and its ownership and hierarchy are independently verified.

`WinOSAltValidateHandoffMappingInventory` requires exact single mapping records for the seven v3 handoff ranges: boot-info, architecture state, memory-map allocation, usable kernel stack, complete bootstrap arena, usable transition stack, and framebuffer. The mapping-plan analyzer rejects conflicting virtual overlaps and invalid permission combinations. `WinOSAltVerifyPageTableHierarchy` independently walks the constructed hierarchy and checks its ownership, mapping permissions, recursive slot and forbidden ranges before EBS.

The framebuffer is mapped with PRESENT|WRITABLE|NX|PCD, matching the kernel's pre-VMM framebuffer contract. The GOP snapshot is validated against the GCD MMIO evidence and each exact EFI memory-map snapshot before EBS.

## 3. Protocol-v3 handoff consistency

The current producer allocates page-isolated boot-info and architecture-state records, translated memory-map storage, and a dedicated guarded kernel stack. It populates the v3 records from the same EFI snapshot paired with the EBS attempt. The independent `WinOSAltValidatePopulatedProtocolV3Handoff` validator re-reads the published records and translated region array and compares them against the exact snapshot and producer-owned allocation records.

Owner validation reported the dedicated HandoffPopulationValidation Debug test passed with zero failures. The QEMU runtime log subsequently reached the framebuffer handoff, GOP snapshot, v3 population, and EBS-success markers without a `V3_HANDOFF_CONSISTENCY` failure.

## 4. Existing kernel entry contract

The kernel PE entrypoint is `KernelMain`, not `KernelStartV2`. Its Microsoft x64 private entry envelope is:

- RCX: identity pointer to `WINOS_BOOT_INFO`.
- RDX: producer PML4 root physical address.
- R8: dedicated kernel-stack exclusive top.
- R9: recursive mapping index (509).

`KernelMain` forwards these four values without dereferencing boot-info. `KernelStartV2` validates scalar values and supported CPU paging state, disables interrupts, installs the producer root in CR3, validates the recursive root and required identity mappings/permissions, and only then enters the dedicated kernel stack and `KernelMainV2`.

EFI-Alt now calls the loaded kernel PE's configured `AddressOfEntryPoint` using a typed `EFIAPI` function pointer, which uses the Microsoft x64 ABI on x64. The call passes the four values from producer-owned validated records. `WinOSAltValidateKernelEntryEnvelope` now preflights the loaded entry address, selected identity root, boot-info page, dedicated-stack allocation shape/top, and recursive index before the final no-grow snapshot. The producer does not perform a separate CR3 switch. The call remains on the mapped transition stack until `KernelStartV2` validates the handoff and switches to the dedicated kernel stack.

## 5. Implemented transfer and owner runtime validation

The current `EFI-Alt/main.c`:

1. Declares a typed EFIAPI kernel-entry function pointer with the four private ABI arguments.
2. Validates that the loaded entry address is within the loaded kernel image.
3. Validates the selected producer root is nonzero, page-aligned, and identity-addressed.
4. Validates the boot-info page is nonzero and page-aligned.
5. Validates the dedicated kernel stack's exact 66-page allocation shape and derives its exclusive top immediately below the upper guard page.
6. Validates stack-top alignment and recursive index 509.
7. After successful ExitBootServices only, calls the loaded PE `AddressOfEntryPoint` with RCX=boot-info, RDX=producer root, R8=dedicated stack top, and R9=509.
8. Emits `WINOS_ALT_KERNEL_TRANSFER: BEGIN` immediately before the call. An unexpected return emits a distinct marker and halts.

A separate assembly trampoline is not required: the typed Microsoft x64 function-pointer call supplies the ABI's home space and call-site alignment. The existing transition-stack assembly keeps the continuation on the retained owned stack. The producer does not write CR3; CR3 activation belongs to the existing kernel entry.

**Owner validation: CLOSED for the implemented transfer.** Owner-reported Debug and Release EFI-Alt builds passed. The checked-in QEMU debugcon log records `WINOS_ALT_EBS_SUCCESS: BOOT_SERVICES_EXITED` followed by `WINOS_ALT_KERNEL_TRANSFER: BEGIN`. The checked-in serial log then records successful scalar validation, CR3 activation, handoff validation, `KM:BOOTVMM:VERIFIED`, `KM:ENTRY`, PMM/VMM initialization, active VMM ownership audit, framebuffer initialization, pixel completion, and CPU permission fault-test completion.

The QEMU entry address and current kernel PE headers imply a non-preferred kernel load base: logged entry `0x3E1F3F40`, PE entry RVA `0x1AF40`, inferred loaded base `0x3E1D9000`, versus preferred ImageBase `0x140000000`. This is consistent with the loader's fallback/relocation path. The log does not print the relocation delta directly.

## 6. Remaining full-design acceptance gates

This source/runtime audit does **not** declare the whole independent-producer acceptance complete. The approved design separately requires:

- A Release EFI-Alt QEMU/OVMF run reaching the normal kernel, PMM/VMM, ownership, permission, and framebuffer markers. The currently checked-in serial log is a Debug run.
- QEMU screendump or equivalent framebuffer readback proving all six expected pixels for both Debug and Release. Serial `KM:PIXEL:AFTER` is not sufficient by itself.
- A live EFI-Alt run forcing pre-EBS `EFI_BUFFER_TOO_SMALL` map-buffer growth. Existing host harness coverage and the earlier standalone trampoline's sizing call are not a substitute for an integrated producer growth run.
- A live EFI-Alt run forcing `EFI_INVALID_PARAMETER` from ExitBootServices, then obtaining a fresh map/key and retrying with the same frozen buffer. The Debug/Release mocked orchestration harness validates the state machine and operation ordering, but does not exercise real firmware retry behavior.
- A retained explicit PE relocation/base/delta trace. Current QEMU entry and PE metadata imply a non-preferred load address, and the PE validation harness source covers a forced fallback; the runtime log does not explicitly print the relocation delta.
- Separate capacity worksheets for the bootstrap pool and external producer table store. In particular, the fixed 64-page bootstrap extra reserve is not yet justified from the kernel VMM's post-handoff growth requirement; passing runtime tests does not establish that this capacity is adequate or derived.
- Record QEMU/OVMF versions, matching current/alternate kernel PE hashes, and original EFI hash before and after the alternate build/boot.
- Resolve the isolated trampoline's recorded launch-method deviation: the owner launched it as a temporary default `BOOTX64.EFI` application rather than through UEFI Shell. Preserve the successful ABI/stack results but have the second architect explicitly accept or close this deviation.
- Final second-architect review of the alternate source together with Debug/Release logs, live retry/relocation evidence, capacity worksheets, and visual readback.
- Physical-machine validation, which remains a separate Phase 1 closeout gate and has not been performed.

Protocol v3 remains the only active handoff; v4 remains validation-only. No v3 ABI, PMM reclamation policy, or original EFI producer source change is authorized by this audit.
