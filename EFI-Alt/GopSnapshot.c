#include "GopSnapshot.h"

#define WINOS_ALT_GOP_PAGE_SIZE 4096ULL
#define WINOS_ALT_GOP_PAGE_MASK (WINOS_ALT_GOP_PAGE_SIZE - 1ULL)
#define WINOS_ALT_GOP_LOWER_CANONICAL_LIMIT 0x0000800000000000ULL

static EFI_GUID gWinOSAltGraphicsOutputProtocolGuid = {
    0x9042A9DE, 0x23DC, 0x4A38,
    { 0x96, 0xFB, 0x7A, 0xDE, 0xD0, 0x80, 0x51, 0x6A }
};

EFI_STATUS EFIAPI WinOSAltValidateGopSnapshot(
    WINOS_ALT_GOP_SNAPSHOT* Snapshot,
    UINT64 PhysicalAddressLimitExclusive)
{
    UINT64 pixel_count;
    UINT64 required_size;
    UINT64 mapping_size;

    if (Snapshot == NULL)
        return EFI_INVALID_PARAMETER;

    Snapshot->Valid = FALSE;
    Snapshot->MappingSize = 0;

    if (PhysicalAddressLimitExclusive < WINOS_ALT_GOP_PAGE_SIZE ||
        Snapshot->PhysicalBase == 0 ||
        (Snapshot->PhysicalBase & WINOS_ALT_GOP_PAGE_MASK) != 0 ||
        Snapshot->Size == 0 ||
        Snapshot->Width == 0 ||
        Snapshot->Height == 0 ||
        Snapshot->PixelsPerScanLine < Snapshot->Width)
        return EFI_COMPROMISED_DATA;

    switch (Snapshot->PixelFormat) {
    case PixelRedGreenBlueReserved8BitPerColor:
    case PixelBlueGreenRedReserved8BitPerColor:
        break;
    case PixelBitMask:
        if ((Snapshot->RedMask | Snapshot->GreenMask |
                Snapshot->BlueMask) == 0)
            return EFI_UNSUPPORTED;
        break;
    default:
        return EFI_UNSUPPORTED;
    }

    if ((UINT64)Snapshot->Height >
            (~0ULL / (UINT64)Snapshot->PixelsPerScanLine))
        return EFI_COMPROMISED_DATA;

    pixel_count = (UINT64)Snapshot->PixelsPerScanLine *
        (UINT64)Snapshot->Height;
    if (pixel_count > (~0ULL / sizeof(UINT32)))
        return EFI_COMPROMISED_DATA;

    required_size = pixel_count * sizeof(UINT32);
    if (required_size > Snapshot->Size ||
        Snapshot->Size > (~0ULL - WINOS_ALT_GOP_PAGE_MASK))
        return EFI_COMPROMISED_DATA;

    mapping_size = (Snapshot->Size + WINOS_ALT_GOP_PAGE_MASK) &
        ~WINOS_ALT_GOP_PAGE_MASK;

    if (Snapshot->PhysicalBase >= PhysicalAddressLimitExclusive ||
        mapping_size > PhysicalAddressLimitExclusive - Snapshot->PhysicalBase ||
        Snapshot->PhysicalBase >= WINOS_ALT_GOP_LOWER_CANONICAL_LIMIT ||
        mapping_size >
            WINOS_ALT_GOP_LOWER_CANONICAL_LIMIT - Snapshot->PhysicalBase)
        return EFI_UNSUPPORTED;

    Snapshot->MappingSize = mapping_size;
    Snapshot->Valid = TRUE;
    return EFI_SUCCESS;
}

EFI_STATUS EFIAPI WinOSAltCaptureGopSnapshot(
    EFI_BOOT_SERVICES* BootServices,
    UINT64 PhysicalAddressLimitExclusive,
    WINOS_ALT_GOP_SNAPSHOT* Snapshot)
{
    EFI_GRAPHICS_OUTPUT_PROTOCOL* gop = NULL;
    WINOS_ALT_GOP_SNAPSHOT candidate = { 0 };
    EFI_STATUS status;

    if (Snapshot == NULL || BootServices == NULL ||
        BootServices->LocateProtocol == NULL)
        return EFI_INVALID_PARAMETER;

    *Snapshot = candidate;

    status = BootServices->LocateProtocol(
        &gWinOSAltGraphicsOutputProtocolGuid,
        NULL,
        (VOID**)&gop);
    if (EFI_ERROR(status))
        return status;

    if (gop == NULL || gop->Mode == NULL || gop->Mode->Info == NULL)
        return EFI_COMPROMISED_DATA;

    candidate.PhysicalBase = gop->Mode->FrameBufferBase;
    candidate.Size = gop->Mode->FrameBufferSize;
    candidate.Width = gop->Mode->Info->HorizontalResolution;
    candidate.Height = gop->Mode->Info->VerticalResolution;
    candidate.PixelsPerScanLine = gop->Mode->Info->PixelsPerScanLine;
    candidate.PixelFormat = (UINT32)gop->Mode->Info->PixelFormat;
    candidate.RedMask = gop->Mode->Info->PixelInformation.RedMask;
    candidate.GreenMask = gop->Mode->Info->PixelInformation.GreenMask;
    candidate.BlueMask = gop->Mode->Info->PixelInformation.BlueMask;
    candidate.ReservedMask = gop->Mode->Info->PixelInformation.ReservedMask;

    status = WinOSAltValidateGopSnapshot(
        &candidate, PhysicalAddressLimitExclusive);
    if (EFI_ERROR(status))
        return status;

    *Snapshot = candidate;
    return EFI_SUCCESS;
}
