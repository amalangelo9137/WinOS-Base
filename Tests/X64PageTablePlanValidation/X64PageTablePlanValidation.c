#include <stdio.h>
#include <string.h>

#include "X64PageTables.h"
#include "BootstrapArena.h"

static unsigned g_passed;
static unsigned g_failed;

#define CHECK(Name, Expression) do { \
    if (Expression) { ++g_passed; printf("PASS: %s\n", Name); } \
    else { ++g_failed; printf("FAIL: %s\n", Name); } \
} while (0)

static WINOS_ALT_X64_MAPPING_RANGE Range(
    uint64_t VirtualBase, uint64_t PhysicalBase,
    uint64_t Length, uint64_t Flags)
{
    WINOS_ALT_X64_MAPPING_RANGE value;
    value.VirtualBase = VirtualBase;
    value.PhysicalBase = PhysicalBase;
    value.Length = Length;
    value.LeafFlags = Flags;
    return value;
}

static WINOS_ALT_X64_PLAN_STATUS Analyze(
    const WINOS_ALT_X64_MAPPING_RANGE* ranges,
    size_t count,
    WINOS_ALT_X64_TABLE_BUDGET* budget)
{
    return WinOSAltX64AnalyzeMappingPlan(
        ranges, count, 1ULL << 48, WINOS_ALT_X64_RECURSIVE_INDEX, budget);
}

