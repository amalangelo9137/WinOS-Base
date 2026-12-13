# Independent Producer — Isolated Stack-Trampoline Runtime Validation

Date: 2026-12-13

Status: **PASS — owner-supplied QEMU/OVMF runtime output**

## Test scope

The isolated test application exercised an owned 256 KiB stack and called UEFI `AllocatePages` and `GetMemoryMap` through explicit Microsoft x64 ABI assembly wrappers. It checked call-site alignment, stack/shadow-space bounds, and preservation of RBX, RBP, RDI, RSI, and R12–R15 using distinct sentinels.

This validates the isolated stack-switch/firmware-call ABI path. It does not validate the integrated alternate producer, its one-way post-`ExitBootServices` transition, or the full preflight stack bound.

## Owner-supplied runtime output

```text
WinOS isolated x64 stack trampoline test
Stack base: 0x000000001E26D000
Stack top: 0x000000001E2AD000
Worker call-site RSP: 0x000000001E2ACFC0
AllocatePages call-site RSP: 0x000000001E2ACE00
GetMemoryMap sizing call-site RSP: 0x000000001E2ACDF0
GetMemoryMap final call-site RSP: 0x000000001E2ACDF0
Worker stack probe: 0x000000001E2ACE90
Map size: 0x0000000000001650
Descriptor size: 0x0000000000000030
Descriptor version: 0x0000000000000001
Map buffer: 0x000000001E259000
Map buffer pages: 0x0000000000000014
AllocatePages status: 0x0000000000000000
GetMemoryMap sizing status: 0x8000000000000005
GetMemoryMap final status: 0x0000000000000000
Outer sentinel mask: 0x00000000000000FF
AllocatePages sentinel mask: 0x00000000000000FF
GetMemoryMap sizing sentinel mask: 0x00000000000000FF
GetMemoryMap final sentinel mask: 0x00000000000000FF
PASS: switched-stack AllocatePages and GetMemoryMap
PASS: 16-byte call-site alignment and shadow space
PASS: RBX/RBP/RDI/RSI/R12-R15 preserved
PASS: 256 KiB owned stack remained active for firmware calls
```

## Assessment

- `AllocatePages` returned EFI_SUCCESS.
- The sizing `GetMemoryMap` returned EFI_BUFFER_TOO_SMALL, as expected for the null/zero-capacity sizing request.
- The second `GetMemoryMap` returned EFI_SUCCESS.
- All four sentinel masks were `0xFF`, indicating all eight tested nonvolatile registers matched their sentinels at each check.
- The test reported successful call-site alignment and shadow-space checks and confirmed the worker stack probe was within the owned stack.
- The app returned to its caller and reported PASS; its source performs map-buffer and stack-allocation cleanup after the switched-stack worker returns.

## Launch-method deviation

The owner temporarily copied/renamed the test application as `BOOTX64.EFI` so QEMU/OVMF launched it as the default boot application. It was a temporary test-only substitution, not a change to the producer implementation. Therefore this run exercised the firmware-call path but did not follow the README's explicit UEFI Shell launch procedure. This deviation does not invalidate the stack/ABI observations, but the record must not describe the run as a UEFI Shell launch.

## Remaining stack gate

The integrated alternate producer still requires compiler-generated stack-usage evidence and a complete reachable preflight call-path bound. The approved design requires the initial 256 KiB usable stack to have at least a 100% margin: the complete maximum reachable preflight path must be at most 128 KiB. If it exceeds that value, increase the usable capacity to at least twice the analyzed maximum, rounded up to a page boundary. Include nested calls, compiler frames, PE loading/relocation, allocation tracking, page-table construction/self-walk, final-map construction, and retry paths.

This isolated test is a prerequisite pass only. It is not independent-producer implementation or Phase 1 completion.
