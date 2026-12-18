#include <Uefi.h>
#include <stdio.h>
#include <string.h>

#include "MapBufferPreparation.h"

static UINTN gFailures;

#define CHECK(Name, Expr) do { \
    if (Expr) printf("PASS: %s\n", Name); \
    else { printf("FAIL: %s\n", Name); ++gFailures; } \
} while (0)

int main(void)
{
    WINOS_ALT_MAP_BUFFER_PLAN plan;
    WINOS_ALT_MAP_BUFFER_PLAN changed_plan;
    WINOS_ALT_MAP_BUFFER buffer;
    EFI_STATUS status;
    UINTN expected_descriptors;

    memset(&plan, 0xCC, sizeof(plan));
    status = WinOSAltCalculateMapBufferPlan(
        10 * sizeof(EFI_MEMORY_DESCRIPTOR),
        sizeof(EFI_MEMORY_DESCRIPTOR), 8, &plan);
    CHECK("calculates descriptor count and explicit headroom",
        status == EFI_SUCCESS &&
        plan.RequiredDescriptors == 10 &&
        plan.HeadroomDescriptors == 8);
    CHECK("capacity covers required map plus headroom",
        plan.CapacityBytes >=
            18 * sizeof(EFI_MEMORY_DESCRIPTOR));
    CHECK("allocation is rounded to whole pages",
        plan.CapacityBytes ==
            plan.AllocationPages * 4096);

    status = WinOSAltCalculateMapBufferPlan(
        1, sizeof(EFI_MEMORY_DESCRIPTOR), 8, &changed_plan);
    expected_descriptors = 1;
    CHECK("rounds partial descriptor sizing upward",
        status == EFI_SUCCESS &&
        changed_plan.RequiredDescriptors == expected_descriptors);

    CHECK("rejects zero required bytes",
        WinOSAltCalculateMapBufferPlan(
            0, sizeof(EFI_MEMORY_DESCRIPTOR), 8, &changed_plan) ==
                EFI_INVALID_PARAMETER);
    CHECK("requires nonzero descriptor-growth headroom",
        WinOSAltCalculateMapBufferPlan(
            1024, sizeof(EFI_MEMORY_DESCRIPTOR), 0,
            &changed_plan) == EFI_INVALID_PARAMETER);
    CHECK("rejects zero descriptor stride",
        WinOSAltCalculateMapBufferPlan(
            1024, 0, 8, &changed_plan) == EFI_INVALID_PARAMETER);
    CHECK("rejects undersized descriptor stride",
        WinOSAltCalculateMapBufferPlan(
            1024, sizeof(UINT64), 8, &changed_plan) ==
                EFI_INVALID_PARAMETER);
    CHECK("rejects misaligned descriptor stride",
        WinOSAltCalculateMapBufferPlan(
            1024, sizeof(EFI_MEMORY_DESCRIPTOR) + 1, 8,
            &changed_plan) == EFI_INVALID_PARAMETER);
    CHECK("rejects descriptor-headroom arithmetic overflow",
        WinOSAltCalculateMapBufferPlan(
            4096, sizeof(EFI_MEMORY_DESCRIPTOR),
            (UINTN)~(UINTN)0, &changed_plan) ==
                EFI_OUT_OF_RESOURCES);

    WinOSAltMapBufferInitialize(&buffer);
    CHECK("adopts caller allocation before EBS",
        WinOSAltAdoptMapBuffer(
            0x200000, plan.AllocationPages, &plan, &buffer) ==
                EFI_SUCCESS &&
        buffer.Owned && !buffer.ExitBootServicesAttempted);
    CHECK("replacement/growth is permitted before latch",
        WinOSAltMapBufferCanReplace(&buffer));
    CHECK("valid map snapshot fits prepared buffer",
        WinOSAltValidateMapBufferResult(
            &buffer, plan.RequiredBytes, plan.DescriptorSize) ==
                EFI_SUCCESS);
    CHECK("capacity exhaustion fails closed",
        WinOSAltValidateMapBufferResult(
            &buffer, buffer.CapacityBytes + 1,
            plan.DescriptorSize) == EFI_BUFFER_TOO_SMALL);
    CHECK("descriptor stride change fails closed",
        WinOSAltValidateMapBufferResult(
            &buffer, plan.RequiredBytes,
            plan.DescriptorSize + sizeof(UINT64)) ==
                EFI_COMPROMISED_DATA);

    CHECK("growth plan can be calculated before latch",
        WinOSAltCalculateMapBufferPlan(
            plan.RequiredBytes + 100 * plan.DescriptorSize,
            plan.DescriptorSize, plan.HeadroomDescriptors,
            &changed_plan) == EFI_SUCCESS &&
        changed_plan.CapacityBytes >= plan.CapacityBytes);
    CHECK("larger replacement plan is distinct",
        changed_plan.AllocationPages > plan.AllocationPages);

    CHECK("first EBS boundary freezes buffer",
        WinOSAltMapBufferMarkExitAttempted(&buffer) &&
        buffer.ExitBootServicesAttempted);
    CHECK("cannot replace or grow after latch",
        !WinOSAltMapBufferCanReplace(&buffer));
    CHECK("cannot release owned buffer after latch",
        !WinOSAltMapBufferCanRelease(&buffer));
    CHECK("repeated latch transition is rejected",
        !WinOSAltMapBufferMarkExitAttempted(&buffer));
    CHECK("same fixed buffer remains usable for retry snapshot",
        WinOSAltValidateMapBufferResult(
            &buffer, plan.RequiredBytes, plan.DescriptorSize) ==
                EFI_SUCCESS);
    CHECK("retry requiring more capacity fails without replacement",
        WinOSAltValidateMapBufferResult(
            &buffer, buffer.CapacityBytes + plan.DescriptorSize,
            plan.DescriptorSize) == EFI_BUFFER_TOO_SMALL);
    CHECK("failed post-latch validation preserves ownership",
        buffer.Owned && buffer.PhysicalBase == 0x200000 &&
        buffer.AllocationPages == plan.AllocationPages);

    WinOSAltMapBufferInitialize(&buffer);
    CHECK("release is allowed before latch",
        WinOSAltAdoptMapBuffer(
            0x300000, plan.AllocationPages, &plan, &buffer) ==
                EFI_SUCCESS &&
        WinOSAltMapBufferCanRelease(&buffer));
    CHECK("ownership clears only after confirmed release",
        WinOSAltMapBufferRecordReleased(&buffer) &&
        !buffer.Owned && buffer.PhysicalBase == 0 &&
        buffer.AllocationPages == 0);
    CHECK("released buffer cannot be reused or released twice",
        !WinOSAltMapBufferCanReplace(&buffer) &&
        !WinOSAltMapBufferRecordReleased(&buffer));

    WinOSAltMapBufferInitialize(&buffer);
    CHECK("rejects unaligned allocation base",
        WinOSAltAdoptMapBuffer(
            0x300001, plan.AllocationPages, &plan, &buffer) ==
                EFI_INVALID_PARAMETER);
    CHECK("rejects allocation smaller than planned capacity",
        WinOSAltAdoptMapBuffer(
            0x300000, plan.AllocationPages - 1, &plan, &buffer) ==
                EFI_INVALID_PARAMETER);

    printf("MapBufferPreparationValidation: %s (%llu failures)\n",
        gFailures == 0 ? "PASS" : "FAIL",
        (unsigned long long)gFailures);
    return gFailures == 0 ? 0 : 1;
}
