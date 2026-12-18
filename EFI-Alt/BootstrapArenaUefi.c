#include "BootstrapArenaUefi.h"

#define WINOS_ALT_ARENA_PAGE_SIZE       4096ULL
#define WINOS_ALT_ARENA_PAGE_MASK       (WINOS_ALT_ARENA_PAGE_SIZE - 1ULL)
#define WINOS_ALT_ARENA_LOWER_CANONICAL_LIMIT 0x0000800000000000ULL

static VOID WinOSAltClearBytes(volatile UINT8* Bytes, UINTN Length)
{
    while (Length != 0) {
        *Bytes++ = 0;
        --Length;
    }
}

static VOID WinOSAltClearArenaDescriptor(WINOS_ALT_BOOTSTRAP_ARENA* Arena)
{
    volatile UINT8* bytes = (volatile UINT8*)Arena;
    UINTN remaining = sizeof(*Arena);

    while (remaining != 0) {
        *bytes++ = 0;
        --remaining;
    }
}

static BOOLEAN WinOSAltValidateArenaPlan(
    const WINOS_ALT_BOOTSTRAP_ARENA_PLAN* Plan,
    UINTN* AllocationPages)
{
    UINT64 expected_bitmap_backing;
    UINT64 expected_total;
    UINT64 pages;

    if (Plan == NULL || AllocationPages == NULL ||
        Plan->BitmapSize == 0 || Plan->PageTablePoolSize == 0 ||
        Plan->BitmapOffset != 0 ||
        (Plan->PageTablePoolOffset & WINOS_ALT_ARENA_PAGE_MASK) != 0 ||
        (Plan->PageTablePoolSize & WINOS_ALT_ARENA_PAGE_MASK) != 0 ||
        (Plan->TotalSize & WINOS_ALT_ARENA_PAGE_MASK) != 0)
        return FALSE;

    if (Plan->BitmapSize > (~0ULL - WINOS_ALT_ARENA_PAGE_MASK))
        return FALSE;

    expected_bitmap_backing =
        (Plan->BitmapSize + WINOS_ALT_ARENA_PAGE_MASK) &
        ~WINOS_ALT_ARENA_PAGE_MASK;

    if (Plan->BitmapBackingSize != expected_bitmap_backing ||
        Plan->PageTablePoolOffset != expected_bitmap_backing ||
        Plan->BitmapSize > Plan->BitmapBackingSize ||
        Plan->PageTablePoolOffset > (~0ULL - Plan->PageTablePoolSize))
        return FALSE;

    expected_total = Plan->PageTablePoolOffset + Plan->PageTablePoolSize;
    if (Plan->TotalSize != expected_total ||
        Plan->TotalPages != expected_total / WINOS_ALT_ARENA_PAGE_SIZE)
        return FALSE;

    pages = Plan->TotalPages;
    if (pages == 0 || pages > (UINT64)(~(UINTN)0) ||
        expected_total > (UINT64)(~(UINTN)0))
        return FALSE;

    *AllocationPages = (UINTN)pages;
    return TRUE;
}

EFI_STATUS EFIAPI WinOSAltAllocateBootstrapArena(
    EFI_BOOT_SERVICES* BootServices,
    UINT64 PhysicalAddressLimitExclusive,
    const WINOS_ALT_BOOTSTRAP_ARENA_PLAN* Plan,
    WINOS_ALT_BOOTSTRAP_ARENA* Arena)
{
    EFI_PHYSICAL_ADDRESS address;
    EFI_STATUS status;
    UINTN pages;
    UINT64 allocation_size;
    UINT64 effective_limit;

    if (Arena == NULL)
        return EFI_INVALID_PARAMETER;

    WinOSAltClearArenaDescriptor(Arena);

    if (BootServices == NULL ||
        BootServices->AllocatePages == NULL ||
        BootServices->FreePages == NULL ||
        !WinOSAltValidateArenaPlan(Plan, &pages))
        return EFI_INVALID_PARAMETER;

    effective_limit = PhysicalAddressLimitExclusive;
    if (effective_limit > WINOS_ALT_ARENA_LOWER_CANONICAL_LIMIT)
        effective_limit = WINOS_ALT_ARENA_LOWER_CANONICAL_LIMIT;

    allocation_size = Plan->TotalSize;
    if (effective_limit == 0 || allocation_size > effective_limit)
        return EFI_OUT_OF_RESOURCES;

    /*
     * AllocateMaxAddress constrains the highest address of the complete
     * contiguous allocation. The physical limit is exclusive, so the
     * inclusive UEFI ceiling is effective_limit - 1.
     */
    address = effective_limit - 1ULL;
    status = BootServices->AllocatePages(
        AllocateMaxAddress, EfiLoaderData, pages, &address);
    if (EFI_ERROR(status))
        return status;

    if ((address & WINOS_ALT_ARENA_PAGE_MASK) != 0 ||
        address >= effective_limit ||
        allocation_size > effective_limit - address) {
        status = BootServices->FreePages(address, pages);
        if (EFI_ERROR(status)) {
            /*
             * Firmware returned an invalid allocation and rollback failed.
             * Preserve ownership metadata so the caller cannot mistake the
             * pages for released memory and may attempt explicit cleanup.
             */
            Arena->PhysicalBase = address;
            Arena->AllocationPages = pages;
            Arena->Plan = *Plan;
            return status;
        }
        return EFI_COMPROMISED_DATA;
    }

    /*
     * AllocatePages memory is accessed at its returned physical address
     * before ExitBootServices, under the firmware mapping assumption. The
     * alternate producer must later identity-map the arena explicitly.
     */
    WinOSAltClearBytes((volatile UINT8*)(UINTN)address, (UINTN)allocation_size);

    Arena->PhysicalBase = address;
    Arena->AllocationPages = pages;
    Arena->Plan = *Plan;
    return EFI_SUCCESS;
}

