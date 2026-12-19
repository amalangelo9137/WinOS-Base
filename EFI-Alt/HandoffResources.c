#include "HandoffResources.h"

#define WINOS_ALT_HANDOFF_PAGE_MASK 4095ULL
#define WINOS_ALT_HANDOFF_LOWER_CANONICAL_LIMIT 0x0000800000000000ULL
#define WINOS_ALT_HANDOFF_UINT64_MAX (~(UINT64)0)

static VOID WinOSAltHandoffClearBytes(volatile UINT8* Bytes, UINTN Length)
{
    while (Length != 0) {
        *Bytes++ = 0;
        --Length;
    }
}

static VOID WinOSAltHandoffClearResources(WINOS_ALT_HANDOFF_RESOURCES* Resources)
{
    WinOSAltHandoffClearBytes((volatile UINT8*)Resources, sizeof(*Resources));
}

static BOOLEAN WinOSAltHandoffGetEffectiveLimit(UINT64 Limit, UINT64* Effective)
{
    if (Effective == NULL || Limit < (1ULL << 36) ||
        Limit > (1ULL << 52) || (Limit & (Limit - 1ULL)) != 0)
        return FALSE;
    *Effective = Limit;
    if (*Effective > WINOS_ALT_HANDOFF_LOWER_CANONICAL_LIMIT)
        *Effective = WINOS_ALT_HANDOFF_LOWER_CANONICAL_LIMIT;
    return *Effective != 0;
}

static BOOLEAN WinOSAltHandoffGetExtent(
    EFI_PHYSICAL_ADDRESS Base, UINTN Pages, UINT64* End)
{
    UINT64 size;
    if (End == NULL || Pages == 0 ||
        (Base & WINOS_ALT_HANDOFF_PAGE_MASK) != 0 ||
        (UINT64)Pages > WINOS_ALT_HANDOFF_UINT64_MAX / 4096ULL)
        return FALSE;
    size = (UINT64)Pages * 4096ULL;
    if (size > WINOS_ALT_HANDOFF_UINT64_MAX - Base)
        return FALSE;
    *End = Base + size;
    return TRUE;
}

static BOOLEAN WinOSAltHandoffOverlap(
    UINT64 ABase, UINT64 AEnd, UINT64 BBase, UINT64 BEnd)
{
    return ABase < BEnd && BBase < AEnd;
}

static EFI_STATUS WinOSAltHandoffAllocateOne(
    EFI_BOOT_SERVICES* BootServices,
    UINT64 EffectiveLimit,
    UINTN Pages,
    WINOS_ALT_HANDOFF_ALLOCATION_RANGE* Range)
{
    EFI_PHYSICAL_ADDRESS address;
    EFI_STATUS status;
    UINT64 bytes;

    if (Range == NULL || Pages == 0 ||
        (UINT64)Pages > WINOS_ALT_HANDOFF_UINT64_MAX / 4096ULL)
        return EFI_INVALID_PARAMETER;

    bytes = (UINT64)Pages * 4096ULL;
    if (bytes > EffectiveLimit)
        return EFI_OUT_OF_RESOURCES;

    address = EffectiveLimit - 1ULL;
    status = BootServices->AllocatePages(
        AllocateMaxAddress, EfiLoaderData, Pages, &address);
    if (EFI_ERROR(status))
        return status;

    if ((address & WINOS_ALT_HANDOFF_PAGE_MASK) != 0 ||
        address >= EffectiveLimit || bytes > EffectiveLimit - address ||
        address > (UINT64)(~(UINTN)0) ||
        bytes > (UINT64)(~(UINTN)0) - (UINTN)address) {
        status = BootServices->FreePages(address, Pages);
        if (EFI_ERROR(status)) {
            Range->PhysicalBase = address;
            Range->AllocationPages = Pages;
            Range->Owned = TRUE;
            return status;
        }
        return EFI_COMPROMISED_DATA;
    }

    WinOSAltHandoffClearBytes((volatile UINT8*)(UINTN)address, (UINTN)bytes);
    Range->PhysicalBase = address;
    Range->AllocationPages = Pages;
    Range->Owned = TRUE;
    return EFI_SUCCESS;
}

static EFI_STATUS WinOSAltHandoffReleaseOne(
    EFI_BOOT_SERVICES* BootServices,
    WINOS_ALT_HANDOFF_ALLOCATION_RANGE* Range)
{
    EFI_STATUS status;
    if (!Range->Owned)
        return EFI_SUCCESS;
    status = BootServices->FreePages(Range->PhysicalBase, Range->AllocationPages);
    if (!EFI_ERROR(status))
        WinOSAltHandoffClearBytes((volatile UINT8*)Range, sizeof(*Range));
    return status;
}

