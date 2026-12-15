#ifndef WINOS_ALT_X64_PAGE_TABLES_H
#define WINOS_ALT_X64_PAGE_TABLES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define WINOS_ALT_X64_PAGE_SIZE 4096ULL
#define WINOS_ALT_X64_MAX_MAPPING_RANGES 97U
#define WINOS_ALT_X64_RECURSIVE_INDEX 509U

/* Additional bootstrap-pool pages consumed only by Debug startup VMM tests. */
#define WINOS_ALT_X64_BOOTSTRAP_DEBUG_STARTUP_TEST_RESERVE_PAGES 30ULL
#define WINOS_ALT_X64_BOOTSTRAP_RELEASE_EARLY_GROWTH_RESERVE_PAGES 0ULL

#define WINOS_ALT_X64_PTE_PRESENT   (1ULL << 0)
#define WINOS_ALT_X64_PTE_WRITABLE  (1ULL << 1)
#define WINOS_ALT_X64_PTE_USER      (1ULL << 2)
#define WINOS_ALT_X64_PTE_PWT       (1ULL << 3)
#define WINOS_ALT_X64_PTE_PCD       (1ULL << 4)
#define WINOS_ALT_X64_PTE_PAT       (1ULL << 7)
#define WINOS_ALT_X64_PTE_GLOBAL    (1ULL << 8)
#define WINOS_ALT_X64_PTE_NX        (1ULL << 63)

#define WINOS_ALT_X64_PTE_ALLOWED ( \
    WINOS_ALT_X64_PTE_PRESENT | WINOS_ALT_X64_PTE_WRITABLE | \
    WINOS_ALT_X64_PTE_USER | WINOS_ALT_X64_PTE_PWT | \
    WINOS_ALT_X64_PTE_PCD | WINOS_ALT_X64_PTE_PAT | \
    WINOS_ALT_X64_PTE_GLOBAL | WINOS_ALT_X64_PTE_NX)

typedef struct WINOS_ALT_X64_MAPPING_RANGE {
    uint64_t VirtualBase;
    uint64_t PhysicalBase;
    uint64_t Length;
    uint64_t LeafFlags;
} WINOS_ALT_X64_MAPPING_RANGE;

typedef struct WINOS_ALT_X64_TABLE_BUDGET {
    uint64_t Pml4EntriesUsed;
    uint64_t PdptPagesRequired;
    uint64_t PdPagesRequired;
    uint64_t PtPagesRequired;
    uint64_t RootPagesRequired;
    uint64_t ExternalPagesRequired;
    uint64_t ExternalReservePages;
    uint64_t ExternalCapacityPages;
    uint64_t KernelClonePagesRequired;
    uint64_t BootstrapPoolMinimumPages;
} WINOS_ALT_X64_TABLE_BUDGET;

typedef enum WINOS_ALT_X64_PLAN_STATUS {
    WINOS_ALT_X64_PLAN_OK = 0,
    WINOS_ALT_X64_PLAN_INVALID_ARGUMENT,
    WINOS_ALT_X64_PLAN_TOO_MANY_RANGES,
    WINOS_ALT_X64_PLAN_INVALID_LENGTH,
    WINOS_ALT_X64_PLAN_UNALIGNED_RANGE,
    WINOS_ALT_X64_PLAN_ADDRESS_OVERFLOW,
    WINOS_ALT_X64_PLAN_NONCANONICAL_RANGE,
    WINOS_ALT_X64_PLAN_RECURSIVE_SLOT_CONFLICT,
    WINOS_ALT_X64_PLAN_PHYSICAL_LIMIT_EXCEEDED,
    WINOS_ALT_X64_PLAN_INVALID_FLAGS,
    WINOS_ALT_X64_PLAN_WRITABLE_EXECUTABLE,
    WINOS_ALT_X64_PLAN_USER_MAPPING_UNSUPPORTED,
    WINOS_ALT_X64_PLAN_CONFLICTING_VIRTUAL_MAPPING,
    WINOS_ALT_X64_PLAN_CONFLICTING_PHYSICAL_ALIAS,
    WINOS_ALT_X64_PLAN_CAPACITY_OVERFLOW
} WINOS_ALT_X64_PLAN_STATUS;

/*
 * Pure mapping-plan analysis. This phase deliberately emits only 4 KiB
 * leaves: the current kernel VMM rejects large-page entries while cloning
 * the producer hierarchy. It counts distinct ancestor paths after sharing.
 *
 * Physical aliases are permitted only when their complete leaf flags match;
 * this prevents differing aliases from weakening physical-page W^X/cache policy.
 * The external capacity includes a >=25% reserve (minimum four pages).
 * The bootstrap-pool minimum is the root plus the exact number of non-root
 * pages the kernel currently needs to clone. Any additional future-growth
 * reserve is a separate policy input and is not silently guessed here.
 */
/* Adds an explicit kernel-side reserve to the clone-only pool minimum. */
bool WinOSAltX64CalculateBootstrapPoolPages(
    const WINOS_ALT_X64_TABLE_BUDGET* Budget,
    uint64_t AdditionalReservePages,
    uint64_t* TotalPages);

WINOS_ALT_X64_PLAN_STATUS WinOSAltX64AnalyzeMappingPlan(
    const WINOS_ALT_X64_MAPPING_RANGE* Ranges,
    size_t RangeCount,
    uint64_t PhysicalAddressLimitExclusive,
    uint32_t RecursiveIndex,
    WINOS_ALT_X64_TABLE_BUDGET* Budget);

#endif
