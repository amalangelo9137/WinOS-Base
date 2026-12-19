# Post-EBS Execution Boundary Audit

**Status:** Updated source audit — handoff prerequisites present in the current EFI-Alt source; one-way kernel-entry implementation remains pending.
**Baseline:** `main` at the 11F-3L-6 protocol-v3 consistency validator integration.
**Scope:** Current EFI-Alt mapping construction, populated protocol-v3 handoff, exact EBS snapshot validation, and the existing x86-64 kernel entry contract.

## 1. Post-EBS execution boundary

The live producer path acquires a fresh memory-map snapshot, validates it, and passes that exact snapshot through protocol-v3 population and independent consistency validation before the EBS attempt. The orchestration loop repeats the same process after a stale map key. It freezes the preallocated map buffer and uses only the permitted GetMemoryMap/ExitBootServices retry sequence after the attempt latch.

After EBS success, current code emits direct QEMU debugcon markers and halts on the owned transition stack. It does not call Boot Services, Runtime Services, UEFI ConOut, allocate, or free. This is the boundary to replace with the one-way kernel entry call.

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

EFI-Alt must therefore call the loaded kernel PE's configured `AddressOfEntryPoint` using a normal Microsoft x64 call. The producer must not perform a separate CR3 switch. The call must preserve the transition stack until `KernelStartV2` has safely switched to the dedicated kernel stack. The four arguments must come from producer-owned validated records, not by dereferencing untrusted boot-info after EBS.

## 5. Remaining implementation

The next bounded change is the one-way post-EBS transfer:

1. Retain the validated kernel entry address and producer-owned argument values through the EBS boundary.
2. On successful EBS only, call the kernel PE `AddressOfEntryPoint` with RCX/RDX/R8/R9 as specified.
3. Ensure the call site satisfies Microsoft x64 shadow-space and stack-alignment requirements. A typed Microsoft x64 function pointer or a dedicated assembly trampoline may be used; do not invent a second ABI.
4. Do not return to firmware cleanup, console, or Boot Services paths. If the kernel entry unexpectedly returns, halt using a local CPU-only terminal path.
5. Keep a QEMU-only direct debugcon marker immediately before transfer, and add a distinct marker at kernel entry for diagnosis.
6. Do not count reaching `KernelMain` as acceptance. Require the existing kernel boot-preflight, PMM/VMM, memory-permission, framebuffer, and six-pixel completion markers.

No standalone EFI-Alt CR3 write is authorized: CR3 activation belongs to the existing `KernelStartV2` implementation.

## 6. Explicit non-claims

This audit does not claim that EFI-Alt has called the kernel, that the kernel has consumed the handoff, or that end-to-end QEMU acceptance has passed. It does not authorize protocol-v4 activation, change the v3 ABI, modify the original EFI producer, or change PMM reclamation policy.
