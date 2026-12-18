#ifndef WINOS_ALT_MAP_BUFFER_UEFI_H
#define WINOS_ALT_MAP_BUFFER_UEFI_H

#include <Uefi.h>

#include "MapBufferPreparation.h"

/*
 * UEFI ownership wrapper for the stable GetMemoryMap buffer. Active is the
 * buffer exposed to the caller. PendingCleanup records a replacement whose
 * rollback FreePages failed; growth is blocked until that allocation is
 * explicitly released. This preserves ownership of every outstanding page.
 */
typedef struct {
    WINOS_ALT_MAP_BUFFER Active;
    EFI_PHYSICAL_ADDRESS PendingCleanupBase;
    UINTN PendingCleanupPages;
    BOOLEAN PendingCleanupOwned;
    UINT64 PhysicalAddressLimitExclusive;
} WINOS_ALT_MAP_BUFFER_ALLOCATION;

VOID EFIAPI WinOSAltMapBufferAllocationInitialize(
    WINOS_ALT_MAP_BUFFER_ALLOCATION* Allocation);

EFI_STATUS EFIAPI WinOSAltAllocateMapBuffer(
    EFI_BOOT_SERVICES* BootServices,
    UINT64 PhysicalAddressLimitExclusive,
    const WINOS_ALT_MAP_BUFFER_PLAN* Plan,
    WINOS_ALT_MAP_BUFFER_ALLOCATION* Allocation);

/*
 * Transactional pre-latch growth. The old buffer remains active unless the
 * replacement is fully allocated/adopted and the old allocation is freed.
 * If old-buffer release fails, replacement rollback is attempted. A failed
 * rollback is retained in PendingCleanup and blocks further growth.
 */
EFI_STATUS EFIAPI WinOSAltGrowMapBuffer(
    EFI_BOOT_SERVICES* BootServices,
    const WINOS_ALT_MAP_BUFFER_PLAN* Plan,
    WINOS_ALT_MAP_BUFFER_ALLOCATION* Allocation);

EFI_STATUS EFIAPI WinOSAltValidateOwnedMapBufferResult(
    const WINOS_ALT_MAP_BUFFER_ALLOCATION* Allocation,
    UINTN ReturnedBytes,
    UINTN DescriptorSize);

BOOLEAN EFIAPI WinOSAltMapBufferAllocationMarkExitAttempted(
    WINOS_ALT_MAP_BUFFER_ALLOCATION* Allocation);

EFI_STATUS EFIAPI WinOSAltReleaseMapBufferAllocation(
    EFI_BOOT_SERVICES* BootServices,
    WINOS_ALT_MAP_BUFFER_ALLOCATION* Allocation);

#endif
