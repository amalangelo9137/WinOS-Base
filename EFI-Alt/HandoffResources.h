#ifndef WINOS_ALT_HANDOFF_RESOURCES_H
#define WINOS_ALT_HANDOFF_RESOURCES_H

#include <Uefi.h>
#include "HandoffLayout.h"

typedef struct WINOS_ALT_HANDOFF_ALLOCATION_RANGE {
    EFI_PHYSICAL_ADDRESS PhysicalBase;
    UINTN AllocationPages;
    BOOLEAN Owned;
} WINOS_ALT_HANDOFF_ALLOCATION_RANGE;

typedef struct WINOS_ALT_HANDOFF_FORBIDDEN_RANGE {
    EFI_PHYSICAL_ADDRESS PhysicalBase;
    UINTN AllocationPages;
} WINOS_ALT_HANDOFF_FORBIDDEN_RANGE;

typedef struct WINOS_ALT_HANDOFF_RESOURCES {
    WINOS_ALT_HANDOFF_ALLOCATION_RANGE BootInfo;
    WINOS_ALT_HANDOFF_ALLOCATION_RANGE ArchitectureState;
    WINOS_ALT_HANDOFF_ALLOCATION_RANGE MemoryMap;
    WINOS_ALT_HANDOFF_ALLOCATION_RANGE KernelStack;
    UINTN MemoryMapDescriptorCapacity;
    UINTN MemoryMapBytes;
    UINT64 PhysicalAddressLimitExclusive;
} WINOS_ALT_HANDOFF_RESOURCES;

/*
 * Allocates four page-isolated EfiLoaderData ranges: boot info, x64 state,
 * final WINOS_MEMORY_REGION storage, and a 64-page kernel stack with one
 * reserved guard page at each end. Existing producer allocations are supplied
 * as forbidden ranges. Every successful allocation remains owned until
 * explicitly released; failed rollback preserves exact ownership metadata.
 */
EFI_STATUS EFIAPI WinOSAltAllocateHandoffResources(
    EFI_BOOT_SERVICES* BootServices,
    UINT64 PhysicalAddressLimitExclusive,
    const WINOS_ALT_HANDOFF_LAYOUT* Layout,
    const WINOS_ALT_HANDOFF_FORBIDDEN_RANGE* ForbiddenRanges,
    UINTN ForbiddenRangeCount,
    WINOS_ALT_HANDOFF_RESOURCES* Resources);

/* Validates scalar extents, pairwise disjointness, and forbidden-range separation. */
EFI_STATUS EFIAPI WinOSAltValidateHandoffResources(
    const WINOS_ALT_HANDOFF_RESOURCES* Resources,
    const WINOS_ALT_HANDOFF_FORBIDDEN_RANGE* ForbiddenRanges,
    UINTN ForbiddenRangeCount);

/* Release is pre-EBS only. Ownership is cleared only after FreePages succeeds. */
EFI_STATUS EFIAPI WinOSAltReleaseHandoffResources(
    EFI_BOOT_SERVICES* BootServices,
    WINOS_ALT_HANDOFF_RESOURCES* Resources);

#endif
