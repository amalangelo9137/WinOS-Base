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

EFI_STATUS EFIAPI WinOSAltAllocateTransitionStack(
    EFI_BOOT_SERVICES* BootServices,
    WINOS_ALT_TRANSITION_STACK* Stack)
{
    EFI_PHYSICAL_ADDRESS allocation_base = 0;
    EFI_STATUS status;
    const UINT64 allocation_size = WINOS_ALT_STACK_ALLOCATION_SIZE;

    if (BootServices == NULL ||
        BootServices->AllocatePages == NULL ||
        BootServices->FreePages == NULL ||
        Stack == NULL) {
        return EFI_INVALID_PARAMETER;
    }

    WinOSAltZeroStackDescriptor(Stack);

    if ((WINOS_ALT_STACK_PAGE_SIZE & (WINOS_ALT_STACK_PAGE_SIZE - 1ULL)) != 0 ||
        WINOS_ALT_STACK_TOTAL_PAGES == 0 ||
        allocation_size / WINOS_ALT_STACK_PAGE_SIZE != WINOS_ALT_STACK_TOTAL_PAGES) {
        return EFI_INVALID_PARAMETER;
    }

    status = BootServices->AllocatePages(
        AllocateAnyPages,
        EfiLoaderData,
        (UINTN)WINOS_ALT_STACK_TOTAL_PAGES,
        &allocation_base);

    if (EFI_ERROR(status)) {
        return status;
    }

    if ((allocation_base & (WINOS_ALT_STACK_PAGE_SIZE - 1ULL)) != 0 ||
        allocation_base > WINOS_ALT_UINT64_MAX - allocation_size) {
        if (BootServices->FreePages != NULL) {
            (void)BootServices->FreePages(
                allocation_base,
                (UINTN)WINOS_ALT_STACK_TOTAL_PAGES);
        }
        return EFI_OUT_OF_RESOURCES;
    }

    Stack->AllocationBase = allocation_base;
    Stack->AllocationPages = (UINTN)WINOS_ALT_STACK_TOTAL_PAGES;
    Stack->LowerGuardPhysicalBase = allocation_base;
    Stack->UsablePhysicalBase = allocation_base + WINOS_ALT_STACK_PAGE_SIZE;
    Stack->UsableSize = WINOS_ALT_STACK_USABLE_SIZE;
    Stack->UsableTop = Stack->UsablePhysicalBase + Stack->UsableSize;
    Stack->UpperGuardPhysicalBase = Stack->UsableTop;
    Stack->OldFirmwareStackPointer = 0;

    if (!WinOSAltValidateTransitionStack(Stack)) {
        if (BootServices->FreePages != NULL) {
            (void)BootServices->FreePages(
                allocation_base,
                (UINTN)WINOS_ALT_STACK_TOTAL_PAGES);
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

    if (Stack == NULL ||
        Stack->AllocationPages != (UINTN)WINOS_ALT_STACK_TOTAL_PAGES ||
        Stack->UsableSize != WINOS_ALT_STACK_USABLE_SIZE ||
        (Stack->AllocationBase & (WINOS_ALT_STACK_PAGE_SIZE - 1ULL)) != 0 ||
        (Stack->UsablePhysicalBase & (WINOS_ALT_STACK_PAGE_SIZE - 1ULL)) != 0 ||
        (Stack->UsableTop & (WINOS_ALT_STACK_PAGE_SIZE - 1ULL)) != 0 ||
        Stack->AllocationBase > WINOS_ALT_UINT64_MAX - WINOS_ALT_STACK_ALLOCATION_SIZE) {
        return FALSE;
    }

    allocation_end = Stack->AllocationBase + WINOS_ALT_STACK_ALLOCATION_SIZE;
    if (Stack->LowerGuardPhysicalBase != Stack->AllocationBase ||
        Stack->UsablePhysicalBase != Stack->AllocationBase + WINOS_ALT_STACK_PAGE_SIZE ||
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