int main(void)
{
    WINOS_ALT_X64_TABLE_BUDGET budget;
    WINOS_ALT_X64_MAPPING_RANGE ranges[3];
    const uint64_t rw_nx = WINOS_ALT_X64_PTE_PRESENT |
        WINOS_ALT_X64_PTE_WRITABLE | WINOS_ALT_X64_PTE_NX;
    const uint64_t ro_x = WINOS_ALT_X64_PTE_PRESENT;
    const uint64_t ro_nx = WINOS_ALT_X64_PTE_PRESENT | WINOS_ALT_X64_PTE_NX;
    WINOS_ALT_X64_PLAN_STATUS status;

    memset(&budget, 0, sizeof(budget));
    ranges[0] = Range(0x100000, 0x200000, 0x1000, rw_nx);
    status = Analyze(ranges, 1, &budget);
    CHECK("single-page-plan-accepted", status == WINOS_ALT_X64_PLAN_OK);
    CHECK("single-page-ancestor-counts",
        budget.Pml4EntriesUsed == 1 && budget.PdptPagesRequired == 1 &&
        budget.PdPagesRequired == 1 && budget.PtPagesRequired == 1);
    CHECK("single-page-external-minimum-reserve",
        budget.ExternalPagesRequired == 3 &&
        budget.ExternalReservePages == 4 &&
        budget.ExternalCapacityPages == 7);
    CHECK("single-page-bootstrap-clone-minimum",
        budget.KernelClonePagesRequired == 3 &&
        budget.BootstrapPoolMinimumPages == 5);

    {
        uint64_t pool_pages = 0;
        WINOS_ALT_X64_TABLE_BUDGET overflow_budget = budget;

        CHECK("release-bootstrap-pool-has-no-extra-reserve",
            WinOSAltX64CalculateBootstrapPoolPages(
                &budget,
                WINOS_ALT_X64_BOOTSTRAP_RELEASE_EARLY_GROWTH_RESERVE_PAGES,
                &pool_pages) && pool_pages == 5);
        CHECK("debug-bootstrap-pool-includes-derived-test-reserve",
            WinOSAltX64CalculateBootstrapPoolPages(
                &budget,
                WINOS_ALT_X64_BOOTSTRAP_DEBUG_STARTUP_TEST_RESERVE_PAGES,
                &pool_pages) && pool_pages == 35);
        CHECK("bootstrap-pool-capacity-rejects-overflow",
            (overflow_budget.BootstrapPoolMinimumPages = UINT64_MAX,
             !WinOSAltX64CalculateBootstrapPoolPages(
                 &overflow_budget, 1, &pool_pages)));
        CHECK("bootstrap-pool-capacity-rejects-null-arguments",
            !WinOSAltX64CalculateBootstrapPoolPages(
                NULL, 0, &pool_pages) &&
            !WinOSAltX64CalculateBootstrapPoolPages(
                &budget, 0, NULL));
    }

    {
        WINOS_ALT_BOOTSTRAP_ARENA_PLAN arena;
        WINOS_ALT_BOOTSTRAP_ARENA_PLAN unchanged;
        memset(&arena, 0, sizeof(arena));
        memset(&unchanged, 0xA5, sizeof(unchanged));

        CHECK("bootstrap-arena-layout-computes-page-rounded-bitmap-and-pool",
            WinOSAltPlanBootstrapArena(5000, 35, &arena) &&
            arena.BitmapOffset == 0 &&
            arena.BitmapSize == 5000 &&
            arena.BitmapBackingSize == 8192 &&
            arena.PageTablePoolOffset == 8192 &&
            arena.PageTablePoolSize == 35 * 4096ULL &&
            arena.TotalSize == 8192 + 35 * 4096ULL &&
            arena.TotalPages == 37);

        CHECK("bootstrap-arena-bitmap-and-pool-are-disjoint",
            arena.BitmapOffset + arena.BitmapBackingSize ==
                arena.PageTablePoolOffset &&
            (arena.BitmapBackingSize & 4095ULL) == 0 &&
            (arena.PageTablePoolOffset & 4095ULL) == 0);

        CHECK("bootstrap-arena-rejects-zero-bitmap",
            !WinOSAltPlanBootstrapArena(0, 1, &arena));
        CHECK("bootstrap-arena-rejects-zero-pool",
            !WinOSAltPlanBootstrapArena(1, 0, &arena));
        CHECK("bootstrap-arena-rejects-null-output",
            !WinOSAltPlanBootstrapArena(1, 1, NULL));

        CHECK("bootstrap-arena-rejects-bitmap-rounding-overflow",
            !WinOSAltPlanBootstrapArena(UINT64_MAX, 1, &arena));
        CHECK("bootstrap-arena-rejects-pool-size-overflow",
            !WinOSAltPlanBootstrapArena(1,
                UINT64_MAX / 4096ULL + 1ULL, &arena));
        CHECK("bootstrap-arena-rejects-total-size-overflow",
            !WinOSAltPlanBootstrapArena(UINT64_MAX - 4095ULL, 1, &arena));

        CHECK("bootstrap-arena-failure-preserves-output",
            (arena = unchanged,
             !WinOSAltPlanBootstrapArena(0, 1, &arena) &&
             memcmp(&arena, &unchanged, sizeof(arena)) == 0));
    }

    ranges[0] = Range(0x1FF000, 0x300000, 0x2000, rw_nx);
    status = Analyze(ranges, 1, &budget);
    CHECK("cross-2m-boundary-plan-accepted", status == WINOS_ALT_X64_PLAN_OK);
    CHECK("cross-2m-boundary-adds-one-pt",
        budget.PdptPagesRequired == 1 &&
        budget.PdPagesRequired == 1 && budget.PtPagesRequired == 2);

    ranges[0] = Range(0x3FFFF000, 0x400000, 0x2000, rw_nx);
    status = Analyze(ranges, 1, &budget);
    CHECK("cross-1g-boundary-plan-accepted", status == WINOS_ALT_X64_PLAN_OK);
    CHECK("cross-1g-boundary-shares-pdpt",
        budget.PdptPagesRequired == 1 &&
        budget.PdPagesRequired == 2 && budget.PtPagesRequired == 2);

    ranges[0] = Range(0x7FFFFFF000ULL, 0x800000, 0x2000, rw_nx);
    status = Analyze(ranges, 1, &budget);
    CHECK("cross-512g-boundary-plan-accepted", status == WINOS_ALT_X64_PLAN_OK);
    CHECK("cross-512g-boundary-adds-pdpt",
        budget.PdptPagesRequired == 2 &&
        budget.PdPagesRequired == 2 && budget.PtPagesRequired == 2);

    ranges[0] = Range(0x400000, 0x1000000, 0x1000, rw_nx);
    ranges[1] = Range(0x401000, 0x1001000, 0x1000, rw_nx);
    status = Analyze(ranges, 2, &budget);
    CHECK("adjacent-ranges-share-all-ancestors",
        status == WINOS_ALT_X64_PLAN_OK &&
        budget.ExternalPagesRequired == 3);

    ranges[0] = Range(0x400000, 0x1000000, 0x1000, rw_nx);
    ranges[1] = Range(0x600000, 0x1002000, 0x1000, rw_nx);
    status = Analyze(ranges, 2, &budget);
    CHECK("separate-pt-regions-share-pd",
        status == WINOS_ALT_X64_PLAN_OK &&
        budget.PdptPagesRequired == 1 &&
        budget.PdPagesRequired == 1 &&
        budget.PtPagesRequired == 2);

    ranges[0] = Range(0x0000004000000000ULL, 0x1000000, 0x1000, rw_nx);
    ranges[1] = Range(0x0000010000000000ULL, 0x1001000, 0x1000, rw_nx);
    status = Analyze(ranges, 2, &budget);
    CHECK("different-pml4-slots-count-distinct-paths",
        status == WINOS_ALT_X64_PLAN_OK &&
        budget.PdptPagesRequired == 2 &&
        budget.PdPagesRequired == 2 &&
        budget.PtPagesRequired == 2);

    ranges[0] = Range(0xFFFF800000100000ULL, 0x2000000, 0x1000, rw_nx);
    status = Analyze(ranges, 1, &budget);
    CHECK("upper-canonical-range-accepted", status == WINOS_ALT_X64_PLAN_OK);

    ranges[0] = Range(0x0000800000000000ULL, 0x2000000, 0x1000, rw_nx);
    CHECK("noncanonical-range-rejected",
        Analyze(ranges, 1, &budget) == WINOS_ALT_X64_PLAN_NONCANONICAL_RANGE);

    ranges[0] = Range(0x00007FFFFFFFF000ULL, 0x2000000, 0x2000, rw_nx);
    CHECK("canonical-hole-crossing-rejected",
        Analyze(ranges, 1, &budget) == WINOS_ALT_X64_PLAN_NONCANONICAL_RANGE);

    ranges[0] = Range(0xFFFF000000000000ULL |
        ((uint64_t)WINOS_ALT_X64_RECURSIVE_INDEX << 39),
        0x2000000, 0x1000, rw_nx);
    CHECK("recursive-pml4-slot-rejected",
        Analyze(ranges, 1, &budget) == WINOS_ALT_X64_PLAN_RECURSIVE_SLOT_CONFLICT);

    ranges[0] = Range(0x100000, 0xFFFFFFFFFFFFF000ULL, 0x2000, rw_nx);
    CHECK("physical-overflow-rejected",
        Analyze(ranges, 1, &budget) == WINOS_ALT_X64_PLAN_ADDRESS_OVERFLOW);

    ranges[0] = Range(0x100001, 0x200000, 0x1000, rw_nx);
    CHECK("unaligned-virtual-rejected",
        Analyze(ranges, 1, &budget) == WINOS_ALT_X64_PLAN_UNALIGNED_RANGE);

    ranges[0] = Range(0x100000, 0x200000, 0, rw_nx);
    CHECK("zero-length-rejected",
        Analyze(ranges, 1, &budget) == WINOS_ALT_X64_PLAN_INVALID_LENGTH);

    ranges[0] = Range(0x100000, 0x200000, 0x1000, ro_x);
    CHECK("read-only-executable-accepted",
        Analyze(ranges, 1, &budget) == WINOS_ALT_X64_PLAN_OK);

    ranges[0] = Range(0x100000, 0x200000, 0x1000, rw_nx | WINOS_ALT_X64_PTE_PRESENT);
    CHECK("writable-nx-accepted",
        Analyze(ranges, 1, &budget) == WINOS_ALT_X64_PLAN_OK);

    ranges[0] = Range(0x100000, 0x200000, 0x1000,
        WINOS_ALT_X64_PTE_PRESENT | WINOS_ALT_X64_PTE_WRITABLE);
    CHECK("writable-executable-rejected",
        Analyze(ranges, 1, &budget) == WINOS_ALT_X64_PLAN_WRITABLE_EXECUTABLE);

    ranges[0] = Range(0x100000, 0x200000, 0x1000,
        WINOS_ALT_X64_PTE_PRESENT | WINOS_ALT_X64_PTE_USER | WINOS_ALT_X64_PTE_NX);
    CHECK("user-mapping-rejected",
        Analyze(ranges, 1, &budget) == WINOS_ALT_X64_PLAN_USER_MAPPING_UNSUPPORTED);

    ranges[0] = Range(0x100000, 0x200000, 0x1000, ro_nx | (1ULL << 10));
    CHECK("unknown-flag-rejected",
        Analyze(ranges, 1, &budget) == WINOS_ALT_X64_PLAN_INVALID_FLAGS);

    ranges[0] = Range(0x100000, 0x200000, 0x2000, rw_nx);
    ranges[1] = Range(0x101000, 0x300000, 0x1000, rw_nx);
    CHECK("conflicting-physical-alias-rejected",
        Analyze(ranges, 2, &budget) == WINOS_ALT_X64_PLAN_CONFLICTING_VIRTUAL_MAPPING);

    ranges[0] = Range(0x100000, 0x200000, 0x2000, rw_nx);
    ranges[1] = Range(0x101000, 0x2001000, 0x1000, ro_nx);
    CHECK("conflicting-permission-alias-rejected",
        Analyze(ranges, 2, &budget) == WINOS_ALT_X64_PLAN_CONFLICTING_VIRTUAL_MAPPING);

    ranges[0] = Range(0x100000, 0x200000, 0x2000, rw_nx);
    ranges[1] = Range(0x101000, 0x201000, 0x1000, rw_nx);
    CHECK("consistent-overlapping-alias-accepted",
        Analyze(ranges, 2, &budget) == WINOS_ALT_X64_PLAN_OK &&
        budget.ExternalPagesRequired == 3);

    ranges[0] = Range(0x100000, 0x200000, 0x1000, ro_x);
    ranges[1] = Range(0x300000, 0x200000, 0x1000, rw_nx);
    CHECK("different-virtual-alias-wx-conflict-rejected",
        Analyze(ranges, 2, &budget) ==
            WINOS_ALT_X64_PLAN_CONFLICTING_PHYSICAL_ALIAS);

    ranges[0] = Range(0x100000, 0x200000, 0x2000, rw_nx);
    ranges[1] = Range(0x300000, 0x201000, 0x1000, ro_nx);
    CHECK("different-virtual-alias-permission-conflict-rejected",
        Analyze(ranges, 2, &budget) ==
            WINOS_ALT_X64_PLAN_CONFLICTING_PHYSICAL_ALIAS);

    ranges[0] = Range(0x100000, 0x200000, 0x2000, rw_nx);
    ranges[1] = Range(0x300000, 0x201000, 0x1000, rw_nx);
    CHECK("different-virtual-alias-identical-policy-accepted",
        Analyze(ranges, 2, &budget) == WINOS_ALT_X64_PLAN_OK);

    ranges[0] = Range(0x100000, 0x200000, 0x1000, rw_nx);
    CHECK("physical-limit-exclusive-enforced",
        WinOSAltX64AnalyzeMappingPlan(ranges, 1, 0x201000,
            WINOS_ALT_X64_RECURSIVE_INDEX, &budget) == WINOS_ALT_X64_PLAN_OK);
    CHECK("physical-limit-overrun-rejected",
        WinOSAltX64AnalyzeMappingPlan(ranges, 1, 0x200000,
            WINOS_ALT_X64_RECURSIVE_INDEX, &budget) ==
            WINOS_ALT_X64_PLAN_PHYSICAL_LIMIT_EXCEEDED);

    printf("Results: %u passed, %u failed\n", g_passed, g_failed);
    return g_failed == 0 ? 0 : 1;
}
