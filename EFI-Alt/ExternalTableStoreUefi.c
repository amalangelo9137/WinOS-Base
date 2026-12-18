#include "ExternalTableStoreUefi.h"

#define WINOS_ALT_STORE_PAGE_SIZE 4096ULL
#define WINOS_ALT_STORE_PAGE_MASK (WINOS_ALT_STORE_PAGE_SIZE - 1ULL)
#define WINOS_ALT_STORE_LOWER_CANONICAL_LIMIT 0x0000800000000000ULL

static VOID WinOSAltStoreClearBytes(volatile UINT8* Bytes, UINTN Length)
{
    while (Length != 0) {
        *Bytes++ = 0;
        --Length;
    }
}

static VOID WinOSAltStoreClearAllocation(
    WINOS_ALT_EXTERNAL_TABLE_STORE_ALLOCATION* Allocation)
{
    WinOSAltStoreClearBytes(
        (volatile UINT8*)Allocation, sizeof(*Allocation));
}

static BOOLEAN WinOSAltStoreAddNoOverflow(
    UINT64 Left,
    UINT64 Right,
    UINT64* Result)
{
    if (Result == NULL || Right > (~0ULL - Left))
        return FALSE;
    *Result = Left + Right;
    return TRUE;
}

static BOOLEAN WinOSAltStoreRangesOverlap(
    UINT64 FirstBase,
    UINT64 FirstSize,
    UINT64 SecondBase,
    UINT64 SecondSize)
{
    UINT64 first_end;
    UINT64 second_end;

    if (FirstSize == 0 || SecondSize == 0 ||
        !WinOSAltStoreAddNoOverflow(FirstBase, FirstSize, &first_end) ||
        !WinOSAltStoreAddNoOverflow(SecondBase, SecondSize, &second_end))
        return TRUE;

    return FirstBase < second_end && SecondBase < first_end;
}

static BOOLEAN WinOSAltStoreValidateArena(
    const WINOS_ALT_BOOTSTRAP_ARENA* Arena,
    UINT64 PhysicalLimitExclusive,
    UINT64* ArenaSize)
{
    UINT64 size;

    if (Arena == NULL || ArenaSize == NULL ||
        Arena->AllocationPages == 0 ||
        (Arena->PhysicalBase & WINOS_ALT_STORE_PAGE_MASK) != 0 ||
        Arena->AllocationPages >
            (~0ULL / WINOS_ALT_STORE_PAGE_SIZE))
        return FALSE;

    size = (UINT64)Arena->AllocationPages * WINOS_ALT_STORE_PAGE_SIZE;
    if (size != Arena->Plan.TotalSize ||
        Arena->AllocationPages != Arena->Plan.TotalPages ||
        Arena->PhysicalBase >= PhysicalLimitExclusive ||
        size > PhysicalLimitExclusive - Arena->PhysicalBase ||
        Arena->PhysicalBase >= WINOS_ALT_STORE_LOWER_CANONICAL_LIMIT ||
        size > WINOS_ALT_STORE_LOWER_CANONICAL_LIMIT -
            Arena->PhysicalBase)
        return FALSE;

    *ArenaSize = size;
    return TRUE;
}

static BOOLEAN WinOSAltStoreValidateBudget(
    const WINOS_ALT_X64_TABLE_BUDGET* Budget,
    UINTN InventoryCapacity,
    UINTN* AllocationPages,
    UINTN* InventoryBytes)
{
    UINT64 required;
    UINT64 reserve;
    UINT64 capacity;
    UINT64 minimum_reserve;
    UINT64 bytes;
    UINT64 non_root_sum;

    if (Budget == NULL || AllocationPages == NULL ||
        InventoryBytes == NULL)
        return FALSE;

    required = Budget->ExternalPagesRequired;
    reserve = Budget->ExternalReservePages;
    capacity = Budget->ExternalCapacityPages;

    if (required == 0 || reserve < 4 ||
        required > (~0ULL - 3ULL) ||
        Budget->RootPagesRequired != 1 ||
        Budget->PdptPagesRequired >
            (~0ULL - Budget->PdPagesRequired) ||
        Budget->PdptPagesRequired + Budget->PdPagesRequired >
            (~0ULL - Budget->PtPagesRequired))
        return FALSE;

    non_root_sum = Budget->PdptPagesRequired +
        Budget->PdPagesRequired + Budget->PtPagesRequired;
    if (non_root_sum != required)
        return FALSE;

    minimum_reserve = (required + 3ULL) / 4ULL;
    if (minimum_reserve < 4ULL)
        minimum_reserve = 4ULL;

    if (reserve < minimum_reserve ||
        required > (~0ULL - reserve) ||
        required + reserve != capacity ||
        capacity == 0 ||
        capacity > (UINT64)(~(UINTN)0) ||
        capacity > (UINT64)(~(UINTN)0) / sizeof(WINOS_ALT_X64_EXTERNAL_TABLE_PAGE))
        return FALSE;

    bytes = capacity * sizeof(WINOS_ALT_X64_EXTERNAL_TABLE_PAGE);
    if (bytes > (UINT64)(~(UINTN)0) ||
        capacity > (UINT64)InventoryCapacity)
        return FALSE;

    *AllocationPages = (UINTN)capacity;
    *InventoryBytes = (UINTN)bytes;
    return TRUE;
}

