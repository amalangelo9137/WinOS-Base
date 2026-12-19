#include "PageTableVerifier.h"

#define VERIFY_ADDRESS_MASK 0x000FFFFFFFFFF000ULL
#define VERIFY_LOWER_LIMIT  0x0000800000000000ULL
#define VERIFY_PARENT_FLAGS (WINOS_ALT_X64_PTE_PRESENT | WINOS_ALT_X64_PTE_WRITABLE)
#define VERIFY_RECURSIVE_FLAGS (VERIFY_PARENT_FLAGS | WINOS_ALT_X64_PTE_NX)

static BOOLEAN VerifyAddNoOverflow(UINT64 A, UINT64 B, UINT64* End)
{
    if (A > (~0ULL - B))
        return FALSE;
    *End = A + B;
    return TRUE;
}

static BOOLEAN VerifyRangesOverlap(
    UINT64 ABase,
    UINT64 ALength,
    UINT64 BBase,
    UINT64 BLength)
{
    UINT64 a_end;
    UINT64 b_end;
    if (ALength == 0 || BLength == 0 ||
        !VerifyAddNoOverflow(ABase, ALength, &a_end) ||
        !VerifyAddNoOverflow(BBase, BLength, &b_end))
        return TRUE;
    return ABase < b_end && BBase < a_end;
}

static BOOLEAN VerifyExpectedPage(
    const WINOS_ALT_X64_PAGE_TABLE_BUILD_REQUEST* Build,
    UINT64 VirtualAddress,
    UINT64* PhysicalAddress,
    UINT64* LeafFlags)
{
    size_t i;
    for (i = 0; i < Build->MappingRangeCount; ++i) {
        const WINOS_ALT_X64_MAPPING_RANGE* r = &Build->MappingRanges[i];
        if (VirtualAddress >= r->VirtualBase &&
            VirtualAddress - r->VirtualBase < r->Length) {
            *PhysicalAddress = r->PhysicalBase +
                (VirtualAddress - r->VirtualBase);
            *LeafFlags = r->LeafFlags;
            return TRUE;
        }
    }
    return FALSE;
}

static INTN VerifyFindExternalPage(
    const WINOS_ALT_X64_EXTERNAL_TABLE_STORE* Store,
    UINT64 PhysicalAddress)
{
    UINT64 i;
    for (i = 0; i < Store->PageCount; ++i) {
        if ((UINT64)Store->Pages[i].PhysicalAddress == PhysicalAddress)
            return (INTN)i;
    }
    return -1;
}

static BOOLEAN VerifyClaimTablePage(
    const WINOS_ALT_X64_EXTERNAL_TABLE_STORE* Store,
    UINT64 PhysicalAddress,
    UINT8* UsedBitmap,
    UINT64 RequiredPages,
    UINT64** Table)
{
    INTN index = VerifyFindExternalPage(Store, PhysicalAddress);
    UINT64 page_index;
    UINT8 mask;
    if (index < 0 || (UINT64)index >= RequiredPages ||
        Store->Pages[index].VirtualAddress !=
            (EFI_VIRTUAL_ADDRESS)PhysicalAddress)
        return FALSE;
    page_index = (UINT64)index;
    mask = (UINT8)(1U << (page_index & 7ULL));
    if ((UsedBitmap[page_index >> 3] & mask) != 0)
        return FALSE;
    UsedBitmap[page_index >> 3] |= mask;
    *Table = (UINT64*)(UINTN)Store->Pages[index].VirtualAddress;
    return TRUE;
}

static BOOLEAN VerifyParentEntry(UINT64 Entry, UINT64* ChildPhysical)
{
    if ((Entry & VERIFY_ADDRESS_MASK) == 0 ||
        (Entry & ~VERIFY_ADDRESS_MASK) != VERIFY_PARENT_FLAGS)
        return FALSE;
    *ChildPhysical = Entry & VERIFY_ADDRESS_MASK;
    return TRUE;
}

static UINT64* VerifyResolveTable(
    const WINOS_ALT_X64_EXTERNAL_TABLE_STORE* Store,
    UINT64 PhysicalAddress)
{
    INTN index = VerifyFindExternalPage(Store, PhysicalAddress);
    if (index < 0)
        return NULL;
    return (UINT64*)(UINTN)Store->Pages[index].VirtualAddress;
}

static BOOLEAN VerifyForbidden(
    const WINOS_ALT_X64_FORBIDDEN_RANGE* Ranges,
    size_t Count,
    UINT64 Address)
{
    size_t i;
    for (i = 0; i < Count; ++i) {
        UINT64 end;
        if (!VerifyAddNoOverflow(Ranges[i].VirtualBase,
                Ranges[i].Length, &end))
            return TRUE;
        if (Address >= Ranges[i].VirtualBase && Address < end)
            return TRUE;
    }
    return FALSE;
}

