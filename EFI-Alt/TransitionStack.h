#ifndef WINOS_ALT_TRANSITION_STACK_H
#define WINOS_ALT_TRANSITION_STACK_H

#include <Uefi.h>

#define WINOS_ALT_STACK_PAGE_SIZE       0x1000ULL
#define WINOS_ALT_STACK_USABLE_PAGES    64ULL
#define WINOS_ALT_STACK_GUARD_PAGES     1ULL
#define WINOS_ALT_STACK_TOTAL_PAGES     (WINOS_ALT_STACK_USABLE_PAGES + (2ULL * WINOS_ALT_STACK_GUARD_PAGES))
#define WINOS_ALT_STACK_USABLE_SIZE     (WINOS_ALT_STACK_USABLE_PAGES * WINOS_ALT_STACK_PAGE_SIZE)
#define WINOS_ALT_STACK_ALLOCATION_SIZE (WINOS_ALT_STACK_TOTAL_PAGES * WINOS_ALT_STACK_PAGE_SIZE)

typedef struct WINOS_ALT_TRANSITION_STACK {
    EFI_PHYSICAL_ADDRESS AllocationBase;
    UINTN AllocationPages;
    EFI_PHYSICAL_ADDRESS UsablePhysicalBase;
    UINT64 UsableSize;
    UINT64 UsableTop;
    EFI_PHYSICAL_ADDRESS LowerGuardPhysicalBase;
    EFI_PHYSICAL_ADDRESS UpperGuardPhysicalBase;
    UINT64 OldFirmwareStackPointer;
} WINOS_ALT_TRANSITION_STACK;

typedef VOID (EFIAPI *WINOS_ALT_STACK_ENTRY)(VOID* Context);

/*
 * Allocates one contiguous EfiLoaderData extent:
 *   [lower guard reservation][256 KiB usable stack][upper guard reservation]
 *
 * The guard pages remain allocated/reserved in the final memory map but must
 * be omitted from the alternate producer's page tables. The usable stack is
 * identity-mapped RW/NX before it becomes active and remains mapped through
 * the kernel's initial handoff verification.
 */
EFI_STATUS EFIAPI WinOSAltAllocateTransitionStack(
    EFI_BOOT_SERVICES* BootServices,
    WINOS_ALT_TRANSITION_STACK* Stack);

/*
 * Scalar/extent validation only. This does not prove that the physical pages
 * are mapped or that the final WinOS memory map classifies them as reserved.
 */
BOOLEAN EFIAPI WinOSAltValidateTransitionStack(
    const WINOS_ALT_TRANSITION_STACK* Stack);

/*
 * One-way transition. Entry receives Context in RCX on the owned stack.
 * OldFirmwareStackPointerOut must point to persistent producer storage that
 * remains mapped after the stack switch (not a local on the old firmware
 * stack). If Entry returns, the processor halts; it never restores the old
 * firmware stack.
 */
__declspec(noreturn) VOID EFIAPI WinOSAltEnterTransitionStack(
    UINT64 StackTop,
    WINOS_ALT_STACK_ENTRY Entry,
    VOID* Context,
    UINT64* OldFirmwareStackPointerOut);

#endif
