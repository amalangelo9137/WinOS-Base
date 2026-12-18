#include <Uefi.h>

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "BootstrapArena.h"
#include "BootstrapArenaUefi.h"

#define TEST_PAGE_SIZE 4096ULL

__declspec(align(4096)) static UINT8 gArenaMemory[8 * TEST_PAGE_SIZE];
static EFI_PHYSICAL_ADDRESS gReturnedAddress;
static EFI_PHYSICAL_ADDRESS gExpectedCeiling;
static EFI_ALLOCATE_TYPE gObservedType;
static EFI_MEMORY_TYPE gObservedMemoryType;
static UINTN gObservedPages;
static UINTN gFreeCalls;
static EFI_STATUS gAllocateStatus;
static EFI_STATUS gFreeStatus;
static BOOLEAN gReturnMisaligned;

static EFI_STATUS EFIAPI MockAllocatePages(
    EFI_ALLOCATE_TYPE Type,
    EFI_MEMORY_TYPE MemoryType,
    UINTN Pages,
    EFI_PHYSICAL_ADDRESS* Memory)
{
    gObservedType = Type;
    gObservedMemoryType = MemoryType;
    gObservedPages = Pages;
    gExpectedCeiling = *Memory;
    if (EFI_ERROR(gAllocateStatus))
        return gAllocateStatus;

    *Memory = gReturnedAddress + (gReturnMisaligned ? 1ULL : 0ULL);
    return EFI_SUCCESS;
}

static EFI_STATUS EFIAPI MockFreePages(
    EFI_PHYSICAL_ADDRESS Memory,
    UINTN Pages)
{
    (void)Memory;
    (void)Pages;
    ++gFreeCalls;
    return gFreeStatus;
}

static int gFailures;

#define CHECK(Name, Expression) do { \
    if (Expression) printf("PASS: %s\n", Name); \
    else { printf("FAIL: %s\n", Name); ++gFailures; } \
} while (0)

static void ResetMocks(void)
{
    memset(gArenaMemory, 0xA5, sizeof(gArenaMemory));
    gReturnedAddress = (EFI_PHYSICAL_ADDRESS)(UINTN)gArenaMemory;
    gExpectedCeiling = 0;
    gObservedType = AllocateAnyPages;
    gObservedMemoryType = EfiReservedMemoryType;
    gObservedPages = 0;
    gFreeCalls = 0;
    gAllocateStatus = EFI_SUCCESS;
    gFreeStatus = EFI_SUCCESS;
    gReturnMisaligned = FALSE;
}

