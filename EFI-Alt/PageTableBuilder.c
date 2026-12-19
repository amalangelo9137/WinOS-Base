#include "PageTableBuilder.h"

#define WINOS_ALT_X64_ENTRY_ADDRESS_MASK 0x000FFFFFFFFFF000ULL
#define WINOS_ALT_X64_LOWER_CANONICAL_LIMIT 0x0000800000000000ULL
#define WINOS_ALT_X64_PARENT_FLAGS \
    (WINOS_ALT_X64_PTE_PRESENT | WINOS_ALT_X64_PTE_WRITABLE)

static VOID WinOSAltZeroPage(VOID* Page)
{
    volatile UINT8* bytes = (volatile UINT8*)Page;
    UINTN remaining = (UINTN)WINOS_ALT_X64_PAGE_SIZE;

    while (remaining != 0) {
        *bytes++ = 0;
        --remaining;
    }
}

static BOOLEAN WinOSAltRangeOverlaps(
    UINT64 ABase,
    UINT64 ALength,
    UINT64 BBase,
    UINT64 BLength)
{
    UINT64 a_end;
    UINT64 b_end;

    if (ALength == 0 || BLength == 0 ||
        ABase > (~0ULL - ALength) ||
        BBase > (~0ULL - BLength))
        return TRUE;

    a_end = ABase + ALength;
    b_end = BBase + BLength;
    return ABase < b_end && BBase < a_end;
}

static BOOLEAN WinOSAltIsZeroPage(const VOID* Page)
{
    const volatile UINT64* entries = (const volatile UINT64*)Page;
    UINTN index;

    for (index = 0; index < 512; ++index) {
        if (entries[index] != 0)
            return FALSE;
    }

    return TRUE;
}

static WINOS_ALT_X64_BUILD_STATUS WinOSAltValidateExternalStore(
    const WINOS_ALT_X64_PAGE_TABLE_BUILD_REQUEST* Request,
    const WINOS_ALT_X64_TABLE_BUDGET* Budget)
{
    const WINOS_ALT_X64_EXTERNAL_TABLE_STORE* store;
    UINT64 arena_end;
    UINT64 arena_base;
    UINT64 previous = 0;
    UINT64 index;

    store = Request->ExternalStore;
    if (store == NULL || store->Pages == NULL ||
        store->PageCount != Budget->ExternalCapacityPages)
        return WINOS_ALT_X64_BUILD_EXTERNAL_CAPACITY_MISMATCH;

    if (Request->Arena->AllocationPages == 0 ||
        (UINT64)Request->Arena->AllocationPages >
            (~0ULL / WINOS_ALT_X64_PAGE_SIZE))
        return WINOS_ALT_X64_BUILD_INVALID_ROOT;

    arena_base = (UINT64)Request->Arena->PhysicalBase;
    arena_end = arena_base +
        (UINT64)Request->Arena->AllocationPages * WINOS_ALT_X64_PAGE_SIZE;
    if (arena_end < arena_base)
        return WINOS_ALT_X64_BUILD_INVALID_ROOT;

    for (index = 0; index < store->PageCount; ++index) {
        const WINOS_ALT_X64_EXTERNAL_TABLE_PAGE* page =
            &store->Pages[index];
        UINT64 physical = (UINT64)page->PhysicalAddress;

        if (physical == 0 ||
            (physical & (WINOS_ALT_X64_PAGE_SIZE - 1ULL)) != 0 ||
            page->VirtualAddress != (EFI_VIRTUAL_ADDRESS)physical ||
            physical > Request->PhysicalAddressLimitExclusive -
                WINOS_ALT_X64_PAGE_SIZE ||
            physical > WINOS_ALT_X64_LOWER_CANONICAL_LIMIT -
                WINOS_ALT_X64_PAGE_SIZE)
            return WINOS_ALT_X64_BUILD_INVALID_EXTERNAL_PAGE;

        /* Strict ordering proves uniqueness without quadratic comparisons. */
        if (index != 0 && physical <= previous)
            return WINOS_ALT_X64_BUILD_INVALID_EXTERNAL_PAGE;
        previous = physical;

        if (physical < arena_end &&
            arena_base < physical + WINOS_ALT_X64_PAGE_SIZE)
            return WINOS_ALT_X64_BUILD_EXTERNAL_PAGE_OVERLAP;
    }

    return WINOS_ALT_X64_BUILD_OK;
}

