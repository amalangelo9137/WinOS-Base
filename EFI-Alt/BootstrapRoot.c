#include "BootstrapRoot.h"

#define WINOS_ALT_ROOT_PAGE_SIZE 4096ULL
#define WINOS_ALT_ROOT_PAGE_MASK (WINOS_ALT_ROOT_PAGE_SIZE - 1ULL)
#define WINOS_ALT_ROOT_LOWER_CANONICAL_LIMIT 0x0000800000000000ULL

static VOID WinOSAltClearRootRecord(
    WINOS_ALT_BOOTSTRAP_ROOT_PAGE* Root)
{
    volatile UINT8* bytes = (volatile UINT8*)Root;
    UINTN remaining = sizeof(*Root);

    while (remaining != 0) {
        *bytes++ = 0;
        --remaining;
    }
}

static EFI_STATUS WinOSAltGetPoolBounds(
    const WINOS_ALT_BOOTSTRAP_ARENA* Arena,
    EFI_PHYSICAL_ADDRESS* PoolBase,
    UINT64* PoolSize,
    UINT64* PoolPages)
{
    const WINOS_ALT_BOOTSTRAP_ARENA_PLAN* plan;
    UINT64 bitmap_backing;
    UINT64 expected_total;
    UINT64 arena_end;

    if (Arena == NULL || PoolBase == NULL ||
        PoolSize == NULL || PoolPages == NULL)
        return EFI_INVALID_PARAMETER;

    plan = &Arena->Plan;
    if (Arena->AllocationPages == 0 || plan->BitmapSize == 0 ||
        plan->PageTablePoolSize == 0 || plan->BitmapOffset != 0 ||
        (Arena->PhysicalBase & WINOS_ALT_ROOT_PAGE_MASK) != 0 ||
        (plan->PageTablePoolOffset & WINOS_ALT_ROOT_PAGE_MASK) != 0 ||
        (plan->PageTablePoolSize & WINOS_ALT_ROOT_PAGE_MASK) != 0 ||
        (plan->TotalSize & WINOS_ALT_ROOT_PAGE_MASK) != 0)
        return EFI_COMPROMISED_DATA;

    if (plan->BitmapSize >
        (~0ULL - WINOS_ALT_ROOT_PAGE_MASK))
        return EFI_COMPROMISED_DATA;

    bitmap_backing =
        (plan->BitmapSize + WINOS_ALT_ROOT_PAGE_MASK) &
        ~WINOS_ALT_ROOT_PAGE_MASK;

    if (plan->BitmapBackingSize != bitmap_backing ||
        plan->PageTablePoolOffset != bitmap_backing ||
        plan->PageTablePoolOffset > (~0ULL - plan->PageTablePoolSize))
        return EFI_COMPROMISED_DATA;

    expected_total = plan->PageTablePoolOffset + plan->PageTablePoolSize;
    if (plan->TotalSize != expected_total ||
        plan->TotalPages != expected_total / WINOS_ALT_ROOT_PAGE_SIZE ||
        Arena->AllocationPages != plan->TotalPages ||
        plan->TotalPages > (~0ULL / WINOS_ALT_ROOT_PAGE_SIZE) ||
        expected_total != (UINT64)Arena->AllocationPages *
            WINOS_ALT_ROOT_PAGE_SIZE ||
        expected_total > (~0ULL - Arena->PhysicalBase))
        return EFI_COMPROMISED_DATA;

    arena_end = Arena->PhysicalBase + expected_total;
    if (arena_end > WINOS_ALT_ROOT_LOWER_CANONICAL_LIMIT ||
        plan->PageTablePoolSize / WINOS_ALT_ROOT_PAGE_SIZE == 0)
        return EFI_COMPROMISED_DATA;

    *PoolBase = Arena->PhysicalBase + plan->PageTablePoolOffset;
    *PoolSize = plan->PageTablePoolSize;
    *PoolPages = plan->PageTablePoolSize / WINOS_ALT_ROOT_PAGE_SIZE;
    return EFI_SUCCESS;
}

EFI_STATUS EFIAPI WinOSAltSelectProducerRootPage(
    const WINOS_ALT_BOOTSTRAP_ARENA* Arena,
    WINOS_ALT_BOOTSTRAP_ROOT_PAGE* Root)
{
    EFI_PHYSICAL_ADDRESS pool_base;
    UINT64 pool_size;
    UINT64 pool_pages;
    EFI_STATUS status;

    if (Root == NULL)
        return EFI_INVALID_PARAMETER;

    WinOSAltClearRootRecord(Root);
    status = WinOSAltGetPoolBounds(
        Arena, &pool_base, &pool_size, &pool_pages);
    if (EFI_ERROR(status))
        return status;

    /* Page zero is reserved deterministically for the producer root. */
    Root->RootPhysicalAddress = pool_base;
    Root->RootVirtualAddress = (EFI_VIRTUAL_ADDRESS)pool_base;
    Root->PoolPhysicalBase = pool_base;
    Root->PoolSize = pool_size;
    Root->PoolPageCount = pool_pages;
    Root->RootPageIndex = 0;
    Root->Selected = TRUE;
    return EFI_SUCCESS;
}

EFI_STATUS EFIAPI WinOSAltValidateProducerRootPage(
    const WINOS_ALT_BOOTSTRAP_ARENA* Arena,
    const WINOS_ALT_BOOTSTRAP_ROOT_PAGE* Root)
{
    EFI_PHYSICAL_ADDRESS pool_base;
    UINT64 pool_size;
    UINT64 pool_pages;
    EFI_STATUS status;

    if (Arena == NULL || Root == NULL)
        return EFI_INVALID_PARAMETER;

    status = WinOSAltGetPoolBounds(
        Arena, &pool_base, &pool_size, &pool_pages);
    if (EFI_ERROR(status))
        return status;

    if (!Root->Selected || Root->RootPageIndex != 0 ||
        Root->RootPhysicalAddress != pool_base ||
        Root->RootVirtualAddress != (EFI_VIRTUAL_ADDRESS)pool_base ||
        Root->PoolPhysicalBase != pool_base ||
        Root->PoolSize != pool_size ||
        Root->PoolPageCount != pool_pages ||
        pool_size < WINOS_ALT_ROOT_PAGE_SIZE ||
        Root->RootPhysicalAddress > (~0ULL - WINOS_ALT_ROOT_PAGE_SIZE) ||
        Root->RootPhysicalAddress + WINOS_ALT_ROOT_PAGE_SIZE >
            pool_base + pool_size)
        return EFI_COMPROMISED_DATA;

    return EFI_SUCCESS;
}
