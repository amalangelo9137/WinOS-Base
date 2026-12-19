#ifndef WINOS_ALT_PAGE_TABLE_BUILDER_H
#define WINOS_ALT_PAGE_TABLE_BUILDER_H

#include <Uefi.h>

#include "BootstrapRoot.h"
#include "X64PageTables.h"

/*
 * One externally allocated non-root hierarchy page. Both addresses must be
 * identical: EFI-Alt builds the hierarchy through its identity mapping.
 */
typedef struct WINOS_ALT_X64_EXTERNAL_TABLE_PAGE {
    EFI_PHYSICAL_ADDRESS PhysicalAddress;
    EFI_VIRTUAL_ADDRESS VirtualAddress;
} WINOS_ALT_X64_EXTERNAL_TABLE_PAGE;

/*
 * The complete external producer table-store allocation inventory.
 *
 * PageCount is the complete allocated capacity, including the >=25% guard
 * reserve. The first Budget.ExternalPagesRequired entries are consumed by
 * the hierarchy; the remaining entries stay allocated/reserved but unused.
 * Every entry must be page-aligned, identity-addressed, unique, outside the
 * bootstrap arena, and below the physical-address limit.
 */
typedef struct WINOS_ALT_X64_EXTERNAL_TABLE_STORE {
    const WINOS_ALT_X64_EXTERNAL_TABLE_PAGE* Pages;
    UINT64 PageCount;
} WINOS_ALT_X64_EXTERNAL_TABLE_STORE;

typedef struct WINOS_ALT_X64_PAGE_TABLE_BUILD_REQUEST {
    const WINOS_ALT_BOOTSTRAP_ARENA* Arena;
    const WINOS_ALT_BOOTSTRAP_ROOT_PAGE* Root;
    const WINOS_ALT_X64_MAPPING_RANGE* MappingRanges;
    size_t MappingRangeCount;
    UINT64 PhysicalAddressLimitExclusive;
    UINT32 RecursiveIndex;
    const WINOS_ALT_X64_EXTERNAL_TABLE_STORE* ExternalStore;
} WINOS_ALT_X64_PAGE_TABLE_BUILD_REQUEST;

typedef struct WINOS_ALT_X64_PAGE_TABLE_BUILD_RESULT {
    WINOS_ALT_X64_TABLE_BUDGET Budget;
    UINT64 ExternalPagesConsumed;
    UINT64 ExternalPagesReservedUnused;
    UINT32 RecursiveIndex;
} WINOS_ALT_X64_PAGE_TABLE_BUILD_RESULT;

typedef enum WINOS_ALT_X64_BUILD_STATUS {
    WINOS_ALT_X64_BUILD_OK = 0,
    WINOS_ALT_X64_BUILD_INVALID_ARGUMENT,
    WINOS_ALT_X64_BUILD_INVALID_ROOT,
    WINOS_ALT_X64_BUILD_INVALID_MAPPING_PLAN,
    WINOS_ALT_X64_BUILD_EXTERNAL_CAPACITY_MISMATCH,
    WINOS_ALT_X64_BUILD_INVALID_EXTERNAL_PAGE,
    WINOS_ALT_X64_BUILD_EXTERNAL_PAGE_OVERLAP,
    WINOS_ALT_X64_BUILD_INTERNAL_FAILURE
} WINOS_ALT_X64_BUILD_STATUS;

/*
 * 11D-2 implementation. The independent verifier is a separate 11D-3 gate.
 *
 * The builder performs no firmware allocation and never borrows pages from
 * the bootstrap pool. The active PML4 root is the single live hierarchy page
 * inside that pool; every non-root hierarchy page comes from ExternalStore.
 *
 * Before writing, the implementation validates the root ownership record
 * against Request->Arena, re-runs WinOSAltX64AnalyzeMappingPlan, require ExternalStore.PageCount to
 * equal Budget.ExternalCapacityPages, and validate every page in the complete
 * external capacity (including reserve) for alignment, identity addressing,
 * physical limit, lower-canonical identity-map limit, strict ascending
 * physical-address order (proving uniqueness), and disjointness from the
 * entire bootstrap arena. No page-table write is permitted until all
 * preflight checks pass.
 *
 * The recursive PML4 entry uses RecursiveIndex and points to the root itself.
 * Ordinary parent entries are PRESENT|WRITABLE, supervisor, non-large, and
 * NX-clear so leaf entries can define code/data execution policy. The special
 * recursive entry is PRESENT|WRITABLE|NX: its self-referential walk also makes
 * the root page a leaf mapping, so it must not create a writable-executable
 * alias of page-table memory.
 * No large pages are emitted.
 *
 * Construction is deterministic and bounded by the analyzed page budget.
 * The implementation must not allocate, free, log through firmware, or call
 * Boot Services. It must fail closed on capacity mismatch/exhaustion and
 * leave no partially published hierarchy. The separate 11D-3 self-verifier
 * independently walks the completed hierarchy before handoff.
 */
WINOS_ALT_X64_BUILD_STATUS WinOSAltBuildPageTableHierarchy(
    const WINOS_ALT_X64_PAGE_TABLE_BUILD_REQUEST* Request,
    WINOS_ALT_X64_PAGE_TABLE_BUILD_RESULT* Result);

#endif