static UINT64* WinOSAltTablePointer(EFI_VIRTUAL_ADDRESS Address)
{
    return (UINT64*)(UINTN)Address;
}

static EFI_PHYSICAL_ADDRESS WinOSAltAllocateTablePage(
    const WINOS_ALT_X64_PAGE_TABLE_BUILD_REQUEST* Request,
    UINT64* NextPage)
{
    EFI_PHYSICAL_ADDRESS physical;

    if (*NextPage >= Request->ExternalStore->PageCount)
        return 0;

    physical = Request->ExternalStore->Pages[*NextPage].PhysicalAddress;
    ++(*NextPage);
    return physical;
}

WINOS_ALT_X64_BUILD_STATUS WinOSAltBuildPageTableHierarchy(
    const WINOS_ALT_X64_PAGE_TABLE_BUILD_REQUEST* Request,
    WINOS_ALT_X64_PAGE_TABLE_BUILD_RESULT* Result)
{
    WINOS_ALT_X64_TABLE_BUDGET budget;
    WINOS_ALT_X64_PAGE_TABLE_BUILD_RESULT result;
    EFI_PHYSICAL_ADDRESS root_children[512] = { 0 };
    UINT64 next_external_page = 0;
    UINT64 range_index;
    UINT64* root;
    WINOS_ALT_X64_PLAN_STATUS plan_status;
    WINOS_ALT_X64_BUILD_STATUS build_status;

    if (Request == NULL || Result == NULL ||
        Request->Arena == NULL || Request->Root == NULL ||
        Request->MappingRanges == NULL ||
        Request->MappingRangeCount == 0 ||
        Request->PhysicalAddressLimitExclusive <
            WINOS_ALT_X64_PAGE_SIZE ||
        Request->RecursiveIndex != WINOS_ALT_X64_RECURSIVE_INDEX ||
        Request->ExternalStore == NULL)
        return WINOS_ALT_X64_BUILD_INVALID_ARGUMENT;

    if (EFI_ERROR(WinOSAltValidateProducerRootPage(
            Request->Arena, Request->Root)))
        return WINOS_ALT_X64_BUILD_INVALID_ROOT;

    plan_status = WinOSAltX64AnalyzeMappingPlan(
        Request->MappingRanges,
        Request->MappingRangeCount,
        Request->PhysicalAddressLimitExclusive,
        Request->RecursiveIndex,
        &budget);
    if (plan_status != WINOS_ALT_X64_PLAN_OK)
        return WINOS_ALT_X64_BUILD_INVALID_MAPPING_PLAN;

    if (budget.RootPagesRequired != 1 ||
        budget.ExternalPagesRequired == 0 ||
        budget.ExternalCapacityPages < budget.ExternalPagesRequired)
        return WINOS_ALT_X64_BUILD_INTERNAL_FAILURE;

    if (Request->ExternalStore == NULL ||
        Request->ExternalStore->PageCount < budget.ExternalPagesRequired ||
        Request->ExternalStore->PageCount - budget.ExternalPagesRequired <
            ((budget.ExternalPagesRequired + 3ULL) / 4ULL > 4ULL
                ? (budget.ExternalPagesRequired + 3ULL) / 4ULL : 4ULL))
        return WINOS_ALT_X64_BUILD_EXTERNAL_CAPACITY_MISMATCH;

    budget.ExternalReservePages =
        Request->ExternalStore->PageCount - budget.ExternalPagesRequired;
    budget.ExternalCapacityPages = Request->ExternalStore->PageCount;

    build_status = WinOSAltValidateExternalStore(Request, &budget);
    if (build_status != WINOS_ALT_X64_BUILD_OK)
        return build_status;

    root = WinOSAltTablePointer(Request->Root->RootVirtualAddress);
    if (!WinOSAltIsZeroPage(root))
        return WINOS_ALT_X64_BUILD_INVALID_ROOT;

    /*
     * All inputs and ownership are now preflighted. Clear the complete
     * external capacity, including reserve pages, before constructing links.
     * The PML4 remains untouched until every child table is complete.
     */
    for (range_index = 0;
         range_index < Request->ExternalStore->PageCount;
         ++range_index) {
        WinOSAltZeroPage(WinOSAltTablePointer(
            Request->ExternalStore->Pages[range_index].VirtualAddress));
    }

    for (range_index = 0;
         range_index < Request->MappingRangeCount;
         ++range_index) {
        const WINOS_ALT_X64_MAPPING_RANGE* range =
            &Request->MappingRanges[range_index];
        UINT64 offset;

        for (offset = 0; offset < range->Length;
             offset += WINOS_ALT_X64_PAGE_SIZE) {
            const UINT64 virtual_address = range->VirtualBase + offset;
            const UINT64 physical_address = range->PhysicalBase + offset;
            const UINT32 pml4_index =
                (UINT32)((virtual_address >> 39) & 0x1FFULL);
            const UINT32 pdpt_index =
                (UINT32)((virtual_address >> 30) & 0x1FFULL);
            const UINT32 pd_index =
                (UINT32)((virtual_address >> 21) & 0x1FFULL);
            const UINT32 pt_index =
                (UINT32)((virtual_address >> 12) & 0x1FFULL);
            UINT64* pdpt;
            UINT64* pd;
            UINT64* pt;
            EFI_PHYSICAL_ADDRESS child;

            if (root_children[pml4_index] == 0) {
                child = WinOSAltAllocateTablePage(
                    Request, &next_external_page);
                if (child == 0)
                    return WINOS_ALT_X64_BUILD_INTERNAL_FAILURE;
                root_children[pml4_index] = child;
            }

            pdpt = WinOSAltTablePointer(
                (EFI_VIRTUAL_ADDRESS)root_children[pml4_index]);
            if (pdpt[pdpt_index] == 0) {
                child = WinOSAltAllocateTablePage(
                    Request, &next_external_page);
                if (child == 0)
                    return WINOS_ALT_X64_BUILD_INTERNAL_FAILURE;
                pdpt[pdpt_index] = (UINT64)child | WINOS_ALT_X64_PARENT_FLAGS;
            }

            pd = WinOSAltTablePointer(
                (EFI_VIRTUAL_ADDRESS)(pdpt[pdpt_index] &
                    WINOS_ALT_X64_ENTRY_ADDRESS_MASK));
            if (pd[ pd_index ] == 0) {
                child = WinOSAltAllocateTablePage(
                    Request, &next_external_page);
                if (child == 0)
                    return WINOS_ALT_X64_BUILD_INTERNAL_FAILURE;
                pd[pd_index] = (UINT64)child | WINOS_ALT_X64_PARENT_FLAGS;
            }

            pt = WinOSAltTablePointer(
                (EFI_VIRTUAL_ADDRESS)(pd[pd_index] &
                    WINOS_ALT_X64_ENTRY_ADDRESS_MASK));
            {
                const UINT64 leaf =
                    physical_address | range->LeafFlags;
                if (pt[pt_index] != 0 && pt[pt_index] != leaf)
                    return WINOS_ALT_X64_BUILD_INTERNAL_FAILURE;
                pt[pt_index] = leaf;
            }
        }
    }

    if (next_external_page != budget.ExternalPagesRequired)
        return WINOS_ALT_X64_BUILD_INTERNAL_FAILURE;

    /*
     * Publish the root only after all non-root tables have been populated.
     * There are no fallible operations after this point.
     */
    for (range_index = 0; range_index < 512; ++range_index) {
        if (root_children[range_index] != 0) {
            root[range_index] =
                (UINT64)root_children[range_index] |
                WINOS_ALT_X64_PARENT_FLAGS;
        }
    }

    root[Request->RecursiveIndex] =
        (UINT64)Request->Root->RootPhysicalAddress |
        WINOS_ALT_X64_PARENT_FLAGS |
        WINOS_ALT_X64_PTE_NX;

    result.Budget = budget;
    result.ExternalPagesConsumed = next_external_page;
    result.ExternalPagesReservedUnused =
        budget.ExternalCapacityPages - next_external_page;
    result.RecursiveIndex = Request->RecursiveIndex;
    *Result = result;

    return WINOS_ALT_X64_BUILD_OK;
}
