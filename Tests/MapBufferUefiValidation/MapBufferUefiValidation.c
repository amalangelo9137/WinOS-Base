#include <Uefi.h>
#include <stdio.h>
#include <string.h>

#include "MapBufferUefi.h"

#define TEST_LIMIT 0x0000800000000000ULL
#define PAGE_SIZE 4096ULL

__declspec(align(4096)) static UINT8 gPages[6][2 * PAGE_SIZE];
static EFI_PHYSICAL_ADDRESS gAddresses[6];
static UINTN gNextAllocation;
static UINTN gAllocateCalls;
static UINTN gFreeCalls;
static EFI_ALLOCATE_TYPE gAllocateType;
static EFI_MEMORY_TYPE gMemoryType;
static UINTN gRequestedPages;
static EFI_PHYSICAL_ADDRESS gRequestedCeiling;
static EFI_STATUS gAllocateStatus;
static EFI_STATUS gFreeStatus[8];
static BOOLEAN gReturnMisaligned;

static UINTN gFailures;
#define CHECK(Name, Expr) do { \
    if (Expr) printf("PASS: %s\n", Name); \
    else { printf("FAIL: %s\n", Name); ++gFailures; } \
} while (0)

static EFI_STATUS EFIAPI MockAllocatePages(
    EFI_ALLOCATE_TYPE Type, EFI_MEMORY_TYPE MemoryType,
    UINTN Pages, EFI_PHYSICAL_ADDRESS* Memory)
{
    UINTN slot = gNextAllocation++;
    ++gAllocateCalls;
    gAllocateType = Type;
    gMemoryType = MemoryType;
    gRequestedPages = Pages;
    gRequestedCeiling = *Memory;
    if (EFI_ERROR(gAllocateStatus))
        return gAllocateStatus;
    if (slot >= 6 || Pages > 2)
        return EFI_OUT_OF_RESOURCES;
    *Memory = gAddresses[slot] + (gReturnMisaligned ? 1ULL : 0ULL);
    return EFI_SUCCESS;
}

static EFI_STATUS EFIAPI MockFreePages(
    EFI_PHYSICAL_ADDRESS Memory, UINTN Pages)
{
    UINTN call = gFreeCalls++;
    (void)Memory;
    (void)Pages;
    return gFreeStatus[call < 8 ? call : 7];
}

static VOID ResetMocks(void)
{
    UINTN i;
    memset(gPages, 0xA5, sizeof(gPages));
    for (i = 0; i < 6; ++i)
        gAddresses[i] = (EFI_PHYSICAL_ADDRESS)(UINTN)gPages[i];
    gNextAllocation = 0;
    gAllocateCalls = 0;
    gFreeCalls = 0;
    gAllocateType = AllocateAnyPages;
    gMemoryType = EfiReservedMemoryType;
    gRequestedPages = 0;
    gRequestedCeiling = 0;
    gAllocateStatus = EFI_SUCCESS;
    memset(gFreeStatus, 0, sizeof(gFreeStatus));
    gReturnMisaligned = FALSE;
}

static BOOLEAN AllZero(const UINT8* Bytes, UINTN Length)
{
    UINTN i;
    for (i = 0; i < Length; ++i)
        if (Bytes[i] != 0)
            return FALSE;
    return TRUE;
}

