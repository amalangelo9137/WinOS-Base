#ifndef WINOS_ALT_BOOT_METADATA_H
#define WINOS_ALT_BOOT_METADATA_H

#include <Uefi.h>

#include "../Boot/WinOSBootProtocol.h"

typedef struct WINOS_ALT_V3_METADATA_ALLOCATION {
    EFI_PHYSICAL_ADDRESS PhysicalBase;
    EFI_VIRTUAL_ADDRESS VirtualBase;
    UINT64 AllocationPages;
} WINOS_ALT_V3_METADATA_ALLOCATION;

/*
 * Validate the dedicated page-backed allocations used by protocol v3.
 * The logical memory-map byte count is MemoryMapCount * sizeof the v3
 * region entry. All three allocations must be identity-addressed, have
 * exactly the required page count, remain below the supplied physical and
 * lower-canonical limits, and be pairwise page-disjoint.
 *
 * This is a read-only layout proof; it does not populate or publish metadata.
 */
EFI_STATUS EFIAPI WinOSAltValidateV3MetadataLayout(
    const WINOS_ALT_V3_METADATA_ALLOCATION* BootInfo,
    const WINOS_ALT_V3_METADATA_ALLOCATION* MemoryMap,
    const WINOS_ALT_V3_METADATA_ALLOCATION* ArchitectureState,
    UINT64 MemoryMapCount,
    UINT64 PhysicalAddressLimitExclusive);

#endif
