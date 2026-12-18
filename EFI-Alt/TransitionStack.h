#ifndef WINOS_ALT_TRANSITION_STACK_H
#define WINOS_ALT_TRANSITION_STACK_H

#include <Uefi.h>

#define WINOS_ALT_STACK_PAGE_SIZE       0x1000ULL
#define WINOS_ALT_STACK_USABLE_PAGES    64ULL
#define WINOS_ALT_STACK_GUARD_PAGES     1ULL
#define WINOS_ALT_STACK_TOTAL_PAGES     (WINOS_ALT_STACK_USABLE_PAGES + (2ULL * WINOS_ALT_STACK_GUARD_PAGES))
#define WINOS_ALT_STACK_USABLE_SIZE     (WINOS_ALT_STACK_USABLE_PAGES * WINOS_ALT_STACK_PAGE_SIZE)
#define WINOS_ALT_STACK_ALLOCATION_SIZE (WINOS_ALT_STACK_TOTAL_PAGES * WINOS_ALT_STACK_PAGE_SIZE)
#define WINOS_ALT_STACK_LOWER_CANONICAL_LIMIT 0x0000800000000000ULL

typedef struct WINOS_ALT_TRANSITION_STACK {
    EFI_PHYSICAL_ADDRESS AllocationBase;
    UINTN AllocationPages;
    EFI_PHYSICAL_ADDRESS UsablePhysicalBase;
    UINT64 UsableSize;
    UINT64 UsableTop;
    EFI_PHYSICAL_ADDRESS LowerGuardPhysicalBase;
    EFI_PHYSICAL_ADDRESS UpperGuardPhysicalBase;
    UINT64 OldFirmwareStackPointer;
    UINT64 PhysicalAddressLimitExclusive;
    BOOLEAN AllocationOwned;
} WINOS_ALT_TRANSITION_STACK;

typedef EFI_STATUS (EFIAPI *WINOS_ALT_STACK_ENTRY)(VOID* Context);

/*
 * Allocates one contiguous EfiLoaderData extent with AllocateMaxAddress.
 * The complete 66-page extent, including both guard reservations, is bounded
 * by min(PhysicalAddressLimitExclusive, the lower canonical boundary).
 * PhysicalAddressLimitExclusive must come from a validated CPU-state snapshot.
 */
EFI_STATUS EFIAPI WinOSAltAllocateTransitionStack(
    EFI_BOOT_SERVICES* BootServices,
    UINT64 PhysicalAddressLimitExclusive,
    WINOS_ALT_TRANSITION_STACK* Stack);

/* Scalar/extent validation; does not prove page-table mappings or final-map ownership. */
BOOLEAN EFIAPI WinOSAltValidateTransitionStack(
    const WINOS_ALT_TRANSITION_STACK* Stack);

/* Release only before the first ExitBootServices attempt. */
EFI_STATUS EFIAPI WinOSAltReleaseTransitionStack(
    EFI_BOOT_SERVICES* BootServices,
    WINOS_ALT_TRANSITION_STACK* Stack);

/*
 * Reversible stack transition. Entry receives Context in RCX on the owned
 * stack and returns an EFI_STATUS. The trampoline restores the saved firmware
 * RSP before returning that status to its caller. OldFirmwareStackPointerOut
 * must point to persistent producer storage.
 */
EFI_STATUS EFIAPI WinOSAltEnterTransitionStack(
    UINT64 StackTop,
    WINOS_ALT_STACK_ENTRY Entry,
    VOID* Context,
    UINT64* OldFirmwareStackPointerOut);

#endif
