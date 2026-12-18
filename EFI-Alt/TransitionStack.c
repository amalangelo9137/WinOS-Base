#include "TransitionStack.h"

#define WINOS_ALT_UINT64_MAX (~(UINT64)0)

static VOID WinOSAltZeroStackDescriptor(WINOS_ALT_TRANSITION_STACK* Stack)
{
    volatile UINT8* bytes = (volatile UINT8*)Stack;
    UINTN remaining = sizeof(*Stack);

    while (remaining != 0) {
        *bytes++ = 0;
        --remaining;
    }
}

static BOOLEAN WinOSAltGetEffectiveLimit(
    UINT64 PhysicalAddressLimitExclusive,
    UINT64* EffectiveLimit)
{
    if (EffectiveLimit == NULL ||
        PhysicalAddressLimitExclusive < (1ULL << 36) ||
        PhysicalAddressLimitExclusive > (1ULL << 52) ||
        (PhysicalAddressLimitExclusive &
            (PhysicalAddressLimitExclusive - 1ULL)) != 0) {
        return FALSE;
    }

    *EffectiveLimit = PhysicalAddressLimitExclusive;
    if (*EffectiveLimit > WINOS_ALT_STACK_LOWER_CANONICAL_LIMIT) {
        *EffectiveLimit = WINOS_ALT_STACK_LOWER_CANONICAL_LIMIT;
    }

    return *EffectiveLimit != 0;
}

EFI_STATUS EFIAPI WinOSAltAllocateTransitionStack(
    EFI_BOOT_SERVICES* BootServices,
    UINT64 PhysicalAddressLimitExclusive,
    WINOS_ALT_TRANSITION_STACK* Stack)
{
    EFI_PHYSICAL_ADDRESS allocation_base;
    EFI_STATUS status;
    UINT64 effective_limit;

    if (Stack == NULL)
        return EFI_INVALID_PARAMETER;

    WinOSAltZeroStackDescriptor(Stack);

    if (BootServices == NULL ||
        BootServices->AllocatePages == NULL ||
        BootServices->FreePages == NULL ||
        !WinOSAltGetEffectiveLimit(
            PhysicalAddressLimitExclusive, &effective_limit)) {
        return EFI_INVALID_PARAMETER;
    }

    if (WINOS_ALT_STACK_TOTAL_PAGES == 0 ||
        WINOS_ALT_STACK_ALLOCATION_SIZE / WINOS_ALT_STACK_PAGE_SIZE !=
            WINOS_ALT_STACK_TOTAL_PAGES ||
        WINOS_ALT_STACK_ALLOCATION_SIZE > effective_limit) {
        return EFI_OUT_OF_RESOURCES;
    }

    /*
     * UEFI AllocateMaxAddress takes an inclusive upper bound for the
     * complete allocated range, not a maximum allocation base. Because
     * effective_limit is exclusive, pass effective_limit - 1. The returned
     * base and complete extent are independently checked below.
     */
    allocation_base = effective_limit - 1ULL;
    status = BootServices->AllocatePages(
        AllocateMaxAddress,
        EfiLoaderData,
        (UINTN)WINOS_ALT_STACK_TOTAL_PAGES,
        &allocation_base);

    if (EFI_ERROR(status))
        return status;

    if ((allocation_base & (WINOS_ALT_STACK_PAGE_SIZE - 1ULL)) != 0 ||
        allocation_base >= effective_limit ||
        WINOS_ALT_STACK_ALLOCATION_SIZE > effective_limit - allocation_base) {
        status = BootServices->FreePages(
            allocation_base, (UINTN)WINOS_ALT_STACK_TOTAL_PAGES);
        if (EFI_ERROR(status)) {
            /* Keep the exact firmware-returned ownership for explicit cleanup. */
            Stack->AllocationBase = allocation_base;
            Stack->AllocationPages = (UINTN)WINOS_ALT_STACK_TOTAL_PAGES;
            Stack->PhysicalAddressLimitExclusive = PhysicalAddressLimitExclusive;
            Stack->AllocationOwned = TRUE;
            return status;
        }
        return EFI_COMPROMISED_DATA;
    }

    Stack->AllocationBase = allocation_base;
    Stack->AllocationPages = (UINTN)WINOS_ALT_STACK_TOTAL_PAGES;
    Stack->LowerGuardPhysicalBase = allocation_base;
    Stack->UsablePhysicalBase = allocation_base + WINOS_ALT_STACK_PAGE_SIZE;
    Stack->UsableSize = WINOS_ALT_STACK_USABLE_SIZE;
    Stack->UsableTop = Stack->UsablePhysicalBase + Stack->UsableSize;
    Stack->UpperGuardPhysicalBase = Stack->UsableTop;
    Stack->OldFirmwareStackPointer = 0;
    Stack->PhysicalAddressLimitExclusive = PhysicalAddressLimitExclusive;
    Stack->AllocationOwned = TRUE;

    if (!WinOSAltValidateTransitionStack(Stack)) {
        status = BootServices->FreePages(
            allocation_base, (UINTN)WINOS_ALT_STACK_TOTAL_PAGES);
        if (EFI_ERROR(status)) {
            /* Preserve ownership even when post-allocation rollback fails. */
            Stack->AllocationBase = allocation_base;
            Stack->AllocationPages = (UINTN)WINOS_ALT_STACK_TOTAL_PAGES;
            Stack->PhysicalAddressLimitExclusive = PhysicalAddressLimitExclusive;
            Stack->AllocationOwned = TRUE;
            return status;
        }
        WinOSAltZeroStackDescriptor(Stack);
        return EFI_COMPROMISED_DATA;
    }

    return EFI_SUCCESS;
}

