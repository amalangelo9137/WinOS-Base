#ifndef WINOS_ALT_GOP_SNAPSHOT_H
#define WINOS_ALT_GOP_SNAPSHOT_H

#include <Uefi.h>
#include <Protocol/GraphicsOutput.h>

typedef struct WINOS_ALT_GOP_SNAPSHOT {
    EFI_PHYSICAL_ADDRESS PhysicalBase;
    UINT64 Size;
    UINT64 MappingSize;
    UINT32 Width;
    UINT32 Height;
    UINT32 PixelsPerScanLine;
    UINT32 PixelFormat;
    UINT32 RedMask;
    UINT32 GreenMask;
    UINT32 BlueMask;
    UINT32 ReservedMask;
    BOOLEAN Valid;
} WINOS_ALT_GOP_SNAPSHOT;

/*
 * Validate a copied GOP mode snapshot without retaining a firmware protocol
 * pointer. MappingSize is the page-rounded physical extent needed by the
 * producer's later identity-mapping stage.
 */
EFI_STATUS EFIAPI WinOSAltValidateGopSnapshot(
    WINOS_ALT_GOP_SNAPSHOT* Snapshot,
    UINT64 PhysicalAddressLimitExclusive);

/* Locate the current GOP and copy its mode data before ExitBootServices. */
EFI_STATUS EFIAPI WinOSAltCaptureGopSnapshot(
    EFI_BOOT_SERVICES* BootServices,
    UINT64 PhysicalAddressLimitExclusive,
    WINOS_ALT_GOP_SNAPSHOT* Snapshot);

#endif