EFI_STATUS EFIAPI WinOSAltAllocateHandoffResources(
    EFI_BOOT_SERVICES* BootServices,
    UINT64 PhysicalAddressLimitExclusive,
    const WINOS_ALT_HANDOFF_LAYOUT* Layout,
    const WINOS_ALT_HANDOFF_FORBIDDEN_RANGE* ForbiddenRanges,
    UINTN ForbiddenRangeCount,
    WINOS_ALT_HANDOFF_RESOURCES* Resources)
{
    UINT64 effective_limit;
    EFI_STATUS status;

    if (Resources == NULL)
        return EFI_INVALID_PARAMETER;
    WinOSAltHandoffClearResources(Resources);

    if (BootServices == NULL || BootServices->AllocatePages == NULL ||
        BootServices->FreePages == NULL || Layout == NULL ||
        (ForbiddenRangeCount != 0 && ForbiddenRanges == NULL) ||
        !WinOSAltHandoffGetEffectiveLimit(
            PhysicalAddressLimitExclusive, &effective_limit) ||
        Layout->BootInfoPages != 1 ||
        Layout->ArchitectureStatePages != 1 ||
        Layout->MemoryMapPages == 0 ||
        Layout->MemoryMapDescriptorCapacity == 0 ||
        Layout->MemoryMapBytes == 0 ||
        Layout->MemoryMapPages > (UINT64)(~(UINTN)0) ||
        Layout->MemoryMapDescriptorCapacity > (UINT64)(~(UINTN)0) ||
        Layout->MemoryMapBytes > (UINT64)(~(UINTN)0) ||
        Layout->MemoryMapDescriptorCapacity >
            WINOS_ALT_HANDOFF_UINT64_MAX / sizeof(WINOS_MEMORY_REGION) ||
        Layout->MemoryMapPages > WINOS_ALT_HANDOFF_UINT64_MAX / 4096ULL ||
        Layout->MemoryMapBytes > WINOS_ALT_HANDOFF_UINT64_MAX - 4095ULL ||
        Layout->MemoryMapBytes >
            Layout->MemoryMapPages * 4096ULL ||
        Layout->MemoryMapBytes !=
            Layout->MemoryMapDescriptorCapacity * sizeof(WINOS_MEMORY_REGION) ||
        Layout->MemoryMapPages !=
            (Layout->MemoryMapBytes + 4095ULL) / 4096ULL ||
        Layout->TotalAllocationPages !=
            1ULL + 1ULL + Layout->MemoryMapPages +
                WINOS_ALT_HANDOFF_KERNEL_STACK_TOTAL_PAGES ||
        Layout->KernelStackUsablePages != WINOS_ALT_HANDOFF_KERNEL_STACK_USABLE_PAGES ||
        Layout->KernelStackGuardPages != WINOS_ALT_HANDOFF_KERNEL_STACK_GUARD_PAGES ||
        Layout->KernelStackTotalPages != WINOS_ALT_HANDOFF_KERNEL_STACK_TOTAL_PAGES)
        return EFI_INVALID_PARAMETER;

    status = WinOSAltHandoffAllocateOne(
        BootServices, effective_limit, (UINTN)Layout->BootInfoPages,
        &Resources->BootInfo);
    if (EFI_ERROR(status))
        goto cleanup;

    status = WinOSAltHandoffAllocateOne(
        BootServices, effective_limit, (UINTN)Layout->ArchitectureStatePages,
        &Resources->ArchitectureState);
    if (EFI_ERROR(status))
        goto cleanup;

    status = WinOSAltHandoffAllocateOne(
        BootServices, effective_limit, (UINTN)Layout->MemoryMapPages,
        &Resources->MemoryMap);
    if (EFI_ERROR(status))
        goto cleanup;

    status = WinOSAltHandoffAllocateOne(
        BootServices, effective_limit, (UINTN)Layout->KernelStackTotalPages,
        &Resources->KernelStack);
    if (EFI_ERROR(status))
        goto cleanup;

    Resources->MemoryMapDescriptorCapacity =
        (UINTN)Layout->MemoryMapDescriptorCapacity;
    Resources->MemoryMapBytes = (UINTN)Layout->MemoryMapBytes;
    Resources->PhysicalAddressLimitExclusive = PhysicalAddressLimitExclusive;

    status = WinOSAltValidateHandoffResources(
        Resources, ForbiddenRanges, ForbiddenRangeCount);
    if (!EFI_ERROR(status))
        return EFI_SUCCESS;

cleanup:
    {
        EFI_STATUS cleanup_status =
            WinOSAltReleaseHandoffResources(BootServices, Resources);
        return EFI_ERROR(cleanup_status) ? cleanup_status : status;
    }
}

