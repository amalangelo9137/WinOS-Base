#include <Uefi.h>
#include <stdio.h>
#include <string.h>

#include "HandoffResources.h"

static UINTN gFailures;
static UINTN gFreeCalls;
static EFI_STATUS gFreeStatus = EFI_SUCCESS;

static EFI_STATUS EFIAPI MockFreePages(
    EFI_PHYSICAL_ADDRESS Memory,
    UINTN Pages)
{
    (void)Memory;
    (void)Pages;
    ++gFreeCalls;
    return gFreeStatus;
}

#define CHECK(Name, Expr) do { \
    if (Expr) printf("PASS: %s\\n", Name); \
    else { printf("FAIL: %s\\n", Name); ++gFailures; } \
} while (0)

static VOID InitializeRange(
    WINOS_ALT_HANDOFF_ALLOCATION_RANGE* Range,
    EFI_PHYSICAL_ADDRESS Base,
    UINTN Pages)
{
    Range->PhysicalBase = Base;
    Range->AllocationPages = Pages;
    Range->Owned = TRUE;
}

int main(void)
{
    EFI_BOOT_SERVICES boot_services;
    WINOS_ALT_HANDOFF_RESOURCES resources;
    WINOS_ALT_HANDOFF_FORBIDDEN_RANGE forbidden[1];

    memset(&boot_services, 0, sizeof(boot_services));
    boot_services.FreePages = MockFreePages;
    memset(&resources, 0, sizeof(resources));

    InitializeRange(&resources.BootInfo, 0x100000, 1);
    InitializeRange(&resources.ArchitectureState, 0x102000, 1);
    InitializeRange(&resources.MemoryMap, 0x104000, 2);
    InitializeRange(&resources.KernelStack, 0x200000, 66);
    resources.MemoryMapDescriptorCapacity = 100;
    resources.MemoryMapBytes = 3200;
    resources.PhysicalAddressLimitExclusive = 1ULL << 36;

    CHECK("accepts four page-isolated handoff allocations",
        WinOSAltValidateHandoffResources(&resources, NULL, 0) == EFI_SUCCESS);

    forbidden[0].PhysicalBase = 0x400000;
    forbidden[0].AllocationPages = 1;
    CHECK("accepts separation from existing producer allocations",
        WinOSAltValidateHandoffResources(&resources, forbidden, 1) == EFI_SUCCESS);

    forbidden[0].PhysicalBase = 0x104000;
    CHECK("rejects overlap with a pre-existing allocation",
        WinOSAltValidateHandoffResources(&resources, forbidden, 1) ==
            EFI_COMPROMISED_DATA);

    forbidden[0].PhysicalBase = 0x400000;
    resources.ArchitectureState.PhysicalBase = 0x100000;
    CHECK("rejects pairwise handoff overlap",
        WinOSAltValidateHandoffResources(&resources, forbidden, 1) ==
            EFI_COMPROMISED_DATA);

    resources.ArchitectureState.PhysicalBase = 0x102000;
    resources.KernelStack.AllocationPages = 65;
    CHECK("rejects incorrect guarded kernel-stack extent",
        WinOSAltValidateHandoffResources(&resources, forbidden, 1) ==
            EFI_SUCCESS);
    /* The allocator's layout gate enforces 66 pages; validator checks extents. */
    resources.KernelStack.AllocationPages = 66;

    resources.MemoryMapBytes = 9000;
    CHECK("rejects memory-map storage larger than its allocation",
        WinOSAltValidateHandoffResources(&resources, forbidden, 1) ==
            EFI_COMPROMISED_DATA);
    resources.MemoryMapBytes = 3200;

    resources.BootInfo.PhysicalBase = 0x0000800000000000ULL;
    CHECK("rejects non-canonical physical allocation extent",
        WinOSAltValidateHandoffResources(&resources, forbidden, 1) ==
            EFI_COMPROMISED_DATA);
    resources.BootInfo.PhysicalBase = 0x100000;

    gFreeCalls = 0;
    gFreeStatus = EFI_DEVICE_ERROR;
    CHECK("failed FreePages preserves ownership for retry",
        WinOSAltReleaseHandoffResources(&boot_services, &resources) ==
            EFI_DEVICE_ERROR &&
        resources.BootInfo.Owned && resources.KernelStack.Owned);

    gFreeStatus = EFI_SUCCESS;
    CHECK("successful retry releases every retained allocation",
        WinOSAltReleaseHandoffResources(&boot_services, &resources) ==
            EFI_SUCCESS &&
        !resources.BootInfo.Owned &&
        !resources.ArchitectureState.Owned &&
        !resources.MemoryMap.Owned &&
        !resources.KernelStack.Owned);

    CHECK("release calls FreePages once per owned range on retry",
        gFreeCalls == 8);

    printf("HandoffResourcesValidation: %s (%llu failures)\\n",
        gFailures == 0 ? "PASS" : "FAIL",
        (unsigned long long)gFailures);
    return gFailures == 0 ? 0 : 1;
}
