#include "BootstrapArenaSizing.h"

EFI_STATUS EFIAPI WinOSAltCalculateBootstrapArenaPlan(
    const WINOS_ALT_MEMORY_MAP_SIZING* MemoryMapSizing,
    const WINOS_ALT_X64_TABLE_BUDGET* TableBudget,
    UINT64 AdditionalPoolReservePages,
    WINOS_ALT_BOOTSTRAP_ARENA_PLAN* Plan)
{
    UINT64 pool_pages = 0;

    if (MemoryMapSizing == NULL || TableBudget == NULL || Plan == NULL ||
        MemoryMapSizing->DescriptorCount == 0 ||
        MemoryMapSizing->HighestAddressExclusive == 0 ||
        MemoryMapSizing->BitmapLogicalSize == 0)
        return EFI_INVALID_PARAMETER;

    if (!WinOSAltX64CalculateBootstrapPoolPages(
            TableBudget, AdditionalPoolReservePages, &pool_pages) ||
        pool_pages == 0 ||
        !WinOSAltPlanBootstrapArena(
            MemoryMapSizing->BitmapLogicalSize, pool_pages, Plan))
        return EFI_OUT_OF_RESOURCES;

    return EFI_SUCCESS;
}

BOOLEAN EFIAPI WinOSAltBootstrapArenaCoversMemoryMap(
    const WINOS_ALT_BOOTSTRAP_ARENA_PLAN* Plan,
    const WINOS_ALT_MEMORY_MAP_SIZING* MemoryMapSizing)
{
    if (Plan == NULL || MemoryMapSizing == NULL ||
        Plan->BitmapSize == 0 || MemoryMapSizing->BitmapLogicalSize == 0 ||
        Plan->BitmapBackingSize < Plan->BitmapSize ||
        Plan->TotalSize == 0)
        return FALSE;

    return Plan->BitmapSize >= MemoryMapSizing->BitmapLogicalSize;
}
