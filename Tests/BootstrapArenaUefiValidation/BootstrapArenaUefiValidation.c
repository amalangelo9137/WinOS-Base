#include <Uefi.h>

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "BootstrapArena.h"
#include "BootstrapArenaUefi.h"
#include "BootstrapRoot.h"
#include "BootMetadata.h"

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

    /*
     * Producer-root selection is deterministic: pool page zero is the
     * identity-mapped PML4 root; all remaining pool pages stay available
     * to the kernel VMM allocator.
     */
    {
        WINOS_ALT_BOOTSTRAP_ROOT_PAGE root;
        WINOS_ALT_BOOTSTRAP_ROOT_PAGE damaged;
        WINOS_ALT_BOOTSTRAP_ARENA malformed_arena;

        memset(&root, 0xCC, sizeof(root));
        status = WinOSAltSelectProducerRootPage(&arena, &root);
        CHECK("producer root selection succeeds", status == EFI_SUCCESS);
        CHECK("producer root is bootstrap pool page zero",
            root.RootPhysicalAddress ==
                arena.PhysicalBase + plan.PageTablePoolOffset &&
            root.RootPageIndex == 0 && root.Selected);
        CHECK("producer root is identity addressed",
            root.RootVirtualAddress == root.RootPhysicalAddress);
        CHECK("root record tracks complete pool ownership",
            root.PoolPhysicalBase == root.RootPhysicalAddress &&
            root.PoolSize == plan.PageTablePoolSize &&
            root.PoolPageCount ==
                plan.PageTablePoolSize / TEST_PAGE_SIZE);
        CHECK("selected producer root validates",
            WinOSAltValidateProducerRootPage(&arena, &root) == EFI_SUCCESS);

        damaged = root;
        damaged.RootVirtualAddress += TEST_PAGE_SIZE;
        CHECK("root validator rejects non-identity virtual address",
            WinOSAltValidateProducerRootPage(&arena, &damaged) ==
                EFI_COMPROMISED_DATA);

        damaged = root;
        damaged.RootPhysicalAddress += TEST_PAGE_SIZE;
        CHECK("root validator rejects a non-root pool page",
            WinOSAltValidateProducerRootPage(&arena, &damaged) ==
                EFI_COMPROMISED_DATA);

        damaged = root;
        damaged.RootPageIndex = 1;
        CHECK("root validator rejects nonzero root page index",
            WinOSAltValidateProducerRootPage(&arena, &damaged) ==
                EFI_COMPROMISED_DATA);

        damaged = root;
        damaged.PoolPhysicalBase += TEST_PAGE_SIZE;
        CHECK("root validator rejects mismatched pool base",
            WinOSAltValidateProducerRootPage(&arena, &damaged) ==
                EFI_COMPROMISED_DATA);

        damaged = root;
        damaged.PoolSize -= TEST_PAGE_SIZE;
        CHECK("root validator rejects mismatched pool extent",
            WinOSAltValidateProducerRootPage(&arena, &damaged) ==
                EFI_COMPROMISED_DATA);

        damaged = root;
        damaged.PoolPageCount -= 1;
        CHECK("root validator rejects mismatched pool page count",
            WinOSAltValidateProducerRootPage(&arena, &damaged) ==
                EFI_COMPROMISED_DATA);

        damaged = root;
        damaged.Selected = FALSE;
        CHECK("root validator rejects unselected record",
            WinOSAltValidateProducerRootPage(&arena, &damaged) ==
                EFI_COMPROMISED_DATA);

        malformed_arena = arena;
        malformed_arena.Plan.PageTablePoolOffset += TEST_PAGE_SIZE;
        memset(&damaged, 0xCC, sizeof(damaged));
        status = WinOSAltSelectProducerRootPage(&malformed_arena, &damaged);
        CHECK("root selection rejects inconsistent arena layout",
            status == EFI_COMPROMISED_DATA);
        CHECK("failed root selection clears ownership record",
            damaged.Selected == FALSE &&
            damaged.RootPhysicalAddress == 0 &&
            damaged.PoolSize == 0);

        malformed_arena = arena;
        malformed_arena.PhysicalBase = 0x00007FFFFFFFF000ULL;
        CHECK("root selection rejects arena beyond lower canonical limit",
            WinOSAltSelectProducerRootPage(&malformed_arena, &damaged) ==
                EFI_COMPROMISED_DATA);

        CHECK("root selection rejects null output",
            WinOSAltSelectProducerRootPage(&arena, NULL) ==
                EFI_INVALID_PARAMETER);
        CHECK("root validation rejects null arena",
            WinOSAltValidateProducerRootPage(NULL, &root) ==
                EFI_INVALID_PARAMETER);
        CHECK("root validation rejects null record",
            WinOSAltValidateProducerRootPage(&arena, NULL) ==
                EFI_INVALID_PARAMETER);
    }


    /*
     * Protocol-v3 metadata is backed by three dedicated, identity-addressed
     * page allocations. The map allocation is sized from its exact v3 stride.
     */
    {
        WINOS_ALT_V3_METADATA_ALLOCATION boot_info = {
            0x01000000ULL, 0x01000000ULL, 1
        };
        WINOS_ALT_V3_METADATA_ALLOCATION memory_map = {
            0x01001000ULL, 0x01001000ULL, 1
        };
        WINOS_ALT_V3_METADATA_ALLOCATION architecture = {
            0x01002000ULL, 0x01002000ULL, 1
        };

        status = WinOSAltValidateV3MetadataLayout(
            &boot_info, &memory_map, &architecture, 8,
            0x0000800000000000ULL);
        CHECK("v3 metadata accepts exact isolated allocations",
            status == EFI_SUCCESS);

        boot_info.VirtualBase += TEST_PAGE_SIZE;
        CHECK("v3 metadata rejects non-identity boot-info",
            WinOSAltValidateV3MetadataLayout(
                &boot_info, &memory_map, &architecture, 8,
                0x0000800000000000ULL) == EFI_COMPROMISED_DATA);
        boot_info.VirtualBase = boot_info.PhysicalBase;

        memory_map.PhysicalBase = boot_info.PhysicalBase;
        memory_map.VirtualBase = memory_map.PhysicalBase;
        CHECK("v3 metadata rejects shared backing page",
            WinOSAltValidateV3MetadataLayout(
                &boot_info, &memory_map, &architecture, 8,
                0x0000800000000000ULL) == EFI_COMPROMISED_DATA);
        memory_map.PhysicalBase = 0x01001000ULL;
        memory_map.VirtualBase = memory_map.PhysicalBase;

        architecture.PhysicalBase += 1;
        architecture.VirtualBase += 1;
        CHECK("v3 metadata rejects unaligned architecture state",
            WinOSAltValidateV3MetadataLayout(
                &boot_info, &memory_map, &architecture, 8,
                0x0000800000000000ULL) == EFI_COMPROMISED_DATA);
        architecture.PhysicalBase = 0x01002000ULL;
        architecture.VirtualBase = architecture.PhysicalBase;

        memory_map.AllocationPages = 2;
        CHECK("v3 metadata rejects excess map allocation pages",
            WinOSAltValidateV3MetadataLayout(
                &boot_info, &memory_map, &architecture, 8,
                0x0000800000000000ULL) == EFI_COMPROMISED_DATA);
        memory_map.AllocationPages = 1;

        CHECK("v3 metadata rejects physical-limit overrun",
            WinOSAltValidateV3MetadataLayout(
                &boot_info, &memory_map, &architecture, 8,
                0x01002000ULL) == EFI_COMPROMISED_DATA);
        CHECK("v3 metadata rejects map-size multiplication overflow",
            WinOSAltValidateV3MetadataLayout(
                &boot_info, &memory_map, &architecture,
                (~0ULL / sizeof(WINOS_MEMORY_REGION)) + 1ULL,
                0x0000800000000000ULL) == EFI_COMPROMISED_DATA);
        CHECK("v3 metadata rejects zero map count",
            WinOSAltValidateV3MetadataLayout(
                &boot_info, &memory_map, &architecture, 0,
                0x0000800000000000ULL) == EFI_INVALID_PARAMETER);
        CHECK("v3 metadata rejects null allocations",
            WinOSAltValidateV3MetadataLayout(
                NULL, &memory_map, &architecture, 8,
                0x0000800000000000ULL) == EFI_INVALID_PARAMETER);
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