static BOOLEAN WinOSAltStoreValidateInventory(
    const WINOS_ALT_EXTERNAL_TABLE_STORE_ALLOCATION* Allocation)
{
    UINTN index;

    if (Allocation == NULL || Allocation->Inventory == NULL ||
        (((UINTN)Allocation->Inventory) & (sizeof(UINT64) - 1)) != 0 ||
        Allocation->AllocationPages == 0 ||
        Allocation->AllocationPages > (~0ULL / WINOS_ALT_STORE_PAGE_SIZE) ||
        Allocation->InventoryCapacity < Allocation->AllocationPages)
        return FALSE;

    for (index = 0; index < Allocation->AllocationPages; ++index) {
        UINT64 offset = (UINT64)index * WINOS_ALT_STORE_PAGE_SIZE;
        UINT64 expected;

        if (!WinOSAltStoreAddNoOverflow(
                Allocation->PhysicalBase, offset, &expected) ||
            Allocation->Inventory[index].PhysicalAddress != expected ||
            Allocation->Inventory[index].VirtualAddress != expected)
            return FALSE;
    }

    return TRUE;
}

EFI_STATUS EFIAPI WinOSAltAllocateExternalTableStore(
    EFI_BOOT_SERVICES* BootServices,
    UINT64 PhysicalAddressLimitExclusive,
    const WINOS_ALT_BOOTSTRAP_ARENA* Arena,
    const WINOS_ALT_X64_TABLE_BUDGET* Budget,
    WINOS_ALT_X64_EXTERNAL_TABLE_PAGE* Inventory,
    UINTN InventoryCapacity,
    WINOS_ALT_EXTERNAL_TABLE_STORE_ALLOCATION* Allocation)
{
    EFI_PHYSICAL_ADDRESS address;
    EFI_STATUS status;
    UINT64 effective_limit;
    UINT64 arena_size;
    UINT64 allocation_size;
    UINT64 inventory_base;
    UINT64 inventory_end;
    UINTN pages;
    UINTN inventory_bytes;
    UINTN index;

    if (Allocation == NULL)
        return EFI_INVALID_PARAMETER;

    WinOSAltStoreClearAllocation(Allocation);

    if (BootServices == NULL || BootServices->AllocatePages == NULL ||
        BootServices->FreePages == NULL || Arena == NULL ||
        Inventory == NULL ||
        PhysicalAddressLimitExclusive < (1ULL << 36) ||
        PhysicalAddressLimitExclusive > (1ULL << 52) ||
        (PhysicalAddressLimitExclusive &
            (PhysicalAddressLimitExclusive - 1ULL)) != 0 ||
        !WinOSAltStoreValidateBudget(
            Budget, InventoryCapacity, &pages, &inventory_bytes))
        return EFI_INVALID_PARAMETER;

    effective_limit = PhysicalAddressLimitExclusive;
    if (effective_limit > WINOS_ALT_STORE_LOWER_CANONICAL_LIMIT)
        effective_limit = WINOS_ALT_STORE_LOWER_CANONICAL_LIMIT;

    if (effective_limit == 0 ||
        (UINT64)pages > effective_limit / WINOS_ALT_STORE_PAGE_SIZE)
        return EFI_OUT_OF_RESOURCES;

    allocation_size = (UINT64)pages * WINOS_ALT_STORE_PAGE_SIZE;
    if (allocation_size > effective_limit ||
        !WinOSAltStoreValidateArena(
            Arena, effective_limit, &arena_size))
        return EFI_OUT_OF_RESOURCES;

    if (((UINTN)Inventory & (sizeof(UINT64) - 1)) != 0)
        return EFI_INVALID_PARAMETER;

    inventory_base = (UINT64)(UINTN)Inventory;
    if (!WinOSAltStoreAddNoOverflow(
            inventory_base, (UINT64)inventory_bytes, &inventory_end))
        return EFI_INVALID_PARAMETER;

    if (WinOSAltStoreRangesOverlap(
            inventory_base, inventory_bytes,
            Arena->PhysicalBase, arena_size))
        return EFI_INVALID_PARAMETER;

    address = effective_limit - 1ULL;
    status = BootServices->AllocatePages(
        AllocateMaxAddress, EfiLoaderData, pages, &address);
    if (EFI_ERROR(status))
        return status;

    if ((address & WINOS_ALT_STORE_PAGE_MASK) != 0 ||
        address >= effective_limit ||
        allocation_size > effective_limit - address ||
        address > (UINT64)(~(UINTN)0) ||
        WinOSAltStoreRangesOverlap(
            address, allocation_size,
            Arena->PhysicalBase, arena_size) ||
        WinOSAltStoreRangesOverlap(
            address, allocation_size,
            inventory_base, (UINT64)inventory_bytes)) {
        status = BootServices->FreePages(address, pages);
        if (EFI_ERROR(status)) {
            Allocation->PhysicalBase = address;
            Allocation->AllocationPages = pages;
            Allocation->PhysicalAddressLimitExclusive =
                PhysicalAddressLimitExclusive;
            Allocation->Budget = *Budget;
            Allocation->Inventory = Inventory;
            Allocation->InventoryCapacity = InventoryCapacity;
            return status;
        }
        return EFI_COMPROMISED_DATA;
    }

    WinOSAltStoreClearBytes(
        (volatile UINT8*)(UINTN)address, (UINTN)allocation_size);

    Allocation->PhysicalBase = address;
    Allocation->AllocationPages = pages;
    Allocation->PhysicalAddressLimitExclusive =
        PhysicalAddressLimitExclusive;
    Allocation->Budget = *Budget;
    Allocation->Inventory = Inventory;
    Allocation->InventoryCapacity = InventoryCapacity;

    for (index = 0; index < pages; ++index) {
        UINT64 page_address = address +
            (UINT64)index * WINOS_ALT_STORE_PAGE_SIZE;
        Inventory[index].PhysicalAddress = page_address;
        Inventory[index].VirtualAddress = page_address;
    }

    return EFI_SUCCESS;
}

