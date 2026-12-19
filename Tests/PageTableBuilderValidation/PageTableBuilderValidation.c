#include <stdio.h>
#include <stdint.h>
#include <string.h>

#include "PageTableVerifier.h"

#define TEST_PAGE_COUNT 8U
#define CHECK(Name, Expression) do { \
    if (Expression) { ++passed; printf("PASS: %s\n", Name); } \
    else { ++failed; printf("FAIL: %s\n", Name); } \
} while (0)

__declspec(align(4096)) static UINT8 g_arena_memory[3 * 4096];
__declspec(align(4096)) static UINT8 g_external_memory[TEST_PAGE_COUNT * 4096];

static unsigned passed;
static unsigned failed;

int main(void)
{
    WINOS_ALT_BOOTSTRAP_ARENA arena;
    WINOS_ALT_BOOTSTRAP_ROOT_PAGE root;
    WINOS_ALT_X64_EXTERNAL_TABLE_PAGE pages[TEST_PAGE_COUNT];
    WINOS_ALT_X64_EXTERNAL_TABLE_STORE store;
    WINOS_ALT_X64_MAPPING_RANGE range;
    WINOS_ALT_X64_PAGE_TABLE_BUILD_REQUEST request;
    WINOS_ALT_X64_PAGE_TABLE_BUILD_RESULT result;
    WINOS_ALT_X64_PAGE_TABLE_VERIFY_REQUEST verify_request;
    WINOS_ALT_X64_FORBIDDEN_RANGE guard_range;
    UINT8 ownership_bitmap[1];
    UINT64* root_table;
    UINT64* pdpt;
    UINT64* pd;
    UINT64* pt;
    UINTN i;
    EFI_STATUS status;

    memset(g_arena_memory, 0, sizeof(g_arena_memory));
    memset(g_external_memory, 0, sizeof(g_external_memory));
    memset(&arena, 0, sizeof(arena));
    memset(&root, 0, sizeof(root));
    memset(&request, 0, sizeof(request));
    memset(&result, 0xA5, sizeof(result));

    arena.PhysicalBase = (EFI_PHYSICAL_ADDRESS)(UINTN)g_arena_memory;
    arena.AllocationPages = 3;
    arena.Plan.BitmapSize = 4096;
    arena.Plan.BitmapBackingSize = 4096;
    arena.Plan.PageTablePoolOffset = 4096;
    arena.Plan.PageTablePoolSize = 2 * 4096;
    arena.Plan.TotalSize = 3 * 4096;
    arena.Plan.TotalPages = 3;

    status = WinOSAltSelectProducerRootPage(&arena, &root);
    CHECK("root-page-selected", !EFI_ERROR(status));
    CHECK("root-is-pool-page-zero",
        root.RootPhysicalAddress ==
            arena.PhysicalBase + arena.Plan.PageTablePoolOffset);

    for (i = 0; i < TEST_PAGE_COUNT; ++i) {
        pages[i].PhysicalAddress =
            (EFI_PHYSICAL_ADDRESS)(UINTN)(g_external_memory + i * 4096);
        pages[i].VirtualAddress =
            (EFI_VIRTUAL_ADDRESS)(UINTN)(g_external_memory + i * 4096);
    }

    range.VirtualBase = 0x400000;
    range.PhysicalBase = 0x200000;
    range.Length = 4096;
    range.LeafFlags = WINOS_ALT_X64_PTE_PRESENT |
        WINOS_ALT_X64_PTE_WRITABLE | WINOS_ALT_X64_PTE_NX;

    store.Pages = pages;
    store.PageCount = TEST_PAGE_COUNT;

    request.Arena = &arena;
    request.Root = &root;
    request.MappingRanges = &range;
    request.MappingRangeCount = 1;
    request.PhysicalAddressLimitExclusive = 1ULL << 48;
    request.RecursiveIndex = WINOS_ALT_X64_RECURSIVE_INDEX;
    request.ExternalStore = &store;

    CHECK("builder-accepts-valid-plan",
        WinOSAltBuildPageTableHierarchy(&request, &result) ==
            WINOS_ALT_X64_BUILD_OK);
    CHECK("builder-consumes-exact-required-pages",
        result.ExternalPagesConsumed == 3 &&
        result.ExternalPagesReservedUnused == 5);
    CHECK("builder-reports-recursive-slot",
        result.RecursiveIndex == WINOS_ALT_X64_RECURSIVE_INDEX);

    root_table = (UINT64*)(UINTN)root.RootVirtualAddress;
    pdpt = (UINT64*)(UINTN)pages[0].VirtualAddress;
    pd = (UINT64*)(UINTN)pages[1].VirtualAddress;
    pt = (UINT64*)(UINTN)pages[2].VirtualAddress;

    CHECK("root-publishes-pdpt-after-construction",
        root_table[0] == ((UINT64)pages[0].PhysicalAddress | 3ULL));
    CHECK("pdpt-publishes-pd",
        pdpt[0] == ((UINT64)pages[1].PhysicalAddress | 3ULL));
    CHECK("pd-publishes-pt",
        pd[2] == ((UINT64)pages[2].PhysicalAddress | 3ULL));
    CHECK("pt-leaf-has-exact-physical-address-and-flags",
        pt[0] == (0x200000ULL | range.LeafFlags));
    CHECK("recursive-entry-points-to-root-nx",
        root_table[WINOS_ALT_X64_RECURSIVE_INDEX] ==
            ((UINT64)root.RootPhysicalAddress | 3ULL |
                WINOS_ALT_X64_PTE_NX));

    memset(&verify_request, 0, sizeof(verify_request));
    guard_range.VirtualBase = 0x401000;
    guard_range.Length = 4096;
    verify_request.BuildRequest = &request;
    verify_request.BuildResult = &result;
    verify_request.ForbiddenRanges = &guard_range;
    verify_request.ForbiddenRangeCount = 1;
    verify_request.OwnershipBitmap = ownership_bitmap;
    verify_request.OwnershipBitmapSize = sizeof(ownership_bitmap);
    CHECK("independent-verifier-accepts-built-hierarchy",
        WinOSAltVerifyPageTableHierarchy(&verify_request) ==
            WINOS_ALT_X64_VERIFY_OK);

    verify_request.OwnershipBitmapSize = 0;
    CHECK("verifier-rejects-insufficient-ownership-workspace",
        WinOSAltVerifyPageTableHierarchy(&verify_request) ==
            WINOS_ALT_X64_VERIFY_INVALID_ARGUMENT);
    verify_request.OwnershipBitmapSize = sizeof(ownership_bitmap);

    pt[0] = 0;
    CHECK("verifier-rejects-missing-leaf",
        WinOSAltVerifyPageTableHierarchy(&verify_request) ==
            WINOS_ALT_X64_VERIFY_MISSING_MAPPING);
    pt[0] = 0x200000ULL | range.LeafFlags;

    pt[0] = 0x201000ULL | range.LeafFlags;
    CHECK("verifier-rejects-wrong-physical-translation",
        WinOSAltVerifyPageTableHierarchy(&verify_request) ==
            WINOS_ALT_X64_VERIFY_UNEXPECTED_MAPPING);
    pt[0] = 0x200000ULL | range.LeafFlags;

    pt[0] = 0x200000ULL |
        (range.LeafFlags & ~WINOS_ALT_X64_PTE_NX);
    CHECK("verifier-rejects-leaf-permission-mismatch",
        WinOSAltVerifyPageTableHierarchy(&verify_request) ==
            WINOS_ALT_X64_VERIFY_PERMISSION_MISMATCH);
    pt[0] = 0x200000ULL | range.LeafFlags;

    root_table[0] |= WINOS_ALT_X64_PTE_USER;
    CHECK("verifier-rejects-user-parent-permission",
        WinOSAltVerifyPageTableHierarchy(&verify_request) ==
            WINOS_ALT_X64_VERIFY_INVALID_HIERARCHY);
    root_table[0] &= ~WINOS_ALT_X64_PTE_USER;

    pdpt[0] |= WINOS_ALT_X64_PTE_PAT;
    CHECK("verifier-rejects-large-page-parent-entry",
        WinOSAltVerifyPageTableHierarchy(&verify_request) ==
            WINOS_ALT_X64_VERIFY_INVALID_HIERARCHY);
    pdpt[0] &= ~WINOS_ALT_X64_PTE_PAT;

    pdpt[1] = (UINT64)pages[1].PhysicalAddress | 3ULL;
    CHECK("verifier-rejects-duplicate-table-ownership",
        WinOSAltVerifyPageTableHierarchy(&verify_request) ==
            WINOS_ALT_X64_VERIFY_INVALID_HIERARCHY);
    pdpt[1] = 0;

    root_table[1] = 0x300000ULL | 3ULL;
    CHECK("verifier-rejects-unowned-table-reference",
        WinOSAltVerifyPageTableHierarchy(&verify_request) ==
            WINOS_ALT_X64_VERIFY_INVALID_HIERARCHY);
    root_table[1] = 0;

    root_table[WINOS_ALT_X64_RECURSIVE_INDEX] = 0;
    CHECK("verifier-rejects-invalid-recursive-entry",
        WinOSAltVerifyPageTableHierarchy(&verify_request) ==
            WINOS_ALT_X64_VERIFY_INVALID_HIERARCHY);
    root_table[WINOS_ALT_X64_RECURSIVE_INDEX] =
        (UINT64)root.RootPhysicalAddress | 3ULL;
    CHECK("verifier-rejects-executable-recursive-alias",
        WinOSAltVerifyPageTableHierarchy(&verify_request) ==
            WINOS_ALT_X64_VERIFY_INVALID_HIERARCHY);
    root_table[WINOS_ALT_X64_RECURSIVE_INDEX] |= WINOS_ALT_X64_PTE_NX;

    result.ExternalPagesConsumed++;
    CHECK("verifier-rejects-corrupt-build-accounting",
        WinOSAltVerifyPageTableHierarchy(&verify_request) ==
            WINOS_ALT_X64_VERIFY_INVALID_OWNERSHIP);
    result.ExternalPagesConsumed--;

    pt[1] = 0x201000ULL | range.LeafFlags;
    CHECK("independent-verifier-rejects-guard-mapping",
        WinOSAltVerifyPageTableHierarchy(&verify_request) ==
            WINOS_ALT_X64_VERIFY_GUARD_MAPPED);
    pt[1] = 0;
    CHECK("independent-verifier-rechecks-clean-hierarchy",
        WinOSAltVerifyPageTableHierarchy(&verify_request) ==
            WINOS_ALT_X64_VERIFY_OK);

    /* A bad capacity must be rejected before touching either root or store. */
    memset(g_arena_memory + 4096, 0, 4096);
    memset(g_external_memory, 0xA5, sizeof(g_external_memory));
    store.PageCount = TEST_PAGE_COUNT - 2;
    CHECK("capacity-mismatch-rejected",
        WinOSAltBuildPageTableHierarchy(&request, &result) ==
            WINOS_ALT_X64_BUILD_EXTERNAL_CAPACITY_MISMATCH);
    CHECK("capacity-failure-leaves-root-untouched",
        ((UINT64*)(UINTN)root.RootVirtualAddress)[0] == 0 &&
        ((UINT64*)(UINTN)root.RootVirtualAddress)[509] == 0);
    CHECK("capacity-failure-leaves-external-store-untouched",
        g_external_memory[0] == 0xA5 &&
        g_external_memory[sizeof(g_external_memory) - 1] == 0xA5);

    printf("Results: %u passed, %u failed\n", passed, failed);
    return failed == 0 ? 0 : 1;
}
