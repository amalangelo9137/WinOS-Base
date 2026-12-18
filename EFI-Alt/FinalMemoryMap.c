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
