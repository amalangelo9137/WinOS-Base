#include "BootMetadata.h"

#define WINOS_ALT_METADATA_PAGE_SIZE 4096ULL
#define WINOS_ALT_METADATA_PAGE_MASK (WINOS_ALT_METADATA_PAGE_SIZE - 1ULL)
#define WINOS_ALT_METADATA_LOWER_CANONICAL_LIMIT 0x0000800000000000ULL

typedef struct WINOS_ALT_METADATA_EXTENT {
    UINT64 Start;
    UINT64 End;
} WINOS_ALT_METADATA_EXTENT;

static BOOLEAN WinOSAltGetMetadataExtent(
    const WINOS_ALT_V3_METADATA_ALLOCATION* Allocation,
    UINT64 LogicalSize,
    UINT64 PhysicalLimit,
    WINOS_ALT_METADATA_EXTENT* Extent)
{
    UINT64 required_pages;
    UINT64 allocation_size;
    UINT64 end;

    if (Allocation == NULL || Extent == NULL || LogicalSize == 0 ||
        Allocation->AllocationPages == 0 ||
        (Allocation->PhysicalBase & WINOS_ALT_METADATA_PAGE_MASK) != 0 ||
        Allocation->VirtualBase != Allocation->PhysicalBase ||
        LogicalSize > (~0ULL - WINOS_ALT_METADATA_PAGE_MASK))
        return FALSE;

    required_pages =
        (LogicalSize + WINOS_ALT_METADATA_PAGE_MASK) /
        WINOS_ALT_METADATA_PAGE_SIZE;
    if (Allocation->AllocationPages != required_pages ||
        required_pages > (~0ULL / WINOS_ALT_METADATA_PAGE_SIZE))
        return FALSE;

    allocation_size =
        Allocation->AllocationPages * WINOS_ALT_METADATA_PAGE_SIZE;
    if (allocation_size > (~0ULL - Allocation->PhysicalBase))
        return FALSE;

    end = Allocation->PhysicalBase + allocation_size;
    if (end > PhysicalLimit ||
        end > WINOS_ALT_METADATA_LOWER_CANONICAL_LIMIT)
        return FALSE;

    Extent->Start = Allocation->PhysicalBase;
    Extent->End = end;
    return TRUE;
}

EFI_STATUS EFIAPI WinOSAltValidateV3MetadataLayout(
    const WINOS_ALT_V3_METADATA_ALLOCATION* BootInfo,
    const WINOS_ALT_V3_METADATA_ALLOCATION* MemoryMap,
    const WINOS_ALT_V3_METADATA_ALLOCATION* ArchitectureState,
    UINT64 MemoryMapCount,
    UINT64 PhysicalAddressLimitExclusive)
{
    WINOS_ALT_METADATA_EXTENT boot_extent;
    WINOS_ALT_METADATA_EXTENT map_extent;
    WINOS_ALT_METADATA_EXTENT arch_extent;
    UINT64 map_size;

    if (BootInfo == NULL || MemoryMap == NULL ||
        ArchitectureState == NULL || MemoryMapCount == 0 ||
        PhysicalAddressLimitExclusive == 0)
        return EFI_INVALID_PARAMETER;

    if (MemoryMapCount >
        (~0ULL / sizeof(WINOS_MEMORY_REGION)))
        return EFI_COMPROMISED_DATA;

    map_size = MemoryMapCount * sizeof(WINOS_MEMORY_REGION);

    if (!WinOSAltGetMetadataExtent(
            BootInfo, sizeof(WINOS_BOOT_INFO),
            PhysicalAddressLimitExclusive, &boot_extent) ||
        !WinOSAltGetMetadataExtent(
            MemoryMap, map_size,
            PhysicalAddressLimitExclusive, &map_extent) ||
        !WinOSAltGetMetadataExtent(
            ArchitectureState, sizeof(WINOS_BOOT_X86_64_STATE),
            PhysicalAddressLimitExclusive, &arch_extent))
        return EFI_COMPROMISED_DATA;

    if ((boot_extent.Start < map_extent.End &&
         map_extent.Start < boot_extent.End) ||
        (boot_extent.Start < arch_extent.End &&
         arch_extent.Start < boot_extent.End) ||
        (map_extent.Start < arch_extent.End &&
         arch_extent.Start < map_extent.End))
        return EFI_COMPROMISED_DATA;

    return EFI_SUCCESS;
}
