#ifndef WINOS_ALT_BOOTSTRAP_ARENA_UEFI_H
#define WINOS_ALT_BOOTSTRAP_ARENA_UEFI_H

#include <Uefi.h>

#include "BootstrapArena.h"

typedef struct WINOS_ALT_BOOTSTRAP_ARENA {
    EFI_PHYSICAL_ADDRESS PhysicalBase;
    UINTN AllocationPages;
    WINOS_ALT_BOOTSTRAP_ARENA_PLAN Plan;
} WINOS_ALT_BOOTSTRAP_ARENA;

/*
 * Allocate and zero the complete planned arena as one contiguous
 * EfiLoaderData extent. The exclusive physical limit must be derived from
 * the validated CPU snapshot and is additionally capped at the lower
 * canonical boundary required for identity mapping.
 *
 * This does not prove final EFI-map reservation or choose the producer root.
 */
EFI_STATUS EFIAPI WinOSAltAllocateBootstrapArena(
    EFI_BOOT_SERVICES* BootServices,
    UINT64 PhysicalAddressLimitExclusive,
    const WINOS_ALT_BOOTSTRAP_ARENA_PLAN* Plan,
    WINOS_ALT_BOOTSTRAP_ARENA* Arena);

/*
 * Validate the exact successful GetMemoryMap snapshot before the first
 * ExitBootServices attempt. The complete arena must be contained by exactly
 * one EfiLoaderData descriptor; partial, split, duplicate, or overlapping
 * coverage is rejected. DescriptorSize may exceed the current UEFI struct.
 */
EFI_STATUS EFIAPI WinOSAltValidateBootstrapArenaMemoryMap(
    const VOID* MemoryMap,
    UINTN MemoryMapSize,
    UINTN DescriptorSize,
    const WINOS_ALT_BOOTSTRAP_ARENA* Arena);

/* Release only before the first ExitBootServices attempt. */
EFI_STATUS EFIAPI WinOSAltReleaseBootstrapArena(
    EFI_BOOT_SERVICES* BootServices,
    WINOS_ALT_BOOTSTRAP_ARENA* Arena);

#endif
