#ifndef WINOS_ALT_FINAL_MEMORY_MAP_H
#define WINOS_ALT_FINAL_MEMORY_MAP_H

#include <Uefi.h>

#include "ExternalTableStoreUefi.h"

/* Read-only proof that both allocations are reserved in one exact map snapshot. */
EFI_STATUS EFIAPI WinOSAltValidateFinalMemoryMapReservations(
    const VOID* MemoryMap,
    UINTN MemoryMapSize,
    UINTN DescriptorSize,
    const WINOS_ALT_BOOTSTRAP_ARENA* Arena,
    const WINOS_ALT_EXTERNAL_TABLE_STORE_ALLOCATION* ExternalStore);

/* Additional producer-owned ranges that must survive handoff. */
typedef struct WINOS_ALT_FINAL_OWNED_RANGE {
    EFI_PHYSICAL_ADDRESS PhysicalBase;
    UINTN AllocationPages;
    EFI_MEMORY_TYPE ExpectedType;
} WINOS_ALT_FINAL_OWNED_RANGE;

EFI_STATUS EFIAPI WinOSAltValidateFinalMemoryMapOwnedRanges(
    const VOID* MemoryMap, UINTN MemoryMapSize, UINTN DescriptorSize,
    const WINOS_ALT_FINAL_OWNED_RANGE* Ranges, UINTN RangeCount,
    const WINOS_ALT_BOOTSTRAP_ARENA* Arena,
    const WINOS_ALT_EXTERNAL_TABLE_STORE_ALLOCATION* ExternalStore);

#endif
