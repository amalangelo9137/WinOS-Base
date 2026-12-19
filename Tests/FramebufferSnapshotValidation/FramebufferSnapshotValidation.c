#include <Uefi.h>
#include <stdio.h>
#include <string.h>

#include "GopSnapshot.h"

static UINTN gFailures;

#define CHECK(Name, Expr) do { \
    if (Expr) printf("PASS: %s\\n", Name); \
    else { printf("FAIL: %s\\n", Name); ++gFailures; } \
} while (0)

static WINOS_ALT_GOP_SNAPSHOT ValidSnapshot(VOID)
{
    WINOS_ALT_GOP_SNAPSHOT snapshot;
    memset(&snapshot, 0, sizeof(snapshot));
    snapshot.PhysicalBase = 0xE0000000ULL;
    snapshot.Size = 1920ULL * 1080ULL * 4ULL;
    snapshot.Width = 1920;
    snapshot.Height = 1080;
    snapshot.PixelsPerScanLine = 1920;
    snapshot.PixelFormat = PixelBlueGreenRedReserved8BitPerColor;
    return snapshot;
}

int main(void)
{
    WINOS_ALT_GOP_SNAPSHOT snapshot;
    EFI_STATUS status;

    snapshot = ValidSnapshot();
    status = WinOSAltValidateGopSnapshot(&snapshot, 1ULL << 36);
    CHECK("accepts a valid BGR framebuffer snapshot",
        status == EFI_SUCCESS && snapshot.Valid);
    CHECK("rounds framebuffer mapping extent to complete pages",
        snapshot.MappingSize != 0 &&
        (snapshot.MappingSize & 4095ULL) == 0 &&
        snapshot.MappingSize >= snapshot.Size);

    snapshot = ValidSnapshot();
    snapshot.PixelFormat = PixelRedGreenBlueReserved8BitPerColor;
    status = WinOSAltValidateGopSnapshot(&snapshot, 1ULL << 36);
    CHECK("accepts RGB-reserved-8 pixel format", status == EFI_SUCCESS);

    snapshot = ValidSnapshot();
    snapshot.PixelFormat = PixelBitMask;
    snapshot.RedMask = 0x00FF0000U;
    snapshot.GreenMask = 0x0000FF00U;
    snapshot.BlueMask = 0x000000FFU;
    status = WinOSAltValidateGopSnapshot(&snapshot, 1ULL << 36);
    CHECK("accepts supported nonempty bit-mask format", status == EFI_SUCCESS);

    snapshot = ValidSnapshot();
    snapshot.PixelFormat = PixelBitMask;
    status = WinOSAltValidateGopSnapshot(&snapshot, 1ULL << 36);
    CHECK("rejects empty bit-mask format", status == EFI_UNSUPPORTED);

    snapshot = ValidSnapshot();
    snapshot.PixelFormat = PixelBltOnly;
    status = WinOSAltValidateGopSnapshot(&snapshot, 1ULL << 36);
    CHECK("rejects BLT-only framebuffer mode", status == EFI_UNSUPPORTED);

    snapshot = ValidSnapshot();
    snapshot.PhysicalBase = 0;
    status = WinOSAltValidateGopSnapshot(&snapshot, 1ULL << 36);
    CHECK("rejects a zero framebuffer base", status == EFI_COMPROMISED_DATA);

    snapshot = ValidSnapshot();
    snapshot.PhysicalBase += 1;
    status = WinOSAltValidateGopSnapshot(&snapshot, 1ULL << 36);
    CHECK("rejects an unaligned framebuffer base", status == EFI_COMPROMISED_DATA);

    snapshot = ValidSnapshot();
    snapshot.Width = 0;
    status = WinOSAltValidateGopSnapshot(&snapshot, 1ULL << 36);
    CHECK("rejects zero width", status == EFI_COMPROMISED_DATA);

    snapshot = ValidSnapshot();
    snapshot.PixelsPerScanLine = snapshot.Width - 1;
    status = WinOSAltValidateGopSnapshot(&snapshot, 1ULL << 36);
    CHECK("rejects stride smaller than width", status == EFI_COMPROMISED_DATA);

    snapshot = ValidSnapshot();
    snapshot.Size = 1;
    status = WinOSAltValidateGopSnapshot(&snapshot, 1ULL << 36);
    CHECK("rejects framebuffer span smaller than pixel storage", status == EFI_COMPROMISED_DATA);

    snapshot = ValidSnapshot();
    snapshot.PhysicalBase = (1ULL << 36) - 4096ULL;
    status = WinOSAltValidateGopSnapshot(&snapshot, 1ULL << 36);
    CHECK("rejects framebuffer extent beyond physical-address limit", status == EFI_UNSUPPORTED);

    snapshot = ValidSnapshot();
    snapshot.PhysicalBase = 0x0000800000000000ULL - 4096ULL;
    status = WinOSAltValidateGopSnapshot(&snapshot, 1ULL << 52);
    CHECK("rejects framebuffer extent beyond lower canonical identity range", status == EFI_UNSUPPORTED);

    snapshot = ValidSnapshot();
    snapshot.Size = ~0ULL;
    status = WinOSAltValidateGopSnapshot(&snapshot, 1ULL << 52);
    CHECK("rejects framebuffer size rounding overflow", status == EFI_COMPROMISED_DATA);

    snapshot = ValidSnapshot();
    snapshot.Height = 0xFFFFFFFFU;
    snapshot.PixelsPerScanLine = 0xFFFFFFFFU;
    status = WinOSAltValidateGopSnapshot(&snapshot, 1ULL << 52);
    CHECK("rejects pixel-storage multiplication overflow", status == EFI_COMPROMISED_DATA);

    printf("FramebufferSnapshotValidation: %s (%llu failures)\\n",
        gFailures == 0 ? "PASS" : "FAIL",
        (unsigned long long)gFailures);
    return gFailures == 0 ? 0 : 1;
}
