#include <Uefi.h>
#include <stdio.h>
#include <string.h>

#include "../../EFI-Alt/BootstrapArenaSizing.h"

static unsigned gFailures;
#define CHECK(name, expression) do { \
    if (!(expression)) { ++gFailures; printf("FAIL: %s\\n", name); } \
    else { printf("PASS: %s\\n", name); } \
} while (0)

int main(void)
{
    WINOS_ALT_MEMORY_MAP_SIZING sizing;
    WINOS_ALT_X64_TABLE_BUDGET budget;
    WINOS_ALT_BOOTSTRAP_ARENA_PLAN plan;

    memset(&sizing, 0, sizeof(sizing));
    memset(&budget, 0, sizeof(budget));
    memset(&plan, 0, sizeof(plan));
    sizing.DescriptorCount = 12;
    sizing.HighestAddressExclusive = 0x10000000ULL;
    sizing.BitmapLogicalSize = 8192;
    budget.BootstrapPoolMinimumPages = 5;

    CHECK("valid plan accepted",
        WinOSAltCalculateBootstrapArenaPlan(&sizing, &budget, 30, &plan)
            == EFI_SUCCESS);
    CHECK("debug reserve included",
        plan.PageTablePoolSize == 35ULL * 4096ULL);
    CHECK("bitmap backing rounded",
        plan.BitmapBackingSize == 8192 && plan.BitmapSize == 8192);
    CHECK("total arena pages exact", plan.TotalPages == 37);
    CHECK("initial map covered",
        WinOSAltBootstrapArenaCoversMemoryMap(&plan, &sizing));

    budget.BootstrapPoolMinimumPages = 25;
    plan.PageTablePoolSize = 9ULL * 4096ULL;
    CHECK("self-map growth rejects undersized existing pool",
        !WinOSAltBootstrapArenaPoolCoversBudget(&plan, &budget));
    plan.PageTablePoolSize = 25ULL * 4096ULL;
    CHECK("self-map retry accepts recalculated pool",
        WinOSAltBootstrapArenaPoolCoversBudget(&plan, &budget));
    CHECK("debug reserve remains additive after self-map growth",
        WinOSAltCalculateBootstrapArenaPlan(&sizing, &budget, 30, &plan)
            == EFI_SUCCESS &&
        plan.PageTablePoolSize == 55ULL * 4096ULL);

    sizing.BitmapLogicalSize = 8193;
    CHECK("insufficient bitmap coverage rejected",
        !WinOSAltBootstrapArenaCoversMemoryMap(&plan, &sizing));

    sizing.BitmapLogicalSize = 8192;
    budget.BootstrapPoolMinimumPages = ~0ULL;
    CHECK("pool-page overflow rejected",
        WinOSAltCalculateBootstrapArenaPlan(&sizing, &budget, 30, &plan)
            == EFI_OUT_OF_RESOURCES);

    budget.BootstrapPoolMinimumPages = 5;
    sizing.DescriptorCount = 0;
    CHECK("invalid sizing rejected",
        WinOSAltCalculateBootstrapArenaPlan(&sizing, &budget, 0, &plan)
            == EFI_INVALID_PARAMETER);

    printf("BootstrapArenaSizingValidation: %s (%u failures)\\n",
        gFailures == 0 ? "PASS" : "FAIL", gFailures);
    return gFailures == 0 ? 0 : 1;
}