EFI_STATUS EFIAPI WinOSAltValidateExternalTableStoreMemoryMap(
    const VOID* MemoryMap,
    UINTN MemoryMapSize,
    UINTN DescriptorSize,
    const WINOS_ALT_BOOTSTRAP_ARENA* Arena,
    const WINOS_ALT_EXTERNAL_TABLE_STORE_ALLOCATION* Allocation)
{
    const UINT8* bytes = (const UINT8*)MemoryMap;
    UINT64 effective_limit;
    UINT64 arena_size;
    UINT64 store_size;
    UINT64 store_end;
    UINT64 inventory_base;
    UINTN descriptor_count;
    UINTN index;
    UINTN containing_count = 0;

    if (MemoryMap == NULL || Arena == NULL || Allocation == NULL ||
        Allocation->AllocationPages == 0 ||
        Allocation->Inventory == NULL ||
        Allocation->InventoryCapacity < Allocation->AllocationPages ||
        DescriptorSize < sizeof(EFI_MEMORY_DESCRIPTOR) ||
        (DescriptorSize % sizeof(UINT64)) != 0 ||
        (((UINTN)MemoryMap) & (sizeof(UINT64) - 1)) != 0 ||
        MemoryMapSize == 0 || MemoryMapSize % DescriptorSize != 0)
        return EFI_INVALID_PARAMETER;

    effective_limit = Allocation->PhysicalAddressLimitExclusive;
    if (effective_limit < (1ULL << 36) ||
        effective_limit > (1ULL << 52) ||
        (effective_limit & (effective_limit - 1ULL)) != 0)
        return EFI_COMPROMISED_DATA;
    if (effective_limit > WINOS_ALT_STORE_LOWER_CANONICAL_LIMIT)
        effective_limit = WINOS_ALT_STORE_LOWER_CANONICAL_LIMIT;

    {
        UINTN checked_pages;
        UINTN checked_inventory_bytes;
        if (!WinOSAltStoreValidateBudget(
                &Allocation->Budget,
                Allocation->InventoryCapacity,
                &checked_pages,
                &checked_inventory_bytes) ||
            checked_pages != Allocation->AllocationPages ||
            Allocation->Budget.ExternalCapacityPages !=
                (UINT64)Allocation->AllocationPages ||
            !WinOSAltStoreValidateArena(Arena, effective_limit, &arena_size) ||
            !WinOSAltStoreValidateInventory(Allocation))
            return EFI_COMPROMISED_DATA;
    }

    if ((UINT64)Allocation->AllocationPages >
        effective_limit / WINOS_ALT_STORE_PAGE_SIZE)
        return EFI_COMPROMISED_DATA;

    store_size = (UINT64)Allocation->AllocationPages *
        WINOS_ALT_STORE_PAGE_SIZE;
    inventory_base = (UINT64)(UINTN)Allocation->Inventory;
    if (WinOSAltStoreRangesOverlap(
            inventory_base, (UINT64)checked_inventory_bytes,
            Arena->PhysicalBase, arena_size) ||
        (Allocation->PhysicalBase & WINOS_ALT_STORE_PAGE_MASK) != 0 ||
        Allocation->PhysicalBase >= effective_limit ||
        store_size > effective_limit - Allocation->PhysicalBase ||
        !WinOSAltStoreAddNoOverflow(
            Allocation->PhysicalBase, store_size, &store_end) ||
        WinOSAltStoreRangesOverlap(
            Allocation->PhysicalBase, store_size,
            Arena->PhysicalBase, arena_size) ||
        WinOSAltStoreRangesOverlap(
            inventory_base, (UINT64)checked_inventory_bytes,
            Allocation->PhysicalBase, store_size))
        return EFI_COMPROMISED_DATA;

    descriptor_count = MemoryMapSize / DescriptorSize;
    for (index = 0; index < descriptor_count; ++index) {
        const EFI_MEMORY_DESCRIPTOR* descriptor =
            (const EFI_MEMORY_DESCRIPTOR*)(bytes + index * DescriptorSize);
        UINT64 descriptor_size;
        UINT64 descriptor_end;
        UINT64 descriptor_start = descriptor->PhysicalStart;

        if (descriptor->NumberOfPages == 0 ||
            (descriptor_start & WINOS_ALT_STORE_PAGE_MASK) != 0 ||
            descriptor->NumberOfPages >
                (~0ULL / WINOS_ALT_STORE_PAGE_SIZE))
            return EFI_COMPROMISED_DATA;

        descriptor_size = descriptor->NumberOfPages *
            WINOS_ALT_STORE_PAGE_SIZE;
        if (descriptor_size > (~0ULL - descriptor_start))
            return EFI_COMPROMISED_DATA;
        descriptor_end = descriptor_start + descriptor_size;

        if (descriptor_start < store_end &&
            Allocation->PhysicalBase < descriptor_end) {
            if (descriptor_start > Allocation->PhysicalBase ||
                descriptor_end < store_end ||
                descriptor->Type != EfiLoaderData)
                return EFI_COMPROMISED_DATA;

            ++containing_count;
            if (containing_count > 1)
                return EFI_COMPROMISED_DATA;
        }
    }

    return containing_count == 1 ? EFI_SUCCESS : EFI_NOT_FOUND;
}

EFI_STATUS EFIAPI WinOSAltReleaseExternalTableStore(
    EFI_BOOT_SERVICES* BootServices,
    BOOLEAN ExitBootServicesAttempted,
    WINOS_ALT_EXTERNAL_TABLE_STORE_ALLOCATION* Allocation)
{
    EFI_STATUS status;

    if (ExitBootServicesAttempted)
        return EFI_ACCESS_DENIED;

    if (BootServices == NULL || BootServices->FreePages == NULL ||
        Allocation == NULL || Allocation->AllocationPages == 0)
        return EFI_INVALID_PARAMETER;

    status = BootServices->FreePages(
        Allocation->PhysicalBase, Allocation->AllocationPages);
    if (!EFI_ERROR(status))
        WinOSAltStoreClearAllocation(Allocation);

    return status;
}