BOOLEAN EFIAPI WinOSAltValidateTransitionStack(
    const WINOS_ALT_TRANSITION_STACK* Stack)
{
    UINT64 allocation_end;
    UINT64 usable_end;
    UINT64 effective_limit;

    if (Stack == NULL ||
        !Stack->AllocationOwned ||
        Stack->AllocationPages != (UINTN)WINOS_ALT_STACK_TOTAL_PAGES ||
        Stack->UsableSize != WINOS_ALT_STACK_USABLE_SIZE ||
        !WinOSAltGetEffectiveLimit(
            Stack->PhysicalAddressLimitExclusive, &effective_limit) ||
        (Stack->AllocationBase & (WINOS_ALT_STACK_PAGE_SIZE - 1ULL)) != 0 ||
        (Stack->UsablePhysicalBase & (WINOS_ALT_STACK_PAGE_SIZE - 1ULL)) != 0 ||
        (Stack->UsableTop & (WINOS_ALT_STACK_PAGE_SIZE - 1ULL)) != 0 ||
        Stack->AllocationBase > WINOS_ALT_UINT64_MAX -
            WINOS_ALT_STACK_ALLOCATION_SIZE ||
        Stack->AllocationBase >= effective_limit ||
        WINOS_ALT_STACK_ALLOCATION_SIZE >
            effective_limit - Stack->AllocationBase) {
        return FALSE;
    }

    allocation_end = Stack->AllocationBase +
        WINOS_ALT_STACK_ALLOCATION_SIZE;
    if (Stack->LowerGuardPhysicalBase != Stack->AllocationBase ||
        Stack->UsablePhysicalBase !=
            Stack->AllocationBase + WINOS_ALT_STACK_PAGE_SIZE ||
        Stack->UsablePhysicalBase > WINOS_ALT_UINT64_MAX - Stack->UsableSize) {
        return FALSE;
    }

    usable_end = Stack->UsablePhysicalBase + Stack->UsableSize;
    if (Stack->UsableTop != usable_end ||
        Stack->UpperGuardPhysicalBase != usable_end ||
        usable_end > WINOS_ALT_UINT64_MAX - WINOS_ALT_STACK_PAGE_SIZE ||
        usable_end + WINOS_ALT_STACK_PAGE_SIZE != allocation_end) {
        return FALSE;
    }

    return TRUE;
}

EFI_STATUS EFIAPI WinOSAltReleaseTransitionStack(
    EFI_BOOT_SERVICES* BootServices,
    WINOS_ALT_TRANSITION_STACK* Stack)
{
    EFI_STATUS status;

    if (BootServices == NULL || BootServices->FreePages == NULL ||
        Stack == NULL || !Stack->AllocationOwned ||
        Stack->AllocationPages != (UINTN)WINOS_ALT_STACK_TOTAL_PAGES) {
        return EFI_INVALID_PARAMETER;
    }

    status = BootServices->FreePages(
        Stack->AllocationBase, Stack->AllocationPages);
    if (!EFI_ERROR(status))
        WinOSAltZeroStackDescriptor(Stack);

    return status;
}
