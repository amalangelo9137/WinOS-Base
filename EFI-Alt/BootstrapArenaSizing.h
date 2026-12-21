#ifndef WINOS_ALT_BOOTSTRAP_ARENA_SIZING_H
#define WINOS_ALT_BOOTSTRAP_ARENA_SIZING_H

#include <Uefi.h>

#include "BootstrapArena.h"
#include "MemoryMapSizing.h"
#include "X64PageTables.h"

/* Build a checked arena plan from the current map sizing and table budget. */
EFI_STATUS EFIAPI WinOSAltCalculateBootstrapArenaPlan(
    const WINOS_ALT_MEMORY_MAP_SIZING* MemoryMapSizing,
    const WINOS_ALT_X64_TABLE_BUDGET* TableBudget,
    UINT64 AdditionalPoolReservePages,
    WINOS_ALT_BOOTSTRAP_ARENA_PLAN* Plan);

/* True only when the planned bitmap covers the complete observed map extent. */
BOOLEAN EFIAPI WinOSAltBootstrapArenaCoversMemoryMap(
    const WINOS_ALT_BOOTSTRAP_ARENA_PLAN* Plan,
    const WINOS_ALT_MEMORY_MAP_SIZING* MemoryMapSizing);

/* True when the allocated arena's page-table pool covers the final mapping budget. */
BOOLEAN EFIAPI WinOSAltBootstrapArenaPoolCoversBudget(
    const WINOS_ALT_BOOTSTRAP_ARENA_PLAN* Plan,
    const WINOS_ALT_X64_TABLE_BUDGET* TableBudget);

#endif
