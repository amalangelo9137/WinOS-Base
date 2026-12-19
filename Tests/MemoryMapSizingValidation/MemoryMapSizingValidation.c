#include <Uefi.h>
#include <stdio.h>
#include <string.h>

#include "../../EFI-Alt/MemoryMapSizing.h"

static unsigned gFailures;

#define CHECK(name, expression) do { \
    if (!(expression)) { \
        ++gFailures; \
        printf("FAIL: %s\\n", name); \
    } else { \
        printf("PASS: %s\\n", name); \
    } \
} while (0)

static EFI_MEMORY_DESCRIPTOR gMap[4];

static void ResetMap(void)
{
    memset(gMap, 0, sizeof(gMap));
}

int main(void)
{
    WINOS_ALT_MEMORY_MAP_SIZING sizing;
    EFI_STATUS status;
    const UINT64 limit = 0x1000000ULL;

    ResetMap();
    gMap[0].Type = EfiConventionalMemory;
    gMap[0].PhysicalStart = 0x1000;
    gMap[0].NumberOfPages = 0x100;
    gMap[1].Type = EfiLoaderData;
    gMap[1].PhysicalStart = 0x200000;
    gMap[1].NumberOfPages = 0x300;
    gMap[2].Type = EfiMemoryMappedIO;
    gMap[2].PhysicalStart = 0x800000;
    gMap[2].NumberOfPages = 0x20;
    status = WinOSAltCalculateMemoryMapSizing(
        gMap, 3 * sizeof(gMap[0]), sizeof(gMap[0]), limit, &sizing);
    CHECK("valid unsorted map accepted", status == EFI_SUCCESS);
    CHECK("descriptor count retained", sizing.DescriptorCount == 3);
    CHECK("highest physical extent calculated",
        sizing.HighestAddressExclusive == 0x820000ULL);
    CHECK("bitmap logical size calculated",
        sizing.BitmapLogicalSize == (0x820000ULL / 4096ULL) / 8ULL);

    ResetMap();
    gMap[0].PhysicalStart = 0x1000;
    gMap[0].NumberOfPages = 0x20;
    gMap[1].PhysicalStart = 0x20000;
    gMap[1].NumberOfPages = 0x20;
    gMap[2].PhysicalStart = 0x30000;
    gMap[2].NumberOfPages = 0x10;
    CHECK("overlapping descriptors rejected",
        WinOSAltCalculateMemoryMapSizing(
            gMap, 3 * sizeof(gMap[0]), sizeof(gMap[0]), limit, &sizing)
            == EFI_COMPROMISED_DATA);

    ResetMap();
    gMap[0].PhysicalStart = 0x1001;
    gMap[0].NumberOfPages = 1;
    CHECK("unaligned descriptor rejected",
        WinOSAltCalculateMemoryMapSizing(
            gMap, sizeof(gMap[0]), sizeof(gMap[0]), limit, &sizing)
            == EFI_COMPROMISED_DATA);

    ResetMap();
    gMap[0].PhysicalStart = limit - 4096;
    gMap[0].NumberOfPages = 2;
    CHECK("physical-limit overrun rejected",
        WinOSAltCalculateMemoryMapSizing(
            gMap, sizeof(gMap[0]), sizeof(gMap[0]), limit, &sizing)
            == EFI_COMPROMISED_DATA);

    ResetMap();
    gMap[0].PhysicalStart = 0x1000;
    gMap[0].NumberOfPages = 1;
    CHECK("invalid descriptor stride rejected",
        WinOSAltCalculateMemoryMapSizing(
            gMap, sizeof(gMap[0]), sizeof(gMap[0]) - 1, limit, &sizing)
            == EFI_INVALID_PARAMETER);

    CHECK("non-integral map extent rejected",
        WinOSAltCalculateMemoryMapSizing(
            gMap, sizeof(gMap[0]) - 1, sizeof(gMap[0]), limit, &sizing)
            == EFI_INVALID_PARAMETER);

    ResetMap();
    gMap[0].PhysicalStart = 0x1000;
    gMap[0].NumberOfPages = 0;
    CHECK("zero-page descriptor rejected",
        WinOSAltCalculateMemoryMapSizing(
            gMap, sizeof(gMap[0]), sizeof(gMap[0]), limit, &sizing)
            == EFI_COMPROMISED_DATA);

    CHECK("null output rejected",
        WinOSAltCalculateMemoryMapSizing(
            gMap, sizeof(gMap[0]), sizeof(gMap[0]), limit, NULL)
            == EFI_INVALID_PARAMETER);

    printf("MemoryMapSizingValidation: %s (%u failures)\\n",
        gFailures == 0 ? "PASS" : "FAIL", gFailures);
    return gFailures == 0 ? 0 : 1;
}
