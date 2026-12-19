#ifndef WINOS_ALT_MEMORY_MAP_SIZING_H
#define WINOS_ALT_MEMORY_MAP_SIZING_H

#include <Uefi.h>

typedef struct {
    UINTN DescriptorCount;
    UINT64 HighestAddressExclusive;
    UINT64 BitmapLogicalSize;
} WINOS_ALT_MEMORY_MAP_SIZING;

/*
 * Validate a complete EFI memory-map snapshot and calculate the minimum
 * logical PMM bitmap size required to cover its highest physical extent.
 * The map is read-only; descriptor order is not assumed.
 */
EFI_STATUS EFIAPI WinOSAltCalculateMemoryMapSizing(
    const VOID* MemoryMap,
    UINTN MemoryMapSize,
    UINTN DescriptorSize,
    UINT64 PhysicalAddressLimitExclusive,
    WINOS_ALT_MEMORY_MAP_SIZING* Sizing);

#endif
