# Post-EBS Execution Boundary Audit

**Status:** One-way kernel-entry source implementation added; owner build and QEMU end-to-end validation pending.
**Baseline:** `main` at the 11F-3L-6 protocol-v3 consistency validator integration.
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

## 5. Implemented transfer and remaining validation

The current EFI-Alt/main.c now:

1. Declares a typed EFIAPI kernel-entry function pointer with the four private ABI arguments.
2. Validates the loaded entry address is within the loaded kernel image.
3. Validates the selected producer root is nonzero, page-aligned, and identity-addressed.
4. Validates the boot-info page is nonzero and page-aligned.
5. Validates the dedicated kernel stack has the exact 66-page allocation shape and derives its exclusive top immediately below the upper guard page.
6. Validates the stack top is 16-byte aligned and the recursive slot is in range.
7. On successful EBS only, calls the loaded PE AddressOfEntryPoint with RCX=boot-info, RDX=producer root, R8=dedicated stack top, and R9=recursive index 509.
8. Emits WINOS_ALT_KERNEL_TRANSFER: BEGIN immediately before the call. If the non-returning kernel entry unexpectedly returns, emits WINOS_ALT_KERNEL_RETURNED_UNEXPECTEDLY and halts.

A separate assembly trampoline is not required: the typed Microsoft x64 function-pointer call provides the ABI's shadow space and call-site alignment. The existing transition-stack assembly keeps the C continuation on the retained stack; no old firmware stack is restored after EBS.

**Not yet demonstrated:** local Debug/Release build success for this change, actual execution of the kernel PE entry, kernel CR3 activation, mapping verification, dedicated-stack switch, or end-to-end startup completion.

### Owner validation gate

Run:

```bat
Build-AltEFI.cmd Debug
Build-AltEFI.cmd Release
Run-AltEFI-QEMU.cmd
```

The QEMU debugcon log must show the existing EBS markers followed by WINOS_ALT_KERNEL_TRANSFER: BEGIN, then kernel markers. A successful acceptance run must reach the existing boot/VMM verification, PMM/VMM initialization, memory-permission audit, framebuffer/graphics initialization, and final six-pixel completion marker. Reaching KM:ENTRY alone is not sufficient.

If it fails, capture the complete log from WINOS_ALT_EBS_SUCCESS onward. Do not run on physical hardware.

No standalone EFI-Alt CR3 write is authorized: CR3 activation belongs to the existing KernelStartV2 implementation.
## 6. Explicit non-claims

This audit does not claim that EFI-Alt has called the kernel, that the kernel has consumed the handoff, or that end-to-end QEMU acceptance has passed. It does not authorize protocol-v4 activation, change the v3 ABI, modify the original EFI producer, or change PMM reclamation policy.
