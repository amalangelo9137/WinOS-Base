#include <Uefi.h>

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "ExternalTableStoreUefi.h"
#include "FinalMemoryMap.h"
#include "X64PageTables.h"

#define TEST_PAGE_SIZE 4096ULL
#define TEST_PHYSICAL_LIMIT 0x0000800000000000ULL
#define TEST_ARENA_BASE 0x0000000010000000ULL

__declspec(align(4096)) static UINT8 gExternalMemory[32 * TEST_PAGE_SIZE];
__declspec(align(16)) static WINOS_ALT_X64_EXTERNAL_TABLE_PAGE gInventory[32];

static EFI_PHYSICAL_ADDRESS gReturnedAddress;
static EFI_PHYSICAL_ADDRESS gExpectedCeiling;
static EFI_ALLOCATE_TYPE gObservedType;
static EFI_MEMORY_TYPE gObservedMemoryType;
static UINTN gObservedPages;
static UINTN gFreeCalls;
static EFI_PHYSICAL_ADDRESS gFreedAddress;
static UINTN gFreedPages;
static EFI_STATUS gAllocateStatus;
static EFI_STATUS gFreeStatus;
static BOOLEAN gMisalignReturnedAddress;

static int gFailures;

#define CHECK(Name, Expression) do { \
    if (Expression) printf("PASS: %s\n", Name); \
    else { printf("FAIL: %s\n", Name); ++gFailures; } \
} while (0)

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

    *Memory = gReturnedAddress +
        (gMisalignReturnedAddress ? 1ULL : 0ULL);
    return EFI_SUCCESS;
}

static EFI_STATUS EFIAPI MockFreePages(
    EFI_PHYSICAL_ADDRESS Memory,
    UINTN Pages)
{
    ++gFreeCalls;
    gFreedAddress = Memory;
    gFreedPages = Pages;
    return gFreeStatus;
}

static void ResetMocks(void)
{
    memset(gExternalMemory, 0xA5, sizeof(gExternalMemory));
    memset(gInventory, 0xCD, sizeof(gInventory));
    gReturnedAddress = (EFI_PHYSICAL_ADDRESS)(UINTN)gExternalMemory;
    gExpectedCeiling = 0;
    gObservedType = AllocateAnyPages;
    gObservedMemoryType = EfiReservedMemoryType;
    gObservedPages = 0;
    gFreeCalls = 0;
    gFreedAddress = 0;
    gFreedPages = 0;
    gAllocateStatus = EFI_SUCCESS;
    gFreeStatus = EFI_SUCCESS;
    gMisalignReturnedAddress = FALSE;
}

static BOOLEAN PrepareArena(
    WINOS_ALT_BOOTSTRAP_ARENA* Arena,
    WINOS_ALT_BOOTSTRAP_ARENA_PLAN* Plan)
{
    if (!WinOSAltPlanBootstrapArena(5000, 8, Plan))
        return FALSE;

    memset(Arena, 0, sizeof(*Arena));
    Arena->PhysicalBase = TEST_ARENA_BASE;
    Arena->AllocationPages = (UINTN)Plan->TotalPages;
    Arena->Plan = *Plan;
    return TRUE;
}

static BOOLEAN PrepareBudget(WINOS_ALT_X64_TABLE_BUDGET* Budget)
{
    WINOS_ALT_X64_MAPPING_RANGE range;

    memset(&range, 0, sizeof(range));
    range.VirtualBase = 0x00400000ULL;
    range.PhysicalBase = 0x00400000ULL;
    range.Length = TEST_PAGE_SIZE;
    range.LeafFlags = WINOS_ALT_X64_PTE_PRESENT |
        WINOS_ALT_X64_PTE_WRITABLE | WINOS_ALT_X64_PTE_NX;

    return WinOSAltX64AnalyzeMappingPlan(
        &range, 1, TEST_PHYSICAL_LIMIT,
        WINOS_ALT_X64_RECURSIVE_INDEX, Budget) == WINOS_ALT_X64_PLAN_OK;
}