EFI_STATUS EFIAPI WinOSAltValidateHandoffResources(
    const WINOS_ALT_HANDOFF_RESOURCES* Resources,
    const WINOS_ALT_HANDOFF_FORBIDDEN_RANGE* ForbiddenRanges,
    UINTN ForbiddenRangeCount)
{
    const WINOS_ALT_HANDOFF_ALLOCATION_RANGE* ranges[4];
    UINT64 effective_limit;
    UINTN index;

    if (Resources == NULL ||
        (ForbiddenRangeCount != 0 && ForbiddenRanges == NULL) ||
        !WinOSAltHandoffGetEffectiveLimit(
            Resources->PhysicalAddressLimitExclusive, &effective_limit))
        return EFI_INVALID_PARAMETER;

    ranges[0] = &Resources->BootInfo;
    ranges[1] = &Resources->ArchitectureState;
    ranges[2] = &Resources->MemoryMap;
    ranges[3] = &Resources->KernelStack;

    for (index = 0; index < 4; ++index) {
        UINT64 end;
        UINT64 size;
        UINTN other;

        if (!ranges[index]->Owned ||
            !WinOSAltHandoffGetExtent(
                ranges[index]->PhysicalBase, ranges[index]->AllocationPages, &end))
            return EFI_COMPROMISED_DATA;

        size = end - ranges[index]->PhysicalBase;
        if (ranges[index]->PhysicalBase >= effective_limit ||
            size > effective_limit - ranges[index]->PhysicalBase ||
            ranges[index]->PhysicalBase >= WINOS_ALT_HANDOFF_LOWER_CANONICAL_LIMIT ||
            size > WINOS_ALT_HANDOFF_LOWER_CANONICAL_LIMIT -
                ranges[index]->PhysicalBase)
            return EFI_COMPROMISED_DATA;

        for (other = 0; other < index; ++other) {
            UINT64 other_end;
            if (!WinOSAltHandoffGetExtent(
                    ranges[other]->PhysicalBase,
                    ranges[other]->AllocationPages, &other_end) ||
                WinOSAltHandoffOverlap(
                    ranges[index]->PhysicalBase, end,
                    ranges[other]->PhysicalBase, other_end))
                return EFI_COMPROMISED_DATA;
        }

        for (other = 0; other < ForbiddenRangeCount; ++other) {
            UINT64 forbidden_end;
            if (!WinOSAltHandoffGetExtent(
                    ForbiddenRanges[other].PhysicalBase,
                    ForbiddenRanges[other].AllocationPages, &forbidden_end) ||
                WinOSAltHandoffOverlap(
                    ranges[index]->PhysicalBase, end,
                    ForbiddenRanges[other].PhysicalBase, forbidden_end))
                return EFI_COMPROMISED_DATA;
        }
    }

    if (Resources->BootInfo.AllocationPages != 1 ||
        Resources->ArchitectureState.AllocationPages != 1 ||
        Resources->KernelStack.AllocationPages !=
            (UINTN)WINOS_ALT_HANDOFF_KERNEL_STACK_TOTAL_PAGES ||
        Resources->MemoryMapDescriptorCapacity == 0 ||
        Resources->MemoryMapBytes == 0 ||
        Resources->MemoryMapDescriptorCapacity >
            (UINTN)~(UINTN)0 / sizeof(WINOS_MEMORY_REGION) ||
        Resources->MemoryMapBytes !=
            Resources->MemoryMapDescriptorCapacity * sizeof(WINOS_MEMORY_REGION) ||
        Resources->MemoryMapBytes >
            (UINTN)Resources->MemoryMap.AllocationPages * 4096U)
        return EFI_COMPROMISED_DATA;

    return EFI_SUCCESS;
}

EFI_STATUS EFIAPI WinOSAltReleaseHandoffResources(
    EFI_BOOT_SERVICES* BootServices,
    WINOS_ALT_HANDOFF_RESOURCES* Resources)
{
    EFI_STATUS first_error = EFI_SUCCESS;
    EFI_STATUS status;

    if (BootServices == NULL || BootServices->FreePages == NULL ||
        Resources == NULL)
        return EFI_INVALID_PARAMETER;

    status = WinOSAltHandoffReleaseOne(BootServices, &Resources->KernelStack);
    if (EFI_ERROR(status) && !EFI_ERROR(first_error))
        first_error = status;
    status = WinOSAltHandoffReleaseOne(BootServices, &Resources->MemoryMap);
    if (EFI_ERROR(status) && !EFI_ERROR(first_error))
        first_error = status;
    status = WinOSAltHandoffReleaseOne(BootServices, &Resources->ArchitectureState);
    if (EFI_ERROR(status) && !EFI_ERROR(first_error))
        first_error = status;
    status = WinOSAltHandoffReleaseOne(BootServices, &Resources->BootInfo);
    if (EFI_ERROR(status) && !EFI_ERROR(first_error))
        first_error = status;

    if (!EFI_ERROR(first_error)) {
        Resources->MemoryMapDescriptorCapacity = 0;
        Resources->MemoryMapBytes = 0;
        Resources->PhysicalAddressLimitExclusive = 0;
    }
    return first_error;
}
