#include "MapBufferUefi.h"

#define WINOS_ALT_MAP_UEFI_PAGE_SIZE 4096ULL
#define WINOS_ALT_MAP_UEFI_PAGE_MASK (WINOS_ALT_MAP_UEFI_PAGE_SIZE - 1ULL)
#define WINOS_ALT_MAP_UEFI_LOWER_CANONICAL_LIMIT 0x0000800000000000ULL

static VOID WinOSAltMapUefiClearBytes(volatile UINT8* Bytes, UINTN Length)
{
    while (Length != 0) {
        *Bytes++ = 0;
        --Length;
    }
}

static VOID WinOSAltMapUefiClearAllocationRecord(
    WINOS_ALT_MAP_BUFFER_ALLOCATION* Allocation)
{
    WinOSAltMapUefiClearBytes(
        (volatile UINT8*)Allocation, sizeof(*Allocation));
}

static BOOLEAN WinOSAltMapUefiValidateLimit(UINT64 Limit, UINT64* Effective)
{
    if (Effective == NULL || Limit < (1ULL << 36) ||
        Limit > (1ULL << 52) || (Limit & (Limit - 1ULL)) != 0)
        return FALSE;

    *Effective = Limit;
    if (*Effective > WINOS_ALT_MAP_UEFI_LOWER_CANONICAL_LIMIT)
        *Effective = WINOS_ALT_MAP_UEFI_LOWER_CANONICAL_LIMIT;
    return *Effective != 0;
}

static BOOLEAN WinOSAltMapUefiValidatePlan(
    const WINOS_ALT_MAP_BUFFER_PLAN* Plan,
    UINTN* Pages,
    UINTN* Bytes)
{
    UINTN expected_bytes;

    if (Plan == NULL || Pages == NULL || Bytes == NULL ||
        Plan->RequiredBytes == 0 || Plan->DescriptorSize == 0 ||
        Plan->DescriptorSize < sizeof(EFI_MEMORY_DESCRIPTOR) ||
        (Plan->DescriptorSize % sizeof(UINT64)) != 0 ||
        Plan->HeadroomDescriptors == 0 || Plan->RequiredDescriptors == 0 ||
        Plan->AllocationPages == 0 ||
        Plan->AllocationPages > ((UINTN)~(UINTN)0) /
            (UINTN)WINOS_ALT_MAP_UEFI_PAGE_SIZE)
        return FALSE;

    expected_bytes = Plan->AllocationPages *
        (UINTN)WINOS_ALT_MAP_UEFI_PAGE_SIZE;
    if (Plan->CapacityBytes != expected_bytes ||
        Plan->RequiredBytes > Plan->CapacityBytes)
        return FALSE;

    *Pages = Plan->AllocationPages;
    *Bytes = expected_bytes;
    return TRUE;
}

static EFI_STATUS WinOSAltMapUefiAllocateOne(
    EFI_BOOT_SERVICES* BootServices,
    UINT64 EffectiveLimit,
    const WINOS_ALT_MAP_BUFFER_PLAN* Plan,
    WINOS_ALT_MAP_BUFFER* Buffer)
{
    EFI_PHYSICAL_ADDRESS address;
    EFI_STATUS status;
    UINTN pages;
    UINTN bytes;

    if (!WinOSAltMapUefiValidatePlan(Plan, &pages, &bytes))
        return EFI_INVALID_PARAMETER;

    if (BootServices == NULL || BootServices->AllocatePages == NULL ||
        BootServices->FreePages == NULL || EffectiveLimit == 0 ||
        (UINT64)pages > EffectiveLimit / WINOS_ALT_MAP_UEFI_PAGE_SIZE)
        return EFI_INVALID_PARAMETER;

    address = EffectiveLimit - 1ULL;
    status = BootServices->AllocatePages(
        AllocateMaxAddress, EfiLoaderData, pages, &address);
    if (EFI_ERROR(status))
        return status;

    if ((address & WINOS_ALT_MAP_UEFI_PAGE_MASK) != 0 ||
        address >= EffectiveLimit ||
        (UINT64)bytes > EffectiveLimit - address ||
        address > (UINT64)(~(UINTN)0) ||
        (UINT64)bytes > (UINT64)(~(UINTN)0) - (UINTN)address) {
        status = BootServices->FreePages(address, pages);
        if (EFI_ERROR(status)) {
            WinOSAltMapBufferInitialize(Buffer);
            Buffer->PhysicalBase = address;
            Buffer->AllocationPages = pages;
            Buffer->CapacityBytes = bytes;
            Buffer->DescriptorSize = Plan->DescriptorSize;
            Buffer->Owned = TRUE;
            return status;
        }
        return EFI_COMPROMISED_DATA;
    }

    WinOSAltMapUefiClearBytes((volatile UINT8*)(UINTN)address, bytes);
    WinOSAltMapBufferInitialize(Buffer);
    status = WinOSAltAdoptMapBuffer(address, pages, Plan, Buffer);
    if (EFI_ERROR(status)) {
        EFI_STATUS rollback = BootServices->FreePages(address, pages);
        if (EFI_ERROR(rollback)) {
            Buffer->PhysicalBase = address;
            Buffer->AllocationPages = pages;
            Buffer->CapacityBytes = bytes;
            Buffer->DescriptorSize = Plan->DescriptorSize;
            Buffer->Owned = TRUE;
            return rollback;
        }
        WinOSAltMapBufferInitialize(Buffer);
        return status;
    }

    return EFI_SUCCESS;
}

VOID EFIAPI WinOSAltMapBufferAllocationInitialize(
    WINOS_ALT_MAP_BUFFER_ALLOCATION* Allocation)
{
    if (Allocation != NULL)
        WinOSAltMapUefiClearAllocationRecord(Allocation);
}

