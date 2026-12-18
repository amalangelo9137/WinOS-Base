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

#endif