EFI_STATUS EFIAPI WinOSAltReleaseBootstrapArena(
    EFI_BOOT_SERVICES* BootServices,
    WINOS_ALT_BOOTSTRAP_ARENA* Arena)
{
    EFI_STATUS status;

    if (BootServices == NULL || BootServices->FreePages == NULL ||
        Arena == NULL || Arena->AllocationPages == 0 ||
        Arena->Plan.TotalSize == 0)
        return EFI_INVALID_PARAMETER;

    status = BootServices->FreePages(
        Arena->PhysicalBase, Arena->AllocationPages);
    if (!EFI_ERROR(status))
        WinOSAltClearArenaDescriptor(Arena);

    return status;
}


EFI_STATUS EFIAPI WinOSAltValidateBootstrapArenaMemoryMap(
    const VOID* MemoryMap,
    UINTN MemoryMapSize,
    UINTN DescriptorSize,
    const WINOS_ALT_BOOTSTRAP_ARENA* Arena)
{
    const UINT8* bytes = (const UINT8*)MemoryMap;
    UINT64 arena_end;
    UINT64 arena_size;
    UINTN descriptor_count;
    UINTN index;
    UINTN containing_count = 0;

    if (MemoryMap == NULL || Arena == NULL ||
        Arena->AllocationPages == 0 || Arena->Plan.TotalSize == 0 ||
        DescriptorSize < sizeof(EFI_MEMORY_DESCRIPTOR) ||
        (DescriptorSize % sizeof(UINT64)) != 0 ||
        (((UINTN)MemoryMap) & (sizeof(UINT64) - 1)) != 0 ||
        MemoryMapSize == 0 || MemoryMapSize % DescriptorSize != 0)
        return EFI_INVALID_PARAMETER;

    if ((Arena->PhysicalBase & WINOS_ALT_ARENA_PAGE_MASK) != 0 ||
        Arena->AllocationPages > (~0ULL / WINOS_ALT_ARENA_PAGE_SIZE))
        return EFI_COMPROMISED_DATA;

    arena_size = (UINT64)Arena->AllocationPages *
        WINOS_ALT_ARENA_PAGE_SIZE;
    if (arena_size != Arena->Plan.TotalSize ||
        Arena->AllocationPages != Arena->Plan.TotalPages ||
        arena_size > (~0ULL - Arena->PhysicalBase))
        return EFI_COMPROMISED_DATA;

    arena_end = Arena->PhysicalBase + arena_size;
    descriptor_count = MemoryMapSize / DescriptorSize;

    for (index = 0; index < descriptor_count; ++index) {
        const EFI_MEMORY_DESCRIPTOR* descriptor =
            (const EFI_MEMORY_DESCRIPTOR*)(bytes + index * DescriptorSize);
        UINT64 descriptor_size;
        UINT64 descriptor_end;
        UINT64 descriptor_start = descriptor->PhysicalStart;

        if (descriptor->NumberOfPages == 0 ||
            (descriptor_start & WINOS_ALT_ARENA_PAGE_MASK) != 0 ||
            descriptor->NumberOfPages >
                (~0ULL / WINOS_ALT_ARENA_PAGE_SIZE))
            return EFI_COMPROMISED_DATA;

        descriptor_size = descriptor->NumberOfPages *
            WINOS_ALT_ARENA_PAGE_SIZE;
        if (descriptor_size > (~0ULL - descriptor_start))
            return EFI_COMPROMISED_DATA;

        descriptor_end = descriptor_start + descriptor_size;

        if (descriptor_start < arena_end &&
            Arena->PhysicalBase < descriptor_end) {
            if (descriptor_start > Arena->PhysicalBase ||
                descriptor_end < arena_end ||
                descriptor->Type != EfiLoaderData)
                return EFI_COMPROMISED_DATA;

            ++containing_count;
            if (containing_count > 1)
                return EFI_COMPROMISED_DATA;
        }
    }

    return containing_count == 1 ? EFI_SUCCESS : EFI_NOT_FOUND;
}
