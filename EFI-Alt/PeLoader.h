#ifndef WINOS_ALT_PE_LOADER_H
#define WINOS_ALT_PE_LOADER_H

#include <Uefi.h>

#include "PeImage.h"

typedef struct WINOS_ALT_PE_LOADED_IMAGE {
    EFI_PHYSICAL_ADDRESS AllocationBase;
    UINTN AllocationPages;
    UINT64 AllocationSize;
    UINT64 ImageSize;
    UINT64 EntryPoint;
    UINT64 PreferredImageBase;
} WINOS_ALT_PE_LOADED_IMAGE;

/*
 * Inspects, allocates, maps the file image into its in-memory PE layout,
 * zero-fills all uninitialized image bytes, and applies validated DIR64
 * relocations when the preferred base is unavailable.
 *
 * The returned allocation is EfiLoaderData and remains owned by the caller.
 * The caller must retain it through handoff and must not release it after
 * ExitBootServices.
 */
EFI_STATUS EFIAPI WinOSAltPeLoadImage(
    EFI_BOOT_SERVICES* BootServices,
    const UINT8* FileBytes,
    UINTN FileSize,
    UINT8 PhysicalAddressBits,
    WINOS_ALT_PE_LOADED_IMAGE* LoadedImage);

/* Releases a successfully loaded image before ExitBootServices if needed. */
EFI_STATUS EFIAPI WinOSAltPeReleaseImage(
    EFI_BOOT_SERVICES* BootServices,
    WINOS_ALT_PE_LOADED_IMAGE* LoadedImage);

#endif
