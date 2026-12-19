#ifndef WINOS_ALT_FRAMEBUFFER_MAP_H
#define WINOS_ALT_FRAMEBUFFER_MAP_H

#include <Uefi.h>
#include "GopSnapshot.h"

typedef struct WINOS_ALT_GCD_MMIO_SNAPSHOT {
    UINT64 Base;
    UINT64 Length;
    UINT64 Attributes;
    UINT64 Capabilities;
    UINT32 MemoryType;
    BOOLEAN Valid;
} WINOS_ALT_GCD_MMIO_SNAPSHOT;

typedef struct WINOS_ALT_PHYSICAL_RANGE {
    UINT64 Base;
    UINT64 Length;
} WINOS_ALT_PHYSICAL_RANGE;

/*
 * Prove the complete page-rounded GOP framebuffer extent is covered by one
 * or more EfiMemoryMappedIO descriptors and does not share pages with any
 * independently owned producer allocation.
 */
EFI_STATUS EFIAPI WinOSAltValidateFramebufferMemoryMapEx(
    const VOID* MemoryMap,
    UINTN MemoryMapSize,
    UINTN DescriptorSize,
    const WINOS_ALT_GOP_SNAPSHOT* Snapshot,
    const WINOS_ALT_PHYSICAL_RANGE* ForbiddenRanges,
    UINTN ForbiddenRangeCount,
    UINT64* UncoveredAddress);

EFI_STATUS EFIAPI WinOSAltValidateFramebufferMemoryMapWithGcdEx(
    const VOID* MemoryMap,
    UINTN MemoryMapSize,
    UINTN DescriptorSize,
    const WINOS_ALT_GOP_SNAPSHOT* Snapshot,
    const WINOS_ALT_GCD_MMIO_SNAPSHOT* GcdSnapshot,
    const WINOS_ALT_PHYSICAL_RANGE* ForbiddenRanges,
    UINTN ForbiddenRangeCount,
    UINT64* UncoveredAddress);

EFI_STATUS EFIAPI WinOSAltValidateFramebufferMemoryMap(
    const VOID* MemoryMap,
    UINTN MemoryMapSize,
    UINTN DescriptorSize,
    const WINOS_ALT_GOP_SNAPSHOT* Snapshot,
    const WINOS_ALT_PHYSICAL_RANGE* ForbiddenRanges,
    UINTN ForbiddenRangeCount);

#endif