int main(void)
{
    EFI_BOOT_SERVICES services;
    WINOS_ALT_MAP_BUFFER_PLAN smallPlan, largePlan;
    WINOS_ALT_MAP_BUFFER_ALLOCATION allocation;
    EFI_STATUS status;

    memset(&services, 0, sizeof(services));
    services.AllocatePages = MockAllocatePages;
    services.FreePages = MockFreePages;
    CHECK("small map-buffer plan is valid",
        WinOSAltCalculateMapBufferPlan(
            10 * sizeof(EFI_MEMORY_DESCRIPTOR),
            sizeof(EFI_MEMORY_DESCRIPTOR), 8, &smallPlan) == EFI_SUCCESS);
    CHECK("larger map-buffer plan is valid",
        WinOSAltCalculateMapBufferPlan(
            110 * sizeof(EFI_MEMORY_DESCRIPTOR),
            sizeof(EFI_MEMORY_DESCRIPTOR), 8, &largePlan) == EFI_SUCCESS &&
        largePlan.AllocationPages > smallPlan.AllocationPages);

    ResetMocks();
    status = WinOSAltAllocateMapBuffer(
        &services, TEST_LIMIT, &smallPlan, &allocation);
    CHECK("initial UEFI map-buffer allocation succeeds", status == EFI_SUCCESS);
    CHECK("uses bounded AllocateMaxAddress EfiLoaderData",
        gAllocateType == AllocateMaxAddress &&
        gMemoryType == EfiLoaderData &&
        gRequestedCeiling == TEST_LIMIT - 1);
    CHECK("requests exact planned page count",
        gRequestedPages == smallPlan.AllocationPages);
    CHECK("adopts and owns the allocation",
        allocation.Active.Owned &&
        allocation.Active.AllocationPages == smallPlan.AllocationPages);
    CHECK("zeroes the complete allocation",
        AllZero((const UINT8*)(UINTN)allocation.Active.PhysicalBase,
            smallPlan.AllocationPages * PAGE_SIZE));
    CHECK("valid map result accepted",
        WinOSAltValidateOwnedMapBufferResult(
            &allocation, smallPlan.RequiredBytes,
            smallPlan.DescriptorSize) == EFI_SUCCESS);

    ResetMocks();
    gReturnMisaligned = TRUE;
    status = WinOSAltAllocateMapBuffer(
        &services, TEST_LIMIT, &smallPlan, &allocation);
    CHECK("malformed firmware extent rejected",
        status == EFI_COMPROMISED_DATA);
    CHECK("malformed extent rollback attempted", gFreeCalls == 1);
    CHECK("successful rollback leaves no ownership",
        !allocation.Active.Owned);

    ResetMocks();
    gReturnMisaligned = TRUE;
    gFreeStatus[0] = EFI_DEVICE_ERROR;
    status = WinOSAltAllocateMapBuffer(
        &services, TEST_LIMIT, &smallPlan, &allocation);
    CHECK("failed malformed-allocation rollback propagates",
        status == EFI_DEVICE_ERROR);
    CHECK("failed rollback preserves exact allocation ownership",
        allocation.Active.Owned &&
        allocation.Active.PhysicalBase == gAddresses[0] + 1 &&
        allocation.Active.AllocationPages == smallPlan.AllocationPages);
    gFreeStatus[1] = EFI_SUCCESS;
    CHECK("preserved malformed allocation can later be released",
        WinOSAltReleaseMapBufferAllocation(
            &services, &allocation) == EFI_SUCCESS &&
        !allocation.Active.Owned);

    ResetMocks();
    CHECK("growth fixture allocation succeeds",
        WinOSAltAllocateMapBuffer(
            &services, TEST_LIMIT, &smallPlan, &allocation) == EFI_SUCCESS);
    {
        EFI_PHYSICAL_ADDRESS oldBase = allocation.Active.PhysicalBase;
        status = WinOSAltGrowMapBuffer(&services, &largePlan, &allocation);
        CHECK("transactional growth succeeds", status == EFI_SUCCESS);
        CHECK("replacement becomes active only after old release",
            allocation.Active.PhysicalBase == gAddresses[1] &&
            allocation.Active.CapacityBytes == largePlan.CapacityBytes &&
            allocation.Active.PhysicalBase != oldBase);
        CHECK("old allocation released exactly once", gFreeCalls == 1);
        CHECK("replacement allocation fully zeroed",
            AllZero((const UINT8*)(UINTN)allocation.Active.PhysicalBase,
                largePlan.AllocationPages * PAGE_SIZE));
    }

    ResetMocks();
    CHECK("old-buffer failure fixture allocates",
        WinOSAltAllocateMapBuffer(
            &services, TEST_LIMIT, &smallPlan, &allocation) == EFI_SUCCESS);
    gFreeStatus[0] = EFI_DEVICE_ERROR;
    status = WinOSAltGrowMapBuffer(&services, &largePlan, &allocation);
    CHECK("old-buffer release failure is reported",
        status == EFI_DEVICE_ERROR);
    CHECK("failed growth keeps old buffer active",
        allocation.Active.PhysicalBase == gAddresses[0] &&
        allocation.Active.Owned);
    CHECK("replacement rollback attempted",
        gFreeCalls == 2);
    CHECK("successful replacement rollback leaves no pending ownership",
        !allocation.PendingCleanupOwned);

    ResetMocks();
    CHECK("pending-cleanup fixture allocates",
        WinOSAltAllocateMapBuffer(
            &services, TEST_LIMIT, &smallPlan, &allocation) == EFI_SUCCESS);
    gFreeStatus[0] = EFI_DEVICE_ERROR;
    gFreeStatus[1] = EFI_OUT_OF_RESOURCES;
    status = WinOSAltGrowMapBuffer(&services, &largePlan, &allocation);
    CHECK("replacement rollback failure is surfaced",
        status == EFI_OUT_OF_RESOURCES);
    CHECK("old buffer remains active and replacement ownership is retained",
        allocation.Active.PhysicalBase == gAddresses[0] &&
        allocation.Active.Owned && allocation.PendingCleanupOwned &&
        allocation.PendingCleanupBase == gAddresses[1]);
    CHECK("further growth blocked while cleanup is pending",
        WinOSAltGrowMapBuffer(&services, &largePlan, &allocation) ==
            EFI_ACCESS_DENIED);
    CHECK("release cleans pending then active allocations",
        WinOSAltReleaseMapBufferAllocation(
            &services, &allocation) == EFI_SUCCESS &&
        !allocation.Active.Owned && !allocation.PendingCleanupOwned);

    ResetMocks();
    CHECK("post-latch fixture allocates",
        WinOSAltAllocateMapBuffer(
            &services, TEST_LIMIT, &smallPlan, &allocation) == EFI_SUCCESS);
    CHECK("EBS latch freezes owned buffer",
        WinOSAltMapBufferAllocationMarkExitAttempted(&allocation));
    CHECK("growth denied after EBS latch",
        WinOSAltGrowMapBuffer(&services, &largePlan, &allocation) ==
            EFI_ACCESS_DENIED);
    {
        UINTN calls = gFreeCalls;
        CHECK("release denied after EBS latch",
            WinOSAltReleaseMapBufferAllocation(
                &services, &allocation) == EFI_ACCESS_DENIED);
        CHECK("post-latch denial makes no FreePages call",
            gFreeCalls == calls);
    }

    ResetMocks();
    {
        WINOS_ALT_MAP_BUFFER_PLAN malformedPlan = smallPlan;
        malformedPlan.CapacityBytes += 1;
        status = WinOSAltAllocateMapBuffer(
            &services, TEST_LIMIT, &malformedPlan, &allocation);
        CHECK("malformed plan rejected before allocation/adoption",
            status == EFI_INVALID_PARAMETER && gAllocateCalls == 0);
    }

    ResetMocks();
    gAllocateStatus = EFI_OUT_OF_RESOURCES;
    WinOSAltMapBufferAllocationInitialize(&allocation);
    status = WinOSAltAllocateMapBuffer(
        &services, TEST_LIMIT, &smallPlan, &allocation);
    CHECK("firmware allocation failure propagates",
        status == EFI_OUT_OF_RESOURCES);
    CHECK("allocation failure publishes no ownership",
        !allocation.Active.Owned && allocation.Active.PhysicalBase == 0);

    printf("MapBufferUefiValidation: %s (%llu failures)\n",
        gFailures == 0 ? "PASS" : "FAIL",
        (unsigned long long)gFailures);
    return gFailures == 0 ? 0 : 1;
}
