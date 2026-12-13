# Isolated UEFI Stack-Trampoline Test

This is a test-only UEFI Shell application. It is not the alternate WinOS producer and is not part of the default boot path.

## Build isolation

Run from the WinOS-Base root:

```bat
Build-StackTrampoline-Test.cmd
```

The project deliberately does **not** import `WinOS.props`. It uses separate output and intermediate directories and packages only to:

`Build/StackTrampolineTest/EFI/StackTest/STACKTEST.EFI`

It does not write to `Build/VirtualDrive/EFI/BOOT/BOOTX64.EFI`.

The project expects:
- EDK-II headers at the sibling path `../edk2/MdePkg/Include`;
- Visual Studio 2026 C++/MASM build tools and MSBuild.

The project deliberately links no EDK2 libraries. It defines `EfiMain` as its direct PE entry point and uses only the firmware service pointers supplied through `EFI_SYSTEM_TABLE`. This avoids EDK2-generated `AutoGen.c` module-constructor/destructor lists and PCD library dependencies, which are normally produced by the EDK2 INF/DSC build flow. It still uses the EDK2 headers and the repository's compatibility forced include.

## Test behavior

1. On the firmware-provided stack, allocate a 256 KiB `EfiLoaderData` stack.
2. Switch RSP to that owned allocation.
3. From the owned stack, call `GetMemoryMap` for its required size.
4. From the owned stack, call `AllocatePages` for a memory-map buffer.
5. From the owned stack, call `GetMemoryMap` again with the allocated buffer.
6. At each assembly call boundary, record caller RSP and verify:
   - caller RSP is 16-byte aligned;
   - the complete 32-byte shadow area is inside the owned stack;
   - the additional 8-byte fifth argument for `GetMemoryMap` and each wrapper's local context/function-pointer slots are inside the owned stack;
   - the worker trampoline's saved old-stack/context/results/worker slots are also inside the owned stack.
7. Verify RBX, RBP, RDI, RSI, and R12–R15 sentinels across the worker call and each firmware service call.
8. Return to the original firmware stack, report the result, and free the test allocations.

The test does not call `ExitBootServices`. It is expected to return to UEFI Shell.
The app prints the stack bounds, each recorded call-site RSP, the memory-map statuses, and the nonvolatile-register sentinel masks so the runtime evidence can be checked without a debugger.

## Runtime procedure

Use a separate FAT test disk/image containing the packaged test app. Launch it explicitly from UEFI Shell:

```text
fs0:\EFI\StackTest\STACKTEST.EFI
```

Use a disposable OVMF variable store. Do not create a persistent Boot Manager entry or change BootOrder. Do not warm-reboot a failed firmware session; terminate QEMU and start a fresh process with a fresh disposable variable store.

## Required review evidence

Preserve:
- MSBuild output and compiler/toolchain versions;
- generated `.asm` listings for the C worker;
- linker map;
- disassembly around every `AllocatePages` and `GetMemoryMap` call;
- the recorded call-site RSP values and stack bounds from the test run;
- confirmation that the default EFI artifact hash did not change.

After the UEFI Shell test returns, run `Verify-StackTrampoline-DefaultEFI.cmd` from the repository root. It compares the current default EFI artifact with the pre-build local hash captured by the build script.

The MASM test trampoline temporarily switches stacks and restores the firmware stack so the test application can clean up. It is deliberately not an exception/unwind boundary: no exception or stack unwind may cross the switched-stack interval. This test-only return path is not the production producer's one-way post-`ExitBootServices` transition.
