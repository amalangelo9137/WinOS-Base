#ifndef WINOS_ALT_EXTERNAL_TABLE_STORE_UEFI_H
#define WINOS_ALT_EXTERNAL_TABLE_STORE_UEFI_H

#include <Uefi.h>

#include "BootstrapArenaUefi.h"
#include "PageTableBuilder.h"

typedef struct WINOS_ALT_EXTERNAL_TABLE_STORE_ALLOCATION {
    EFI_PHYSICAL_ADDRESS PhysicalBase;
    UINTN AllocationPages;
    UINT64 PhysicalAddressLimitExclusive;
    WINOS_ALT_X64_TABLE_BUDGET Budget;
    WINOS_ALT_X64_EXTERNAL_TABLE_PAGE* Inventory;
    UINTN InventoryCapacity;
} WINOS_ALT_EXTERNAL_TABLE_STORE_ALLOCATION;

/*
 * Allocate exactly Budget.ExternalCapacityPages contiguous EfiLoaderData
 * pages. Inventory is caller-owned writable workspace and is populated in
 * ascending identity-addressed page order after all allocation checks pass.
 * The external allocation remains separate from Arena. Its pages are accessed
 * through firmware mappings before CR3 activation and recursive aliases by
 * the kernel afterward; they are not an ordinary leaf-mapped range.
 */
EFI_STATUS EFIAPI WinOSAltAllocateExternalTableStore(
    EFI_BOOT_SERVICES* BootServices,
    UINT64 PhysicalAddressLimitExclusive,
    const WINOS_ALT_BOOTSTRAP_ARENA* Arena,
    const WINOS_ALT_X64_TABLE_BUDGET* Budget,
    WINOS_ALT_X64_EXTERNAL_TABLE_PAGE* Inventory,
    UINTN InventoryCapacity,
    WINOS_ALT_EXTERNAL_TABLE_STORE_ALLOCATION* Allocation);

/*
 * Validate the exact successful GetMemoryMap snapshot. The complete store
 * must be contained by exactly one EfiLoaderData descriptor and remain
 * disjoint from the bootstrap arena.
 */
EFI_STATUS EFIAPI WinOSAltValidateExternalTableStoreMemoryMap(
    const VOID* MemoryMap,
    UINTN MemoryMapSize,
    UINTN DescriptorSize,
    const WINOS_ALT_BOOTSTRAP_ARENA* Arena,
    const WINOS_ALT_EXTERNAL_TABLE_STORE_ALLOCATION* Allocation);

/* Release is forbidden once the first ExitBootServices attempt has begun. */
EFI_STATUS EFIAPI WinOSAltReleaseExternalTableStore(
    EFI_BOOT_SERVICES* BootServices,
    BOOLEAN ExitBootServicesAttempted,
    WINOS_ALT_EXTERNAL_TABLE_STORE_ALLOCATION* Allocation);

#endif
