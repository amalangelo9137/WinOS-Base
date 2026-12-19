# Post-EBS Execution Boundary Audit

**Status:** Source audit complete; controlled kernel-entry implementation is not authorized by this document.
**Scope:** EFI-Alt's live ExitBootServices path, the currently built producer page-table mapping plan, and the existing x86-64 protocol-v3 kernel entry contract.
**Baseline:** `main` after 11F-3J-2.

## 1. Post-EBS path audit

The live producer path is:

1. `WinOSAltRunEbsOrchestration` obtains a fresh memory map and runs the producer-only `ValidateSnapshot` callback.
2. The callback validates descriptor layout, owned allocations, bitmap coverage, the page-table hierarchy, forbidden stack guards, and the observed transition-stack high-water mark. It does not call firmware services, allocate, free, or log.
3. The orchestration state commits its monotonic `Attempted` latch before the map-buffer allocation record is frozen and before `ExitBootServices` is invoked.
4. A stale `EFI_INVALID_PARAMETER` result may only trigger another `GetMemoryMap` and another validation callback, followed by another `ExitBootServices` attempt using the same frozen map buffer.
5. Once `result.State.Attempted` is true, the caller does not return to `UefiMain`. It emits a QEMU-only direct port-I/O marker and enters `CpuDeadLoop`.

### Findings

- No Boot Services or Runtime Services function is intentionally called after a successful `ExitBootServices` return.
- The post-success diagnostic uses MSVC `__outbyte` to QEMU debugcon port `0xE9`; it does not use UEFI ConOut, allocate, free, or access a firmware protocol.
- The post-attempt terminal-failure path also remains on the owned transition stack and halts; it does not return to the firmware-stack cleanup/console path.
- The only retry operations after a stale map key are the specified fresh-map and EBS operations. The producer validation callback is local code and is constrained to non-firmware operations.
- The current QEMU marker proves that this EBS success path completed under the tested QEMU/OVMF configuration. It does not prove the new CR3 can be activated or that the kernel entry contract is satisfied.

## 2. Current producer mappings are insufficient for kernel entry

The current `EFI-Alt/main.c` mapping plan is constructed from:
- The loaded kernel PE sections.
- The loaded EFI-Alt producer PE sections.
- The usable transition-stack interval, identity-mapped RW/NX.

The page-table builder adds the recursive PML4 entry, but the following protocol-v3 handoff resources are not yet allocated, populated, or included in the mapping plan:

- `WINOS_BOOT_INFO` storage.
- `WINOS_BOOT_X86_64_STATE` storage.
- The final WinOS memory-region array derived from the exact map snapshot paired with the successful EBS call.
- A dedicated kernel stack.
- A GOP/framebuffer snapshot and its required mapping, if framebuffer is to be reported present.

A critical root trust-anchor mismatch also remains: the producer PML4 root is page zero of the bootstrap arena's page-table pool, but the current mapping plan does not identity-map the complete bootstrap arena. The v3 kernel entry contract requires the producer root page to be identity-mapped and requires the complete arena to be readable/writable under the producer root. The recursive alias does not replace that explicit identity-root requirement.

Therefore the currently verified hierarchy is a producer execution hierarchy, not yet a valid v3 kernel-handoff hierarchy. **Do not write CR3 or call `KernelMain` with the current mapping plan.**

## 3. Existing kernel entry contract

The current kernel PE exports `KernelMain` with the Microsoft x64 four-register envelope:

- RCX: pointer to `WINOS_BOOT_INFO`.
- RDX: producer page-table root physical address.
- R8: dedicated kernel stack top.
- R9: recursive mapping index.

`KernelMain` does not dereference the boot-info pointer before forwarding the four values to `KernelStartV2`. `KernelStartV2` validates scalar values and CPU paging state, disables interrupts, installs the producer root in CR3, restores the supported CR4 state, and then verifies the boot-info backing and nested metadata mappings before reading the v3 structure. It subsequently enters the dedicated kernel stack.

The producer must therefore establish all required mappings before the call. The call must be a normal Microsoft x64 call with 32-byte shadow space, 16-byte call-site alignment, and correct nonvolatile-register handling. The four register arguments must be sourced from producer-owned validated state, not from untrusted boot-info fields.

Protocol v3 remains the only active handoff. No v4 dispatch or v4 resource reclamation is authorized.

## 4. Required work before kernel-entry implementation

The next implementation task must, as one bounded integration sequence:

1. Allocate page-isolated boot-info and architecture-state storage.
2. Allocate and populate the final WinOS memory-region array from the exact successful EBS snapshot, with overflow-safe translation and complete live-allocation reservations.
3. Allocate a dedicated kernel stack with a defined guard policy and map its usable pages RW/NX.
4. Add the full bootstrap arena identity mapping RW/NX, proving root identity mapping and bitmap/pool backing.
5. Capture GOP before EBS and add a validated framebuffer mapping/descriptor, or explicitly publish framebuffer unavailable with zeroed fields.
6. Rebuild and independently verify the complete producer hierarchy against all required mappings, seven page-granular disjoint handoff ranges, permissions, recursive slot 509, and ownership constraints.
7. Populate the exact v3 metadata and independently validate all fields before the irreversible EBS attempt.
8. After EBS success, perform only the audited ABI transition: pass the four producer-owned scalars in RCX/RDX/R8/R9 and call the kernel PE's configured `AddressOfEntryPoint` (`KernelMain`), not `KernelStartV2`.
9. Keep a QEMU-only diagnostic path for any pre-entry/transition failure that does not invoke firmware after EBS.

No kernel-entry code is authorized until these prerequisites and the independent source review are complete.

## 5. Explicit non-claims

This audit does not claim:
- Kernel entry has been attempted.
- CR3 has been switched to the EFI-Alt hierarchy.
- The current EFI-Alt mapping plan satisfies the full protocol-v3 handoff.
- Physical-machine or non-UEFI loader support.
- Protocol-v4 activation.