int main(void)
{
    EFI_BOOT_SERVICES services;
    WINOS_ALT_BOOTSTRAP_ARENA arena;
    WINOS_ALT_BOOTSTRAP_ARENA_PLAN arena_plan;
    WINOS_ALT_X64_TABLE_BUDGET budget;
    WINOS_ALT_EXTERNAL_TABLE_STORE_ALLOCATION allocation;
    EFI_STATUS status;
    UINTN i;

    memset(&services, 0, sizeof(services));
    services.AllocatePages = MockAllocatePages;
    services.FreePages = MockFreePages;

    CHECK("arena fixture is valid", PrepareArena(&arena, &arena_plan));
    CHECK("mapping analyzer produces external table budget",
        PrepareBudget(&budget));
    CHECK("external capacity includes reserve",
        budget.ExternalCapacityPages ==
            budget.ExternalPagesRequired + budget.ExternalReservePages &&
        budget.ExternalReservePages >= 4);

    ResetMocks();
    memset(&allocation, 0xCC, sizeof(allocation));
    status = WinOSAltAllocateExternalTableStore(
        &services, TEST_PHYSICAL_LIMIT, &arena, &budget,
        gInventory, 32, &allocation);
    CHECK("external store allocation succeeds", status == EFI_SUCCESS);
    CHECK("uses AllocateMaxAddress", gObservedType == AllocateMaxAddress);
    CHECK("uses EfiLoaderData", gObservedMemoryType == EfiLoaderData);
    CHECK("requests exact analyzer capacity",
        gObservedPages == (UINTN)budget.ExternalCapacityPages);
    CHECK("uses lower-canonical exclusive-limit-minus-one ceiling",
        gExpectedCeiling == TEST_PHYSICAL_LIMIT - 1ULL);
    CHECK("records allocation ownership",
        allocation.PhysicalBase == gReturnedAddress &&
        allocation.AllocationPages == (UINTN)budget.ExternalCapacityPages);
    CHECK("records caller inventory workspace",
        allocation.Inventory == gInventory &&
        allocation.InventoryCapacity == 32);
    for (i = 0; i < (UINTN)budget.ExternalCapacityPages; ++i) {
        UINT64 expected = gReturnedAddress + i * TEST_PAGE_SIZE;
        if (gInventory[i].PhysicalAddress != expected ||
            gInventory[i].VirtualAddress != expected)
            break;
    }
    CHECK("inventory is sorted, unique, and identity addressed",
        i == (UINTN)budget.ExternalCapacityPages);
    for (i = 0; i < (UINTN)(budget.ExternalCapacityPages * TEST_PAGE_SIZE); ++i) {
        if (gExternalMemory[i] != 0)
            break;
    }
    CHECK("zeroes complete allocation including reserve",
        i == (UINTN)(budget.ExternalCapacityPages * TEST_PAGE_SIZE));

    {
        WINOS_ALT_X64_EXTERNAL_TABLE_STORE view = {
            allocation.Inventory, allocation.AllocationPages
        };
        CHECK("builder view exposes complete external capacity",
            view.Pages == gInventory &&
            view.PageCount == budget.ExternalCapacityPages);
    }

    /* Both allocations must be reserved in one identical snapshot. */
    {
        EFI_MEMORY_DESCRIPTOR map[3];
        UINTN two_descriptors_size = 2 * sizeof(EFI_MEMORY_DESCRIPTOR);

        memset(map, 0, sizeof(map));
        map[0].Type = EfiLoaderData;
        map[0].PhysicalStart = arena.PhysicalBase;
        map[0].NumberOfPages = arena.AllocationPages;
        map[1].Type = EfiLoaderData;
        map[1].PhysicalStart = allocation.PhysicalBase;
        map[1].NumberOfPages = allocation.AllocationPages;

        status = WinOSAltValidateFinalMemoryMapReservations(
            map, two_descriptors_size, sizeof(EFI_MEMORY_DESCRIPTOR),
            &arena, &allocation);
        CHECK("combined final-map gate accepts both reservations in one snapshot",
            status == EFI_SUCCESS);

        status = WinOSAltValidateFinalMemoryMapReservations(
            map, sizeof(EFI_MEMORY_DESCRIPTOR), sizeof(EFI_MEMORY_DESCRIPTOR),
            &arena, &allocation);
        CHECK("combined gate rejects missing external-store reservation",
            status == EFI_NOT_FOUND);

        {
            EFI_MEMORY_DESCRIPTOR saved = map[0];
            map[0] = map[1];
            status = WinOSAltValidateFinalMemoryMapReservations(
                map, sizeof(EFI_MEMORY_DESCRIPTOR), sizeof(EFI_MEMORY_DESCRIPTOR),
                &arena, &allocation);
            CHECK("combined gate rejects missing arena reservation",
                status == EFI_NOT_FOUND);
            map[0] = saved;
        }

        {
            WINOS_ALT_BOOTSTRAP_ARENA overlapping_arena = arena;
            overlapping_arena.PhysicalBase = allocation.PhysicalBase;
            status = WinOSAltValidateFinalMemoryMapReservations(
                map, two_descriptors_size, sizeof(EFI_MEMORY_DESCRIPTOR),
                &overlapping_arena, &allocation);
            CHECK("combined gate rejects overlapping allocation records",
                status == EFI_COMPROMISED_DATA);
        }

        {
            WINOS_ALT_EXTERNAL_TABLE_STORE_ALLOCATION malformed = allocation;
            malformed.AllocationPages = 0;
            status = WinOSAltValidateFinalMemoryMapReservations(
                map, two_descriptors_size, sizeof(EFI_MEMORY_DESCRIPTOR),
                &arena, &malformed);
            CHECK("combined gate rejects malformed external allocation metadata",
                status == EFI_COMPROMISED_DATA);
        }

        status = WinOSAltValidateFinalMemoryMapReservations(
            map, two_descriptors_size - 1, sizeof(EFI_MEMORY_DESCRIPTOR),
            &arena, &allocation);
        CHECK("combined gate rejects malformed snapshot sizing",
            status == EFI_INVALID_PARAMETER);

        map[1].Type = EfiConventionalMemory;
        status = WinOSAltValidateFinalMemoryMapReservations(
            map, two_descriptors_size, sizeof(EFI_MEMORY_DESCRIPTOR),
            &arena, &allocation);
        CHECK("combined gate propagates external reservation type failure",
            status == EFI_COMPROMISED_DATA);
        map[1].Type = EfiLoaderData;
    }

    /* Exact final-map reservation and malformed coverage cases. */
    {
        EFI_MEMORY_DESCRIPTOR map[3];
        UINTN map_size = sizeof(EFI_MEMORY_DESCRIPTOR);

        memset(map, 0, sizeof(map));
        map[0].Type = EfiLoaderData;
        map[0].PhysicalStart = allocation.PhysicalBase;
        map[0].NumberOfPages = allocation.AllocationPages;
        status = WinOSAltValidateExternalTableStoreMemoryMap(
            map, map_size, sizeof(EFI_MEMORY_DESCRIPTOR),
            &arena, &allocation);
        CHECK("final map accepts exact EfiLoaderData reservation",
            status == EFI_SUCCESS);

        {
            UINT64 saved_virtual = gInventory[0].VirtualAddress;
            gInventory[0].VirtualAddress += TEST_PAGE_SIZE;
            status = WinOSAltValidateExternalTableStoreMemoryMap(
                map, map_size, sizeof(EFI_MEMORY_DESCRIPTOR),
                &arena, &allocation);
            CHECK("final map proof rejects tampered page inventory",
                status == EFI_COMPROMISED_DATA);
            gInventory[0].VirtualAddress = saved_virtual;
        }

        {
            UINT64 saved_capacity = allocation.Budget.ExternalCapacityPages;
            allocation.Budget.ExternalCapacityPages += 1;
            status = WinOSAltValidateExternalTableStoreMemoryMap(
                map, map_size, sizeof(EFI_MEMORY_DESCRIPTOR),
                &arena, &allocation);
            CHECK("final map proof rejects tampered capacity metadata",
                status == EFI_COMPROMISED_DATA);
            allocation.Budget.ExternalCapacityPages = saved_capacity;
        }

        {
            WINOS_ALT_X64_EXTERNAL_TABLE_PAGE* saved_inventory =
                allocation.Inventory;
            allocation.Inventory =
                (WINOS_ALT_X64_EXTERNAL_TABLE_PAGE*)(UINTN)gExternalMemory;
            for (i = 0; i < allocation.AllocationPages; ++i) {
                UINT64 expected = allocation.PhysicalBase +
                    i * TEST_PAGE_SIZE;
                allocation.Inventory[i].PhysicalAddress = expected;
                allocation.Inventory[i].VirtualAddress = expected;
            }
            status = WinOSAltValidateExternalTableStoreMemoryMap(
                map, map_size, sizeof(EFI_MEMORY_DESCRIPTOR),
                &arena, &allocation);
            CHECK("final map proof rejects inventory overlapping table pages",
                status == EFI_COMPROMISED_DATA);
            allocation.Inventory = saved_inventory;
        }

        map[0].NumberOfPages += 2;
        map[0].PhysicalStart -= TEST_PAGE_SIZE;
        status = WinOSAltValidateExternalTableStoreMemoryMap(
            map, map_size, sizeof(EFI_MEMORY_DESCRIPTOR),
            &arena, &allocation);
        CHECK("final map accepts one larger containing descriptor",
            status == EFI_SUCCESS);

        map[0].Type = EfiConventionalMemory;
        map[0].PhysicalStart = allocation.PhysicalBase;
        map[0].NumberOfPages = allocation.AllocationPages;
        status = WinOSAltValidateExternalTableStoreMemoryMap(
            map, map_size, sizeof(EFI_MEMORY_DESCRIPTOR),
            &arena, &allocation);
        CHECK("final map rejects wrong memory type",
            status == EFI_COMPROMISED_DATA);

        map[0].Type = EfiLoaderData;
        map[0].PhysicalStart += TEST_PAGE_SIZE;
        map[0].NumberOfPages -= 1;
        status = WinOSAltValidateExternalTableStoreMemoryMap(
            map, map_size, sizeof(EFI_MEMORY_DESCRIPTOR),
            &arena, &allocation);
        CHECK("final map rejects partial coverage",
            status == EFI_COMPROMISED_DATA);

        map[0].PhysicalStart = allocation.PhysicalBase;
        map[0].NumberOfPages = 1;
        map[1] = map[0];
        map[1].PhysicalStart += TEST_PAGE_SIZE;
        map[1].NumberOfPages = allocation.AllocationPages - 1;
        status = WinOSAltValidateExternalTableStoreMemoryMap(
            map, 2 * sizeof(EFI_MEMORY_DESCRIPTOR),
            sizeof(EFI_MEMORY_DESCRIPTOR), &arena, &allocation);
        CHECK("final map rejects split coverage",
            status == EFI_COMPROMISED_DATA);

        memset(map, 0, sizeof(map));
        map[0].Type = EfiConventionalMemory;
        map[0].PhysicalStart = 0x20000000ULL;
        map[0].NumberOfPages = 1;
        status = WinOSAltValidateExternalTableStoreMemoryMap(
            map, map_size, sizeof(EFI_MEMORY_DESCRIPTOR),
            &arena, &allocation);
        CHECK("final map rejects missing reservation",
            status == EFI_NOT_FOUND);

        map[0].Type = EfiLoaderData;
        map[0].PhysicalStart = allocation.PhysicalBase;
        map[0].NumberOfPages = allocation.AllocationPages;
        map[1] = map[0];
        status = WinOSAltValidateExternalTableStoreMemoryMap(
            map, 2 * sizeof(EFI_MEMORY_DESCRIPTOR),
            sizeof(EFI_MEMORY_DESCRIPTOR), &arena, &allocation);
        CHECK("final map rejects duplicate overlapping descriptors",
            status == EFI_COMPROMISED_DATA);

        status = WinOSAltValidateExternalTableStoreMemoryMap(
            map, sizeof(map) - 1, sizeof(EFI_MEMORY_DESCRIPTOR),
            &arena, &allocation);
        CHECK("final map rejects truncated descriptor array",
            status == EFI_INVALID_PARAMETER);

        status = WinOSAltValidateExternalTableStoreMemoryMap(
            map, sizeof(map), sizeof(EFI_MEMORY_DESCRIPTOR) - 1,
            &arena, &allocation);
        CHECK("final map rejects undersized descriptor stride",
            status == EFI_INVALID_PARAMETER);

        status = WinOSAltValidateExternalTableStoreMemoryMap(
            map, sizeof(map), sizeof(EFI_MEMORY_DESCRIPTOR) + 1,
            &arena, &allocation);
        CHECK("final map rejects unaligned descriptor stride",
            status == EFI_INVALID_PARAMETER);

        map[0].PhysicalStart = allocation.PhysicalBase;
        map[0].NumberOfPages =
            (~0ULL / TEST_PAGE_SIZE) + 1ULL;
        status = WinOSAltValidateExternalTableStoreMemoryMap(
            map, map_size, sizeof(EFI_MEMORY_DESCRIPTOR),
            &arena, &allocation);
        CHECK("final map rejects descriptor page-count overflow",
            status == EFI_COMPROMISED_DATA);
    }

    /* Release is gated by the first ExitBootServices attempt. */
    {
        UINTN previous_free_calls = gFreeCalls;
        status = WinOSAltReleaseExternalTableStore(
            &services, TRUE, &allocation);
        CHECK("release is denied after EBS attempt latch",
            status == EFI_ACCESS_DENIED);
        CHECK("denied release makes no firmware call",
            gFreeCalls == previous_free_calls);
        CHECK("denied release preserves ownership",
            allocation.AllocationPages == (UINTN)budget.ExternalCapacityPages);
    }

    gFreeStatus = EFI_DEVICE_ERROR;
    status = WinOSAltReleaseExternalTableStore(
        &services, FALSE, &allocation);
    CHECK("release failure propagates", status == EFI_DEVICE_ERROR);
    CHECK("release failure preserves ownership",
        allocation.AllocationPages == (UINTN)budget.ExternalCapacityPages);
    gFreeStatus = EFI_SUCCESS;
    status = WinOSAltReleaseExternalTableStore(
        &services, FALSE, &allocation);
    CHECK("release succeeds before EBS attempt", status == EFI_SUCCESS);
    CHECK("release frees exact allocation extent",
        gFreedAddress == gReturnedAddress &&
        gFreedPages == (UINTN)budget.ExternalCapacityPages);
    CHECK("successful release clears ownership",
        allocation.AllocationPages == 0 && allocation.PhysicalBase == 0);

    /* Invalid arguments and firmware-returned extents fail closed. */
    ResetMocks();
    status = WinOSAltAllocateExternalTableStore(
        &services, TEST_PHYSICAL_LIMIT, &arena, &budget,
        gInventory, (UINTN)budget.ExternalCapacityPages - 1, &allocation);
    CHECK("undersized inventory workspace rejected",
        status == EFI_INVALID_PARAMETER);
    CHECK("undersized workspace makes no allocation", gObservedPages == 0);

    ResetMocks();
    status = WinOSAltAllocateExternalTableStore(
        &services, TEST_PHYSICAL_LIMIT, &arena, &budget,
        (WINOS_ALT_X64_EXTERNAL_TABLE_PAGE*)(UINTN)TEST_ARENA_BASE,
        32, &allocation);
    CHECK("inventory workspace overlapping arena rejected",
        status == EFI_INVALID_PARAMETER);
    CHECK("overlapping workspace makes no allocation", gObservedPages == 0);

    ResetMocks();
    status = WinOSAltAllocateExternalTableStore(
        &services, TEST_PHYSICAL_LIMIT, &arena, &budget,
        (WINOS_ALT_X64_EXTERNAL_TABLE_PAGE*)((UINTN)gInventory + 1),
        32, &allocation);
    CHECK("unaligned inventory workspace rejected",
        status == EFI_INVALID_PARAMETER);
    CHECK("unaligned workspace makes no allocation", gObservedPages == 0);

    ResetMocks();
    gAllocateStatus = EFI_OUT_OF_RESOURCES;
    status = WinOSAltAllocateExternalTableStore(
        &services, TEST_PHYSICAL_LIMIT, &arena, &budget,
        gInventory, 32, &allocation);
    CHECK("allocation failure propagates", status == EFI_OUT_OF_RESOURCES);
    CHECK("allocation failure leaves ownership cleared",
        allocation.AllocationPages == 0 && allocation.PhysicalBase == 0);

    ResetMocks();
    gMisalignReturnedAddress = TRUE;
    status = WinOSAltAllocateExternalTableStore(
        &services, TEST_PHYSICAL_LIMIT, &arena, &budget,
        gInventory, 32, &allocation);
    CHECK("misaligned firmware allocation rejected",
        status == EFI_COMPROMISED_DATA);
    CHECK("misaligned allocation rolled back", gFreeCalls == 1);

    ResetMocks();
    gReturnedAddress = arena.PhysicalBase;
    status = WinOSAltAllocateExternalTableStore(
        &services, TEST_PHYSICAL_LIMIT, &arena, &budget,
        gInventory, 32, &allocation);
    CHECK("external allocation overlapping arena rejected",
        status == EFI_COMPROMISED_DATA);
    CHECK("overlapping allocation rolled back", gFreeCalls == 1);

    ResetMocks();
    gReturnedAddress = arena.PhysicalBase;
    gFreeStatus = EFI_DEVICE_ERROR;
    status = WinOSAltAllocateExternalTableStore(
        &services, TEST_PHYSICAL_LIMIT, &arena, &budget,
        gInventory, 32, &allocation);
    CHECK("overlap rollback failure propagates",
        status == EFI_DEVICE_ERROR);
    CHECK("rollback failure preserves exact ownership",
        allocation.PhysicalBase == arena.PhysicalBase &&
        allocation.AllocationPages == (UINTN)budget.ExternalCapacityPages);
    gFreeStatus = EFI_SUCCESS;
    status = WinOSAltReleaseExternalTableStore(
        &services, FALSE, &allocation);
    CHECK("preserved failed-rollback allocation can be released",
        status == EFI_SUCCESS && allocation.AllocationPages == 0);

    ResetMocks();
    gReturnedAddress = TEST_PHYSICAL_LIMIT - TEST_PAGE_SIZE;
    status = WinOSAltAllocateExternalTableStore(
        &services, TEST_PHYSICAL_LIMIT, &arena, &budget,
        gInventory, 32, &allocation);
    CHECK("allocation extending beyond effective limit rejected",
        status == EFI_COMPROMISED_DATA);
    CHECK("out-of-range allocation rolled back", gFreeCalls == 1);

    ResetMocks();
    {
        WINOS_ALT_X64_TABLE_BUDGET malformed = budget;
        malformed.ExternalCapacityPages += 1;
        status = WinOSAltAllocateExternalTableStore(
            &services, TEST_PHYSICAL_LIMIT, &arena, &malformed,
            gInventory, 32, &allocation);
        CHECK("inconsistent analyzer budget rejected",
            status == EFI_INVALID_PARAMETER);
        CHECK("invalid budget makes no allocation", gObservedPages == 0);
    }

    ResetMocks();
    status = WinOSAltAllocateExternalTableStore(
        &services, 0x1000ULL, &arena, &budget,
        gInventory, 32, &allocation);
    CHECK("unsupported physical limit rejected",
        status == EFI_INVALID_PARAMETER);
    CHECK("invalid physical limit makes no allocation",
        gObservedPages == 0);

    printf("ExternalTableStoreUefiValidation: %s (%d failures)\n",
        gFailures == 0 ? "PASS" : "FAIL", gFailures);
    return gFailures == 0 ? 0 : 1;
}