WINOS_ALT_X64_VERIFY_STATUS WinOSAltVerifyPageTableHierarchy(
    const WINOS_ALT_X64_PAGE_TABLE_VERIFY_REQUEST* Request)
{
    const WINOS_ALT_X64_PAGE_TABLE_BUILD_REQUEST* build;
    const WINOS_ALT_X64_EXTERNAL_TABLE_STORE* store;
    WINOS_ALT_X64_TABLE_BUDGET budget;
    UINT8* used_bitmap;
    UINTN required_bitmap_size;
    UINT64* root;
    UINT64 referenced = 0;
    UINT64 actual_leaves = 0;
    UINT64 i, j, k, m;
    UINT64 arena_end;
    UINT64 bitmap_base;
    UINT64 bitmap_end;
    UINT64 previous = 0;

    if (Request == NULL || Request->BuildRequest == NULL ||
        Request->BuildResult == NULL)
        return WINOS_ALT_X64_VERIFY_INVALID_ARGUMENT;
    build = Request->BuildRequest;
    if (build->Arena == NULL || build->Root == NULL ||
        build->MappingRanges == NULL || build->MappingRangeCount == 0 ||
        build->ExternalStore == NULL ||
        (Request->ForbiddenRangeCount != 0 &&
            Request->ForbiddenRanges == NULL))
        return WINOS_ALT_X64_VERIFY_INVALID_ARGUMENT;

    if (WinOSAltX64AnalyzeMappingPlan(build->MappingRanges,
            build->MappingRangeCount,
            build->PhysicalAddressLimitExclusive,
            build->RecursiveIndex, &budget) != WINOS_ALT_X64_PLAN_OK)
        return WINOS_ALT_X64_VERIFY_INVALID_PLAN;

    store = build->ExternalStore;
    if (store->Pages == NULL ||
        store->PageCount < budget.ExternalPagesRequired ||
        store->PageCount - budget.ExternalPagesRequired <
            ((budget.ExternalPagesRequired + 3ULL) / 4ULL > 4ULL
                ? (budget.ExternalPagesRequired + 3ULL) / 4ULL : 4ULL))
        return WINOS_ALT_X64_VERIFY_INVALID_STORE;
    budget.ExternalReservePages =
        store->PageCount - budget.ExternalPagesRequired;
    budget.ExternalCapacityPages = store->PageCount;

    if (build->RecursiveIndex != WINOS_ALT_X64_RECURSIVE_INDEX ||
        Request->BuildResult->RecursiveIndex != build->RecursiveIndex ||
        Request->BuildResult->ExternalPagesConsumed !=
            budget.ExternalPagesRequired ||
        Request->BuildResult->ExternalPagesReservedUnused !=
            budget.ExternalCapacityPages - budget.ExternalPagesRequired ||
        Request->BuildResult->Budget.ExternalPagesRequired !=
            budget.ExternalPagesRequired ||
        Request->BuildResult->Budget.ExternalCapacityPages !=
            budget.ExternalCapacityPages)
        return WINOS_ALT_X64_VERIFY_INVALID_OWNERSHIP;

    if (EFI_ERROR(WinOSAltValidateProducerRootPage(build->Arena, build->Root)))
        return WINOS_ALT_X64_VERIFY_INVALID_ROOT;

    if (budget.ExternalPagesRequired > (UINT64)(~(UINTN)0) - 7ULL)
        return WINOS_ALT_X64_VERIFY_INVALID_STORE;

    required_bitmap_size =
        (UINTN)((budget.ExternalPagesRequired + 7ULL) / 8ULL);
    if (Request->OwnershipBitmap == NULL ||
        Request->OwnershipBitmapSize < required_bitmap_size)
        return WINOS_ALT_X64_VERIFY_INVALID_ARGUMENT;
    used_bitmap = Request->OwnershipBitmap;

    if (build->Arena->AllocationPages == 0 ||
        (UINT64)build->Arena->AllocationPages >
            (~0ULL / WINOS_ALT_X64_PAGE_SIZE))
        return WINOS_ALT_X64_VERIFY_INVALID_ROOT;
    if (!VerifyAddNoOverflow((UINT64)build->Arena->PhysicalBase,
            (UINT64)build->Arena->AllocationPages *
                WINOS_ALT_X64_PAGE_SIZE, &arena_end))
        return WINOS_ALT_X64_VERIFY_INVALID_ROOT;

    for (i = 0; i < store->PageCount; ++i) {
        UINT64 physical = (UINT64)store->Pages[i].PhysicalAddress;
        if (physical == 0 ||
            (physical & (WINOS_ALT_X64_PAGE_SIZE - 1ULL)) != 0 ||
            store->Pages[i].VirtualAddress != (EFI_VIRTUAL_ADDRESS)physical ||
            physical > build->PhysicalAddressLimitExclusive -
                WINOS_ALT_X64_PAGE_SIZE ||
            physical > VERIFY_LOWER_LIMIT - WINOS_ALT_X64_PAGE_SIZE ||
            (i != 0 && physical <= previous) ||
            (physical < arena_end &&
                (UINT64)build->Arena->PhysicalBase <
                    physical + WINOS_ALT_X64_PAGE_SIZE))
            return WINOS_ALT_X64_VERIFY_INVALID_STORE;
        previous = physical;
    }

    bitmap_base = (UINT64)(UINTN)used_bitmap;
    if (!VerifyAddNoOverflow(bitmap_base, required_bitmap_size, &bitmap_end) ||
        VerifyRangesOverlap(bitmap_base, required_bitmap_size,
            (UINT64)build->Arena->PhysicalBase,
            arena_end - (UINT64)build->Arena->PhysicalBase))
        return WINOS_ALT_X64_VERIFY_INVALID_ARGUMENT;
    for (i = 0; i < store->PageCount; ++i) {
        if (VerifyRangesOverlap(bitmap_base, required_bitmap_size,
                (UINT64)store->Pages[i].VirtualAddress,
                WINOS_ALT_X64_PAGE_SIZE))
            return WINOS_ALT_X64_VERIFY_INVALID_ARGUMENT;
    }
    for (i = 0; i < required_bitmap_size; ++i)
        used_bitmap[i] = 0;

    for (i = 0; i < Request->ForbiddenRangeCount; ++i) {
        UINT64 end;
        if (Request->ForbiddenRanges[i].Length == 0 ||
            (Request->ForbiddenRanges[i].VirtualBase & 0xFFFULL) != 0 ||
            (Request->ForbiddenRanges[i].Length & 0xFFFULL) != 0 ||
            !VerifyAddNoOverflow(Request->ForbiddenRanges[i].VirtualBase,
                Request->ForbiddenRanges[i].Length, &end))
            return WINOS_ALT_X64_VERIFY_INVALID_FORBIDDEN_RANGE;
        for (j = 0; j < build->MappingRangeCount; ++j) {
            UINT64 map_end;
            if (!VerifyAddNoOverflow(build->MappingRanges[j].VirtualBase,
                    build->MappingRanges[j].Length, &map_end))
                return WINOS_ALT_X64_VERIFY_INVALID_PLAN;
            if (Request->ForbiddenRanges[i].VirtualBase < map_end &&
                build->MappingRanges[j].VirtualBase < end)
                return WINOS_ALT_X64_VERIFY_INVALID_FORBIDDEN_RANGE;
        }
    }

    root = (UINT64*)(UINTN)build->Root->RootVirtualAddress;
    if (root[build->RecursiveIndex] !=
        ((UINT64)build->Root->RootPhysicalAddress | VERIFY_RECURSIVE_FLAGS))
        return WINOS_ALT_X64_VERIFY_INVALID_HIERARCHY;

    /* Independent full-tree traversal: every present leaf must be requested. */
    for (i = 0; i < 512; ++i) {
        UINT64* pdpt;
        UINT64 pdpt_phys;
        if (i == build->RecursiveIndex)
            continue;
        if (root[i] == 0)
            continue;
        if (!VerifyParentEntry(root[i], &pdpt_phys) ||
            !VerifyClaimTablePage(store, pdpt_phys, used_bitmap,
                budget.ExternalPagesRequired, &pdpt))
            return WINOS_ALT_X64_VERIFY_INVALID_HIERARCHY;
        ++referenced;

        for (j = 0; j < 512; ++j) {
            UINT64* pd;
            UINT64 pd_phys;
            UINT64 pdpt_entry = pdpt[j];
            if (pdpt_entry == 0)
                continue;
            if (!VerifyParentEntry(pdpt_entry, &pd_phys) ||
                !VerifyClaimTablePage(store, pd_phys, used_bitmap,
                    budget.ExternalPagesRequired, &pd))
                return WINOS_ALT_X64_VERIFY_INVALID_HIERARCHY;
            ++referenced;

            for (k = 0; k < 512; ++k) {
                UINT64* pt;
                UINT64 pt_phys;
                UINT64 pd_entry = pd[k];
                if (pd_entry == 0)
                    continue;
                if (!VerifyParentEntry(pd_entry, &pt_phys) ||
                    !VerifyClaimTablePage(store, pt_phys, used_bitmap,
                        budget.ExternalPagesRequired, &pt))
                    return WINOS_ALT_X64_VERIFY_INVALID_HIERARCHY;
                ++referenced;

                for (m = 0; m < 512; ++m) {
                    UINT64 leaf = pt[m];
                    UINT64 virtual_address =
                        (i << 39) | (j << 30) | (k << 21) | (m << 12);
                    UINT64 physical;
                    UINT64 flags;
                    if ((i & 0x100ULL) != 0)
                        virtual_address |= 0xFFFF000000000000ULL;
                    if (leaf == 0)
                        continue;
                    if ((leaf & WINOS_ALT_X64_PTE_PRESENT) == 0 ||
                        (leaf & ~(VERIFY_ADDRESS_MASK |
                            WINOS_ALT_X64_PTE_ALLOWED)) != 0)
                        return WINOS_ALT_X64_VERIFY_INVALID_HIERARCHY;
                    physical = leaf & VERIFY_ADDRESS_MASK;
                    flags = leaf & ~VERIFY_ADDRESS_MASK;
                    if (VerifyForbidden(Request->ForbiddenRanges,
                            Request->ForbiddenRangeCount, virtual_address))
                        return WINOS_ALT_X64_VERIFY_GUARD_MAPPED;
                    {
                        UINT64 expected_physical;
                        UINT64 expected_leaf_flags;
                        if (!VerifyExpectedPage(build, virtual_address,
                                &expected_physical, &expected_leaf_flags) ||
                            expected_physical != physical)
                            return WINOS_ALT_X64_VERIFY_UNEXPECTED_MAPPING;
                        if (expected_leaf_flags != flags)
                            return WINOS_ALT_X64_VERIFY_PERMISSION_MISMATCH;
                    }
                    ++actual_leaves;
                }
            }
        }
    }

    /* Every requested page must resolve to the exact physical page and flags. */
    for (i = 0; i < build->MappingRangeCount; ++i) {
        const WINOS_ALT_X64_MAPPING_RANGE* range = &build->MappingRanges[i];
        UINT64 offset;
        for (offset = 0; offset < range->Length;
             offset += WINOS_ALT_X64_PAGE_SIZE) {
            UINT64 va = range->VirtualBase + offset;
            UINT64 expected_phys;
            UINT64 expected_flags;
            UINT64 pml4_index = (va >> 39) & 0x1FFULL;
            UINT64 pdpt_index = (va >> 30) & 0x1FFULL;
            UINT64 pd_index = (va >> 21) & 0x1FFULL;
            UINT64 pt_index = (va >> 12) & 0x1FFULL;
            UINT64* pdpt;
            UINT64* pd;
            UINT64* pt;
            UINT64 child;
            if (!VerifyExpectedPage(build, va, &expected_phys, &expected_flags))
                return WINOS_ALT_X64_VERIFY_INVALID_PLAN;
            if (root[pml4_index] == 0 ||
                !VerifyParentEntry(root[pml4_index], &child))
                return WINOS_ALT_X64_VERIFY_MISSING_MAPPING;
            pdpt = VerifyResolveTable(store, child);
            if (pdpt == NULL)
                return WINOS_ALT_X64_VERIFY_INVALID_OWNERSHIP;
            if (pdpt[pdpt_index] == 0 ||
                !VerifyParentEntry(pdpt[pdpt_index], &child))
                return WINOS_ALT_X64_VERIFY_MISSING_MAPPING;
            pd = VerifyResolveTable(store, child);
            if (pd == NULL)
                return WINOS_ALT_X64_VERIFY_INVALID_OWNERSHIP;
            if (pd[pd_index] == 0 ||
                !VerifyParentEntry(pd[pd_index], &child))
                return WINOS_ALT_X64_VERIFY_MISSING_MAPPING;
            pt = VerifyResolveTable(store, child);
            if (pt == NULL)
                return WINOS_ALT_X64_VERIFY_INVALID_OWNERSHIP;
            if (pt[pt_index] != (expected_phys | expected_flags))
                return WINOS_ALT_X64_VERIFY_MISSING_MAPPING;
        }
    }

    if (referenced != budget.ExternalPagesRequired ||
        actual_leaves == 0)
        return WINOS_ALT_X64_VERIFY_INVALID_OWNERSHIP;
    for (i = 0; i < budget.ExternalPagesRequired; ++i) {
        if ((used_bitmap[i >> 3] & (UINT8)(1U << (i & 7ULL))) == 0)
            return WINOS_ALT_X64_VERIFY_INVALID_OWNERSHIP;
    }
    /* The builder clears the complete capacity; unused reserve must stay empty. */
    for (i = budget.ExternalPagesRequired; i < store->PageCount; ++i) {
        const volatile UINT64* page =
            (const volatile UINT64*)(UINTN)store->Pages[i].VirtualAddress;
        for (j = 0; j < 512; ++j) {
            if (page[j] != 0)
                return WINOS_ALT_X64_VERIFY_INVALID_OWNERSHIP;
        }
    }
    return WINOS_ALT_X64_VERIFY_OK;
}
