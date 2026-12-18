#include "MapBufferPreparation.h"

#define WINOS_ALT_MAP_PAGE_SIZE 4096ULL
#define WINOS_ALT_MAP_PAGE_MASK (WINOS_ALT_MAP_PAGE_SIZE - 1ULL)

static BOOLEAN WinOSAltMapAddNoOverflow(
    UINTN Left,
    UINTN Right,
    UINTN* Result)
{
    if (Result == NULL || Right > ((UINTN)~(UINTN)0) - Left)
        return FALSE;
    *Result = Left + Right;
    return TRUE;
}

static BOOLEAN WinOSAltMapMultiplyNoOverflow(
    UINTN Left,
    UINTN Right,
    UINTN* Result)
{
    if (Result == NULL ||
        (Left != 0 && Right > ((UINTN)~(UINTN)0) / Left))
        return FALSE;
    *Result = Left * Right;
    return TRUE;
}

static VOID WinOSAltMapClearBuffer(WINOS_ALT_MAP_BUFFER* Buffer)
{
    volatile UINT8* bytes = (volatile UINT8*)Buffer;
    UINTN remaining = sizeof(*Buffer);

    while (remaining != 0) {
        *bytes++ = 0;
        --remaining;
    }
}

EFI_STATUS EFIAPI WinOSAltCalculateMapBufferPlan(
    UINTN RequiredBytes,
    UINTN DescriptorSize,
    UINTN HeadroomDescriptors,
    WINOS_ALT_MAP_BUFFER_PLAN* Plan)
{
    UINTN required_descriptors;
    UINTN descriptor_capacity;
    UINTN capacity_bytes;
    UINTN rounded_bytes;
    UINTN pages;

    if (Plan == NULL)
        return EFI_INVALID_PARAMETER;

    Plan->RequiredBytes = 0;
    Plan->DescriptorSize = 0;
    Plan->RequiredDescriptors = 0;
    Plan->HeadroomDescriptors = 0;
    Plan->CapacityBytes = 0;
    Plan->AllocationPages = 0;

    if (RequiredBytes == 0 || HeadroomDescriptors == 0 ||
        DescriptorSize < sizeof(EFI_MEMORY_DESCRIPTOR) ||
        (DescriptorSize % sizeof(UINT64)) != 0)
        return EFI_INVALID_PARAMETER;

    required_descriptors = RequiredBytes / DescriptorSize;
    if ((RequiredBytes % DescriptorSize) != 0) {
        if (!WinOSAltMapAddNoOverflow(
                required_descriptors, 1, &required_descriptors))
            return EFI_OUT_OF_RESOURCES;
    }

    if (!WinOSAltMapAddNoOverflow(
            required_descriptors, HeadroomDescriptors,
            &descriptor_capacity) ||
        !WinOSAltMapMultiplyNoOverflow(
            descriptor_capacity, DescriptorSize, &capacity_bytes) ||
        !WinOSAltMapAddNoOverflow(
            capacity_bytes, (UINTN)WINOS_ALT_MAP_PAGE_MASK,
            &rounded_bytes))
        return EFI_OUT_OF_RESOURCES;

    rounded_bytes &= ~(UINTN)WINOS_ALT_MAP_PAGE_MASK;
    pages = rounded_bytes / (UINTN)WINOS_ALT_MAP_PAGE_SIZE;
    if (pages == 0 || rounded_bytes == 0)
        return EFI_OUT_OF_RESOURCES;

    Plan->RequiredBytes = RequiredBytes;
    Plan->DescriptorSize = DescriptorSize;
    Plan->RequiredDescriptors = required_descriptors;
    Plan->HeadroomDescriptors = HeadroomDescriptors;
    Plan->CapacityBytes = rounded_bytes;
    Plan->AllocationPages = pages;
    return EFI_SUCCESS;
}

VOID EFIAPI WinOSAltMapBufferInitialize(
    WINOS_ALT_MAP_BUFFER* Buffer)
{
    if (Buffer != NULL)
        WinOSAltMapClearBuffer(Buffer);
}

