#include <Uefi.h>
#include <stdio.h>
#include <string.h>

#include "FramebufferMap.h"

static UINTN gFailures;

#define CHECK(Name, Expr) do { \
    if (Expr) printf("PASS: %s\n", Name); \
    else { printf("FAIL: %s\n", Name); ++gFailures; } \
} while (0)

static WINOS_ALT_GOP_SNAPSHOT ValidSnapshot(VOID)
{
    WINOS_ALT_GOP_SNAPSHOT snapshot;
    memset(&snapshot, 0, sizeof(snapshot));
    snapshot.PhysicalBase = 0x05000000ULL;
    snapshot.Size = 8192ULL;
    snapshot.MappingSize = 8192ULL;
    snapshot.Width = 64;
    snapshot.Height = 32;
    snapshot.PixelsPerScanLine = 64;
    snapshot.PixelFormat = PixelBlueGreenRedReserved8BitPerColor;
    snapshot.Valid = TRUE;
    return snapshot;
}

static VOID Descriptor(
    EFI_MEMORY_DESCRIPTOR* item, UINT32 type, UINT64 base, UINT64 pages)
{
    memset(item, 0, sizeof(*item));
    item->Type = type;
    item->PhysicalStart = base;
    item->NumberOfPages = pages;
}

int main(void)
{
    EFI_MEMORY_DESCRIPTOR map[4];
    WINOS_ALT_PHYSICAL_RANGE forbidden[2];
    WINOS_ALT_GOP_SNAPSHOT snapshot = ValidSnapshot();
    EFI_STATUS status;

    memset(map, 0, sizeof(map));
    memset(forbidden, 0, sizeof(forbidden));
    Descriptor(&map[0], EfiMemoryMappedIO, 0x05000000ULL, 2);
    status = WinOSAltValidateFramebufferMemoryMap(
        map, sizeof(EFI_MEMORY_DESCRIPTOR), sizeof(EFI_MEMORY_DESCRIPTOR),
        &snapshot, NULL, 0);
    CHECK("accepts one exact MMIO descriptor", status == EFI_SUCCESS);

    Descriptor(&map[0], EfiMemoryMappedIO, 0x04FFF000ULL, 3);
    status = WinOSAltValidateFramebufferMemoryMap(
        map, sizeof(EFI_MEMORY_DESCRIPTOR), sizeof(EFI_MEMORY_DESCRIPTOR),
        &snapshot, NULL, 0);
    CHECK("accepts an MMIO descriptor containing framebuffer extent", status == EFI_SUCCESS);

    Descriptor(&map[0], EfiMemoryMappedIO, 0x05000000ULL, 1);
    Descriptor(&map[1], EfiMemoryMappedIO, 0x05001000ULL, 1);
    status = WinOSAltValidateFramebufferMemoryMap(
        map, 2 * sizeof(EFI_MEMORY_DESCRIPTOR), sizeof(EFI_MEMORY_DESCRIPTOR),
        &snapshot, NULL, 0);
    CHECK("accepts adjacent MMIO descriptors covering complete extent", status == EFI_SUCCESS);

    Descriptor(&map[0], EfiMemoryMappedIO, 0x05000000ULL, 1);
    status = WinOSAltValidateFramebufferMemoryMap(
        map, sizeof(EFI_MEMORY_DESCRIPTOR), sizeof(EFI_MEMORY_DESCRIPTOR),
        &snapshot, NULL, 0);
    CHECK("rejects a framebuffer extent with an uncovered tail", status == EFI_NOT_FOUND);

    Descriptor(&map[0], EfiReservedMemoryType, 0x05000000ULL, 2);
    status = WinOSAltValidateFramebufferMemoryMap(
        map, sizeof(EFI_MEMORY_DESCRIPTOR), sizeof(EFI_MEMORY_DESCRIPTOR),
        &snapshot, NULL, 0);
    CHECK("rejects non-MMIO descriptor backing", status == EFI_UNSUPPORTED);

    Descriptor(&map[0], EfiMemoryMappedIO, 0x05000000ULL, 2);
    forbidden[0].Base = 0x06000000ULL;
    forbidden[0].Length = 4096;
    status = WinOSAltValidateFramebufferMemoryMap(
        map, sizeof(EFI_MEMORY_DESCRIPTOR), sizeof(EFI_MEMORY_DESCRIPTOR),
        &snapshot, forbidden, 1);
    CHECK("accepts disjoint producer allocation", status == EFI_SUCCESS);

    forbidden[0].Base = 0x05001000ULL;
    status = WinOSAltValidateFramebufferMemoryMap(
        map, sizeof(EFI_MEMORY_DESCRIPTOR), sizeof(EFI_MEMORY_DESCRIPTOR),
        &snapshot, forbidden, 1);
    CHECK("rejects page overlap with producer allocation", status == EFI_COMPROMISED_DATA);

    forbidden[0].Base = 0x05002000ULL;
    status = WinOSAltValidateFramebufferMemoryMap(
        map, sizeof(EFI_MEMORY_DESCRIPTOR), sizeof(EFI_MEMORY_DESCRIPTOR),
        &snapshot, forbidden, 1);
    CHECK("accepts adjacent non-overlapping allocation", status == EFI_SUCCESS);

    snapshot.MappingSize = 0;
    status = WinOSAltValidateFramebufferMemoryMap(
        map, sizeof(EFI_MEMORY_DESCRIPTOR), sizeof(EFI_MEMORY_DESCRIPTOR),
        &snapshot, NULL, 0);
    CHECK("rejects invalid snapshot extent", status == EFI_INVALID_PARAMETER);

    snapshot = ValidSnapshot();
    status = WinOSAltValidateFramebufferMemoryMap(
        map, sizeof(EFI_MEMORY_DESCRIPTOR) - 1, sizeof(EFI_MEMORY_DESCRIPTOR),
        &snapshot, NULL, 0);
    CHECK("rejects truncated EFI memory map", status == EFI_INVALID_PARAMETER);

    printf("FramebufferMapValidation: %s (%llu failures)\n",
        gFailures == 0 ? "PASS" : "FAIL",
        (unsigned long long)gFailures);
    return gFailures == 0 ? 0 : 1;
}