EFI_STATUS EFIAPI WinOSAltAllocateMapBuffer(
    EFI_BOOT_SERVICES* BootServices,
    UINT64 PhysicalAddressLimitExclusive,
    const WINOS_ALT_MAP_BUFFER_PLAN* Plan,
    WINOS_ALT_MAP_BUFFER_ALLOCATION* Allocation)
{
    UINT64 effective_limit;
    EFI_STATUS status;

    if (Allocation == NULL)
        return EFI_INVALID_PARAMETER;

    WinOSAltMapBufferAllocationInitialize(Allocation);
    if (BootServices == NULL || BootServices->AllocatePages == NULL ||
        BootServices->FreePages == NULL ||
        !WinOSAltMapUefiValidateLimit(
            PhysicalAddressLimitExclusive, &effective_limit))
        return EFI_INVALID_PARAMETER;

    WinOSAltMapBufferInitialize(&Allocation->Active);
    status = WinOSAltMapUefiAllocateOne(
        BootServices, effective_limit, Plan, &Allocation->Active);
    if (EFI_ERROR(status)) {
        if (Allocation->Active.Owned) {
            Allocation->PhysicalAddressLimitExclusive =
                PhysicalAddressLimitExclusive;
        }
        return status;
    }

    Allocation->PhysicalAddressLimitExclusive =
        PhysicalAddressLimitExclusive;
    return EFI_SUCCESS;
}

EFI_STATUS EFIAPI WinOSAltGrowMapBuffer(
    EFI_BOOT_SERVICES* BootServices,
    const WINOS_ALT_MAP_BUFFER_PLAN* Plan,
    WINOS_ALT_MAP_BUFFER_ALLOCATION* Allocation)
{
    WINOS_ALT_MAP_BUFFER replacement;
    EFI_STATUS status;
    EFI_STATUS rollback;
    UINT64 effective_limit;

    if (BootServices == NULL || BootServices->FreePages == NULL ||
        Allocation == NULL || !Allocation->Active.Owned ||
        !WinOSAltMapBufferCanReplace(&Allocation->Active) ||
        Allocation->PendingCleanupOwned ||
        !WinOSAltMapUefiValidateLimit(
            Allocation->PhysicalAddressLimitExclusive, &effective_limit))
        return EFI_ACCESS_DENIED;

    WinOSAltMapBufferInitialize(&replacement);
    status = WinOSAltMapUefiAllocateOne(
        BootServices, effective_limit, Plan, &replacement);
    if (EFI_ERROR(status)) {
        if (replacement.Owned) {
            Allocation->PendingCleanupBase = replacement.PhysicalBase;
            Allocation->PendingCleanupPages = replacement.AllocationPages;
            Allocation->PendingCleanupOwned = TRUE;
        }
        return status;
    }

    status = BootServices->FreePages(
        Allocation->Active.PhysicalBase,
        Allocation->Active.AllocationPages);
    if (EFI_ERROR(status)) {
        rollback = BootServices->FreePages(
            replacement.PhysicalBase, replacement.AllocationPages);
        if (EFI_ERROR(rollback)) {
            Allocation->PendingCleanupBase = replacement.PhysicalBase;
            Allocation->PendingCleanupPages = replacement.AllocationPages;
            Allocation->PendingCleanupOwned = TRUE;
            return rollback;
        }
        return status;
    }

    (void)WinOSAltMapBufferRecordReleased(&Allocation->Active);
    Allocation->Active = replacement;
    return EFI_SUCCESS;
}

EFI_STATUS EFIAPI WinOSAltValidateOwnedMapBufferResult(
    const WINOS_ALT_MAP_BUFFER_ALLOCATION* Allocation,
    UINTN ReturnedBytes,
    UINTN DescriptorSize)
{
    if (Allocation == NULL)
        return EFI_INVALID_PARAMETER;
    return WinOSAltValidateMapBufferResult(
        &Allocation->Active, ReturnedBytes, DescriptorSize);
}

BOOLEAN EFIAPI WinOSAltMapBufferAllocationMarkExitAttempted(
    WINOS_ALT_MAP_BUFFER_ALLOCATION* Allocation)
{
    if (Allocation == NULL || Allocation->PendingCleanupOwned)
        return FALSE;
    return WinOSAltMapBufferMarkExitAttempted(&Allocation->Active);
}

EFI_STATUS EFIAPI WinOSAltReleaseMapBufferAllocation(
    EFI_BOOT_SERVICES* BootServices,
    WINOS_ALT_MAP_BUFFER_ALLOCATION* Allocation)
{
    EFI_STATUS status;

    if (BootServices == NULL || BootServices->FreePages == NULL ||
        Allocation == NULL)
        return EFI_INVALID_PARAMETER;

    if (Allocation->Active.ExitBootServicesAttempted)
        return EFI_ACCESS_DENIED;

    if (Allocation->PendingCleanupOwned) {
        status = BootServices->FreePages(
            Allocation->PendingCleanupBase,
            Allocation->PendingCleanupPages);
        if (EFI_ERROR(status))
            return status;
        Allocation->PendingCleanupBase = 0;
        Allocation->PendingCleanupPages = 0;
        Allocation->PendingCleanupOwned = FALSE;
    }

    if (Allocation->Active.Owned) {
        status = BootServices->FreePages(
            Allocation->Active.PhysicalBase,
            Allocation->Active.AllocationPages);
        if (EFI_ERROR(status))
            return status;
        (void)WinOSAltMapBufferRecordReleased(&Allocation->Active);
    }

    Allocation->PhysicalAddressLimitExclusive = 0;
    return EFI_SUCCESS;
}