EFI_STATUS EFIAPI WinOSAltAdoptMapBuffer(
    EFI_PHYSICAL_ADDRESS PhysicalBase,
    UINTN AllocationPages,
    const WINOS_ALT_MAP_BUFFER_PLAN* Plan,
    WINOS_ALT_MAP_BUFFER* Buffer)
{
    UINTN allocation_bytes;

    if (Buffer == NULL)
        return EFI_INVALID_PARAMETER;

    if (Buffer->Owned || Plan == NULL || AllocationPages == 0 ||
        Plan->CapacityBytes == 0 ||
        (Plan->CapacityBytes & (UINTN)WINOS_ALT_MAP_PAGE_MASK) != 0 ||
        Plan->DescriptorSize < sizeof(EFI_MEMORY_DESCRIPTOR) ||
        (Plan->DescriptorSize % sizeof(UINT64)) != 0 ||
        Plan->RequiredBytes == 0 ||
        Plan->RequiredBytes > Plan->CapacityBytes ||
        AllocationPages < Plan->AllocationPages ||
        Plan->AllocationPages !=
            Plan->CapacityBytes / (UINTN)WINOS_ALT_MAP_PAGE_SIZE ||
        (PhysicalBase & WINOS_ALT_MAP_PAGE_MASK) != 0 ||
        !WinOSAltMapMultiplyNoOverflow(
            AllocationPages, (UINTN)WINOS_ALT_MAP_PAGE_SIZE,
            &allocation_bytes) ||
        Plan->CapacityBytes > allocation_bytes ||
        allocation_bytes > ((UINTN)~(UINTN)0) - (UINTN)PhysicalBase)
        return EFI_INVALID_PARAMETER;

    Buffer->PhysicalBase = PhysicalBase;
    Buffer->AllocationPages = AllocationPages;
    Buffer->CapacityBytes = Plan->CapacityBytes;
    Buffer->DescriptorSize = Plan->DescriptorSize;
    Buffer->ExitBootServicesAttempted = FALSE;
    Buffer->Owned = TRUE;
    return EFI_SUCCESS;
}

BOOLEAN EFIAPI WinOSAltMapBufferCanReplace(
    const WINOS_ALT_MAP_BUFFER* Buffer)
{
    return Buffer != NULL && Buffer->Owned &&
        !Buffer->ExitBootServicesAttempted;
}

EFI_STATUS EFIAPI WinOSAltValidateMapBufferResult(
    const WINOS_ALT_MAP_BUFFER* Buffer,
    UINTN ReturnedBytes,
    UINTN DescriptorSize)
{
    if (Buffer == NULL || !Buffer->Owned ||
        Buffer->CapacityBytes == 0 || Buffer->DescriptorSize == 0 ||
        ReturnedBytes == 0 || DescriptorSize == 0)
        return EFI_INVALID_PARAMETER;

    if (DescriptorSize != Buffer->DescriptorSize ||
        (DescriptorSize % sizeof(UINT64)) != 0 ||
        DescriptorSize < sizeof(EFI_MEMORY_DESCRIPTOR))
        return EFI_COMPROMISED_DATA;

    if (ReturnedBytes > Buffer->CapacityBytes)
        return EFI_BUFFER_TOO_SMALL;

    if ((ReturnedBytes % DescriptorSize) != 0)
        return EFI_COMPROMISED_DATA;

    return EFI_SUCCESS;
}

BOOLEAN EFIAPI WinOSAltMapBufferMarkExitAttempted(
    WINOS_ALT_MAP_BUFFER* Buffer)
{
    if (Buffer == NULL || !Buffer->Owned ||
        Buffer->ExitBootServicesAttempted)
        return FALSE;

    Buffer->ExitBootServicesAttempted = TRUE;
    return TRUE;
}

BOOLEAN EFIAPI WinOSAltMapBufferCanRelease(
    const WINOS_ALT_MAP_BUFFER* Buffer)
{
    return Buffer != NULL && Buffer->Owned &&
        !Buffer->ExitBootServicesAttempted;
}

BOOLEAN EFIAPI WinOSAltMapBufferRecordReleased(
    WINOS_ALT_MAP_BUFFER* Buffer)
{
    if (!WinOSAltMapBufferCanRelease(Buffer))
        return FALSE;

    WinOSAltMapClearBuffer(Buffer);
    return TRUE;
}