int main(void)
{
    EFI_BOOT_SERVICES services;
    WINOS_ALT_BOOTSTRAP_ARENA_PLAN plan;
    WINOS_ALT_BOOTSTRAP_ARENA arena;
    EFI_STATUS status;
    UINTN i;

    memset(&services, 0, sizeof(services));
    services.AllocatePages = MockAllocatePages;
    services.FreePages = MockFreePages;

    CHECK("planner produces valid layout",
        WinOSAltPlanBootstrapArena(5000, 2, &plan));

    ResetMocks();
    memset(&arena, 0xCC, sizeof(arena));
    status = WinOSAltAllocateBootstrapArena(
        &services, 0x0000800000000000ULL, &plan, &arena);
    CHECK("allocation succeeds", status == EFI_SUCCESS);
    CHECK("uses AllocateMaxAddress", gObservedType == AllocateMaxAddress);
    CHECK("uses EfiLoaderData", gObservedMemoryType == EfiLoaderData);
    CHECK("requests exact planned page count",
        gObservedPages == (UINTN)plan.TotalPages);
    CHECK("uses exclusive-limit-minus-one ceiling",
        gExpectedCeiling == 0x00007FFFFFFFFFFFULL);
    CHECK("records returned physical base",
        arena.PhysicalBase == gReturnedAddress);
    CHECK("records allocation page count",
        arena.AllocationPages == (UINTN)plan.TotalPages);
    CHECK("copies exact layout plan",
        memcmp(&arena.Plan, &plan, sizeof(plan)) == 0);
    for (i = 0; i < (UINTN)plan.TotalSize; ++i) {
        if (gArenaMemory[i] != 0)
            break;
    }
    CHECK("zeroes complete allocated arena", i == (UINTN)plan.TotalSize);

    status = WinOSAltReleaseBootstrapArena(&services, &arena);
    CHECK("release succeeds", status == EFI_SUCCESS);
    CHECK("successful release clears ownership",
        arena.AllocationPages == 0 && arena.PhysicalBase == 0);

    /*
     * Final-map reservation checks use synthetic firmware descriptors.
     * The arena remains allocated in this fixture; the descriptors model
     * the exact successful GetMemoryMap snapshot.
     */
    ResetMocks();
    arena.PhysicalBase = gReturnedAddress;
    arena.AllocationPages = (UINTN)plan.TotalPages;
    arena.Plan = plan;
    {
        EFI_MEMORY_DESCRIPTOR map[2];
        UINTN map_size = sizeof(EFI_MEMORY_DESCRIPTOR);

        memset(map, 0, sizeof(map));
        map[0].Type = EfiLoaderData;
        map[0].PhysicalStart = arena.PhysicalBase;
        map[0].NumberOfPages = arena.AllocationPages;
        status = WinOSAltValidateBootstrapArenaMemoryMap(
            map, map_size, sizeof(EFI_MEMORY_DESCRIPTOR), &arena);
        CHECK("final map accepts exact EfiLoaderData reservation",
            status == EFI_SUCCESS);

        map[0].Type = EfiConventionalMemory;
        status = WinOSAltValidateBootstrapArenaMemoryMap(
            map, map_size, sizeof(EFI_MEMORY_DESCRIPTOR), &arena);
        CHECK("final map rejects wrong memory type",
            status == EFI_COMPROMISED_DATA);

        map[0].Type = EfiLoaderData;
        map[0].PhysicalStart += TEST_PAGE_SIZE;
        map[0].NumberOfPages -= 1;
        status = WinOSAltValidateBootstrapArenaMemoryMap(
            map, map_size, sizeof(EFI_MEMORY_DESCRIPTOR), &arena);
        CHECK("final map rejects partial arena coverage",
            status == EFI_COMPROMISED_DATA);

        map[0].PhysicalStart = arena.PhysicalBase;
        map[0].NumberOfPages = 1;
        map[1] = map[0];
        map[1].PhysicalStart += TEST_PAGE_SIZE;
        map[1].NumberOfPages = arena.AllocationPages - 1;
        status = WinOSAltValidateBootstrapArenaMemoryMap(
            map, sizeof(map), sizeof(EFI_MEMORY_DESCRIPTOR), &arena);
        CHECK("final map rejects split arena descriptors",
            status == EFI_COMPROMISED_DATA);

        memset(map, 0, sizeof(map));
        map[0].Type = EfiConventionalMemory;
        map[0].PhysicalStart = 0x1000ULL;
        map[0].NumberOfPages = 1;
        status = WinOSAltValidateBootstrapArenaMemoryMap(
            map, map_size, sizeof(EFI_MEMORY_DESCRIPTOR), &arena);
        CHECK("final map rejects missing arena reservation",
            status == EFI_NOT_FOUND);

        map[0].Type = EfiLoaderData;
        map[0].PhysicalStart = arena.PhysicalBase;
        map[0].NumberOfPages = arena.AllocationPages;
        map[1] = map[0];
        status = WinOSAltValidateBootstrapArenaMemoryMap(
            map, sizeof(map), sizeof(EFI_MEMORY_DESCRIPTOR), &arena);
        CHECK("final map rejects duplicate overlapping reservation",
            status == EFI_COMPROMISED_DATA);

        status = WinOSAltValidateBootstrapArenaMemoryMap(
            map, sizeof(map) - 1, sizeof(EFI_MEMORY_DESCRIPTOR), &arena);
        CHECK("final map rejects truncated descriptor array",
            status == EFI_INVALID_PARAMETER);

        status = WinOSAltValidateBootstrapArenaMemoryMap(
            map, sizeof(map), sizeof(EFI_MEMORY_DESCRIPTOR) - 1, &arena);
        CHECK("final map rejects undersized descriptor stride",
            status == EFI_INVALID_PARAMETER);

        status = WinOSAltValidateBootstrapArenaMemoryMap(
            map, sizeof(map), sizeof(EFI_MEMORY_DESCRIPTOR) + 1, &arena);
        CHECK("final map rejects unaligned descriptor stride",
            status == EFI_INVALID_PARAMETER);

        map[0].PhysicalStart = arena.PhysicalBase;
        map[0].NumberOfPages = (~0ULL / TEST_PAGE_SIZE) + 1ULL;
        status = WinOSAltValidateBootstrapArenaMemoryMap(
            map, map_size, sizeof(EFI_MEMORY_DESCRIPTOR), &arena);
        CHECK("final map rejects descriptor page-count overflow",
            status == EFI_COMPROMISED_DATA);
    }

    ResetMocks();
    gAllocateStatus = EFI_OUT_OF_RESOURCES;
    status = WinOSAltAllocateBootstrapArena(
        &services, 0x0000800000000000ULL, &plan, &arena);
    CHECK("allocation failure propagates",
        status == EFI_OUT_OF_RESOURCES);
    CHECK("allocation failure leaves cleared descriptor",
        arena.AllocationPages == 0 && arena.PhysicalBase == 0);

    ResetMocks();
    gReturnMisaligned = TRUE;
    status = WinOSAltAllocateBootstrapArena(
        &services, 0x0000800000000000ULL, &plan, &arena);
    CHECK("misaligned firmware result rejected",
        status == EFI_COMPROMISED_DATA);
    CHECK("invalid allocation is rolled back", gFreeCalls == 1);

    ResetMocks();
    gReturnedAddress = 0x00007FFFFFFFF000ULL;
    status = WinOSAltAllocateBootstrapArena(
        &services, 0x0000800000000000ULL, &plan, &arena);
    CHECK("allocation extending beyond canonical limit rejected",
        status == EFI_COMPROMISED_DATA);
    CHECK("out-of-range allocation is rolled back", gFreeCalls == 1);

    ResetMocks();
    gReturnedAddress = 0x00007FFFFFFFF000ULL;
    gFreeStatus = EFI_DEVICE_ERROR;
    status = WinOSAltAllocateBootstrapArena(
        &services, 0x0000800000000000ULL, &plan, &arena);
    CHECK("rollback failure propagates", status == EFI_DEVICE_ERROR);
    CHECK("rollback failure preserves allocation ownership",
        arena.AllocationPages == (UINTN)plan.TotalPages &&
        arena.PhysicalBase == gReturnedAddress);

    ResetMocks();
    status = WinOSAltAllocateBootstrapArena(
        &services, 0x1000ULL, &plan, &arena);
    CHECK("insufficient physical limit rejected",
        status == EFI_OUT_OF_RESOURCES);
    CHECK("no allocation attempted for insufficient limit",
        gObservedPages == 0);

    ResetMocks();
    plan.TotalSize += TEST_PAGE_SIZE;
    status = WinOSAltAllocateBootstrapArena(
        &services, 0x0000800000000000ULL, &plan, &arena);
    CHECK("inconsistent plan rejected", status == EFI_INVALID_PARAMETER);
    CHECK("inconsistent plan makes no allocation", gObservedPages == 0);

    printf("BootstrapArenaUefiValidation: %s (%d failures)\n",
        gFailures == 0 ? "PASS" : "FAIL", gFailures);
    return gFailures == 0 ? 0 : 1;
}
