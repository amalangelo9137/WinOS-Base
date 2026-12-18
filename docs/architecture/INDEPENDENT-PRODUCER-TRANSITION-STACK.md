# Independent Producer — Owned Transition Stack

Status: integrated into the isolated EFI-Alt application. The owner previously validated the owned-stack continuation in disposable QEMU/OVMF and the linked trampoline disassembly. The address-safety follow-up is implemented; its focused Debug/Release host tests, rebuilt EFI artifacts, and repeat runtime check are pending.

## Source files

- `EFI-Alt/TransitionStack.h`
- `EFI-Alt/TransitionStack.c`
- `EFI-Alt/TransitionStackTrampoline.asm`

These files are new alternate-producer code. They do not include, link, call, or modify the current producer's `EFI/main.c` or `EFI/X64Paging.h`.

## Allocation layout

The initial allocation is one contiguous `EfiLoaderData` extent of 66 pages:

| Extent | Pages | Bytes | Policy |
|---|---:|---:|---|
| Lower guard reservation | 1 | 4 KiB | Allocated/reserved; not mapped in producer page tables |
| Usable transition stack | 64 | 256 KiB | Identity-mapped RW/NX |
| Upper guard reservation | 1 | 4 KiB | Allocated/reserved; not mapped in producer page tables |
| **Total** | **66** | **264 KiB** | One tracked allocation |

The two guard pages are physical allocation reservations, not UEFI page-protection operations. The producer must omit their virtual pages from its own page tables and include the complete 66-page backing extent in its live-allocation/final-memory-map ownership audit. The 256 KiB usable region is the design minimum only; the integrated compiler/call-path analysis may require a larger usable stack.

`WinOSAltAllocateTransitionStack`:
- requires `AllocatePages` and `FreePages`;
- allocates exactly 66 `EfiLoaderData` pages with `AllocateMaxAddress`, using the minimum of the validated CPU physical limit and lower-canonical boundary;
- validates page alignment and the complete allocation end against both exclusive address limits;
- records ownership, the CPU physical-address limit, and allocation, usable, and guard extents;
- validates the descriptor's internal extent relationships;
- frees the allocation if post-allocation validation fails.

`WinOSAltValidateTransitionStack` performs scalar/extent checks, including complete physical/canonical-range compliance. It does not prove page-table mappings or final WinOS memory-map classification; those remain producer-level checks.

## One-way switch

`WinOSAltEnterTransitionStack` is an assembly-only, non-returning transition:
- stores the old firmware RSP through `OldFirmwareStackPointerOut`;
- requires that output pointer to refer to persistent producer storage that remains mapped after the switch, never a local on the old firmware stack;
- switches RSP to the usable stack top and aligns it to 16 bytes;
- reserves 32 bytes of Microsoft x64 shadow space;
- calls the continuation with its context in RCX;
- halts if the continuation unexpectedly returns.

The old firmware stack pointer is retained as diagnostic/recovery state, but the producer does not return to that stack. The assembly path is intentionally not an unwind boundary; no exception or unwind may cross it. The continuation is responsible for obeying the UEFI Microsoft x64 ABI at every subsequent firmware call.

## Current limitations / required next checks

- The current application checkpoint is still terminal: it does not finalize the memory map, call ExitBootServices, install page tables, write CR3, or enter the kernel.
- The owner must rerun the focused allocation harness, Debug/Release EFI builds, and disposable QEMU/OVMF runtime check after the address-safety change.
- The assembly function's caller must validate the stack descriptor and ensure `StackTop`, `Entry`, and the persistent old-RSP output pointer are valid and mapped. The assembly also halts on null stack top, entry, or output pointer.
- The producer must switch before final memory-map acquisition and the first `ExitBootServices` attempt, as required by the approved design.
- The usable stack must remain identity-mapped RW/NX in the producer's active page tables; guard pages must remain unmapped.
- The complete integrated preflight call path must be bounded to at most half the usable stack to preserve the required 100% margin. For 256 KiB, the maximum is 128 KiB; increase the allocation if the measured/derived maximum is larger.

## Review boundary

This is a first source milestone, not a completed transition-stack feature. Before it is integrated, review:
1. C allocation, physical/canonical bounds, overflow, and rollback ownership;
2. MASM argument/register contract and non-returning behavior;
3. caller-side persistence/mapping of `OldFirmwareStackPointerOut`;
4. compiler-generated stack frames and total call-path bound;
5. final-map ownership of all 66 pages and omission of both guard pages from page tables;
6. project/link isolation from the current EFI producer.

Do not mark the independent producer or Phase 1 complete from this milestone.