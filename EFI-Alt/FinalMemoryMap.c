#include "FinalMemoryMap.h"

#define WINOS_ALT_FINAL_MAP_PAGE_SIZE 4096ULL
#define WINOS_ALT_FINAL_MAP_PAGE_MASK (WINOS_ALT_FINAL_MAP_PAGE_SIZE - 1ULL)

static BOOLEAN WinOSAltFinalMapGetExtent(
    EFI_PHYSICAL_ADDRESS Base,
    UINTN Pages,
    UINT64* End)
{
    UINT64 size;

    if (End == NULL || Pages == 0 ||
        (Base & WINOS_ALT_FINAL_MAP_PAGE_MASK) != 0 ||
        (UINT64)Pages > (~0ULL / WINOS_ALT_FINAL_MAP_PAGE_SIZE))
        return FALSE;

    size = (UINT64)Pages * WINOS_ALT_FINAL_MAP_PAGE_SIZE;
    if (size > (~0ULL - Base))
        return FALSE;

    *End = Base + size;
    return TRUE;
}


static BOOLEAN WinOSAltFinalRangesOverlap(
    UINT64 LeftBase, UINT64 LeftEnd, UINT64 RightBase, UINT64 RightEnd)
{
    return LeftBase < RightEnd && RightBase < LeftEnd;
}

EFI_STATUS EFIAPI WinOSAltValidateFinalMemoryMapOwnedRanges(
    const VOID* MemoryMap, UINTN MemoryMapSize, UINTN DescriptorSize,
    const WINOS_ALT_FINAL_OWNED_RANGE* Ranges, UINTN RangeCount,
    const WINOS_ALT_BOOTSTRAP_ARENA* Arena,
    const WINOS_ALT_EXTERNAL_TABLE_STORE_ALLOCATION* ExternalStore)
{
    const UINT8* bytes = (const UINT8*)MemoryMap;
    UINT64 arena_end, store_end;
    UINTN range_index, descriptor_index;

    if (MemoryMap == NULL || Ranges == NULL || RangeCount == 0 ||
        Arena == NULL || ExternalStore == NULL || MemoryMapSize == 0 ||
        DescriptorSize < sizeof(EFI_MEMORY_DESCRIPTOR) ||
        (DescriptorSize % sizeof(UINT64)) != 0 ||
        (((UINTN)MemoryMap) & (sizeof(UINT64) - 1)) != 0 ||
        MemoryMapSize % DescriptorSize != 0 ||
        !WinOSAltFinalMapGetExtent(Arena->PhysicalBase,
            Arena->AllocationPages, &arena_end) ||
        !WinOSAltFinalMapGetExtent(ExternalStore->PhysicalBase,
            ExternalStore->AllocationPages, &store_end))
        return EFI_INVALID_PARAMETER;

    for (range_index = 0; range_index < RangeCount; ++range_index) {
        const WINOS_ALT_FINAL_OWNED_RANGE* range = &Ranges[range_index];
        UINT64 range_end;
        UINTN containing_count = 0;

        if (!WinOSAltFinalMapGetExtent(range->PhysicalBase,
                range->AllocationPages, &range_end) ||
            range->ExpectedType >= EfiMaxMemoryType ||
            WinOSAltFinalRangesOverlap(range->PhysicalBase, range_end,
                Arena->PhysicalBase, arena_end) ||
            WinOSAltFinalRangesOverlap(range->PhysicalBase, range_end,
                ExternalStore->PhysicalBase, store_end))
            return EFI_COMPROMISED_DATA;

        for (UINTN prior = 0; prior < range_index; ++prior) {
            UINT64 prior_end;
            if (!WinOSAltFinalMapGetExtent(Ranges[prior].PhysicalBase,
                    Ranges[prior].AllocationPages, &prior_end) ||
                WinOSAltFinalRangesOverlap(range->PhysicalBase, range_end,
                    Ranges[prior].PhysicalBase, prior_end))
                return EFI_COMPROMISED_DATA;
        }

        for (descriptor_index = 0;
             descriptor_index < MemoryMapSize / DescriptorSize;
             ++descriptor_index) {
            const EFI_MEMORY_DESCRIPTOR* descriptor =
                (const EFI_MEMORY_DESCRIPTOR*)(bytes + descriptor_index * DescriptorSize);
            UINT64 descriptor_end;

            if (descriptor->NumberOfPages > (UINTN)~(UINTN)0 ||
                !WinOSAltFinalMapGetExtent(descriptor->PhysicalStart,
                    (UINTN)descriptor->NumberOfPages, &descriptor_end))
                return EFI_COMPROMISED_DATA;

            if (!WinOSAltFinalRangesOverlap(range->PhysicalBase, range_end,
                    descriptor->PhysicalStart, descriptor_end))
                continue;

            if (descriptor->PhysicalStart > range->PhysicalBase ||
                descriptor_end < range_end ||
                descriptor->Type != range->ExpectedType)
                return EFI_COMPROMISED_DATA;

            ++containing_count;
            if (containing_count > 1)
                return EFI_COMPROMISED_DATA;
        }

        if (containing_count != 1)
            return EFI_NOT_FOUND;
    }
    return EFI_SUCCESS;
}

EFI_STATUS EFIAPI WinOSAltValidateFinalMemoryMapReservations(
    const VOID* MemoryMap,
    UINTN MemoryMapSize,
    UINTN DescriptorSize,
    const WINOS_ALT_BOOTSTRAP_ARENA* Arena,
    const WINOS_ALT_EXTERNAL_TABLE_STORE_ALLOCATION* ExternalStore)
{
    UINT64 arena_end;
    UINT64 store_end;
    EFI_STATUS status;

    if (MemoryMap == NULL || Arena == NULL || ExternalStore == NULL ||
        MemoryMapSize == 0 ||
        DescriptorSize < sizeof(EFI_MEMORY_DESCRIPTOR) ||
        (DescriptorSize % sizeof(UINT64)) != 0 ||
        (((UINTN)MemoryMap) & (sizeof(UINT64) - 1)) != 0 ||
        MemoryMapSize % DescriptorSize != 0)
        return EFI_INVALID_PARAMETER;

    if (!WinOSAltFinalMapGetExtent(
            Arena->PhysicalBase, Arena->AllocationPages, &arena_end) ||
        Arena->Plan.TotalSize == 0 ||
        Arena->Plan.TotalPages != Arena->AllocationPages ||
        Arena->Plan.TotalSize !=
            (UINT64)Arena->AllocationPages * WINOS_ALT_FINAL_MAP_PAGE_SIZE ||
        !WinOSAltFinalMapGetExtent(
            ExternalStore->PhysicalBase,
            ExternalStore->AllocationPages, &store_end))
        return EFI_COMPROMISED_DATA;

    if (Arena->PhysicalBase < store_end &&
        ExternalStore->PhysicalBase < arena_end)
        return EFI_COMPROMISED_DATA;

    status = WinOSAltValidateBootstrapArenaMemoryMap(
        MemoryMap, MemoryMapSize, DescriptorSize, Arena);
    if (EFI_ERROR(status))
        return status;

    return WinOSAltValidateExternalTableStoreMemoryMap(
        MemoryMap, MemoryMapSize, DescriptorSize, Arena, ExternalStore);
}
