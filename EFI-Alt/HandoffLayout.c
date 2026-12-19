#include "HandoffLayout.h"

#define WINOS_ALT_UINT64_MAX (~(uint64_t)0)

static bool WinOSAltAddNoOverflow(uint64_t A, uint64_t B, uint64_t* Result)
{
    if (Result == 0 || A > WINOS_ALT_UINT64_MAX - B)
        return false;
    *Result = A + B;
    return true;
}

static bool WinOSAltMultiplyNoOverflow(
    uint64_t A, uint64_t B, uint64_t* Result)
{
    if (Result == 0 || (A != 0 && B > WINOS_ALT_UINT64_MAX / A))
        return false;
    *Result = A * B;
    return true;
}

bool WinOSAltPlanHandoffLayout(
    uint64_t EfiMapBufferCapacityBytes,
    uint64_t EfiDescriptorSize,
    WINOS_ALT_HANDOFF_LAYOUT* Layout)
{
    WINOS_ALT_HANDOFF_LAYOUT plan = { 0 };
    uint64_t rounded_bytes;

    if (Layout == 0)
        return false;

    if (EfiMapBufferCapacityBytes == 0 ||
        EfiDescriptorSize < 40ULL ||
        (EfiDescriptorSize % sizeof(uint64_t)) != 0 ||
        EfiMapBufferCapacityBytes < EfiDescriptorSize)
        return false;

    plan.BootInfoPages = 1;
    plan.ArchitectureStatePages = 1;
    plan.MemoryMapDescriptorCapacity =
        EfiMapBufferCapacityBytes / EfiDescriptorSize;
    if (plan.MemoryMapDescriptorCapacity == 0 ||
        !WinOSAltMultiplyNoOverflow(
            plan.MemoryMapDescriptorCapacity,
            sizeof(WINOS_MEMORY_REGION),
            &plan.MemoryMapBytes))
        return false;

    if (!WinOSAltAddNoOverflow(
            plan.MemoryMapBytes,
            WINOS_ALT_HANDOFF_PAGE_SIZE - 1ULL,
            &rounded_bytes))
        return false;

    plan.MemoryMapPages = rounded_bytes / WINOS_ALT_HANDOFF_PAGE_SIZE;
    if (plan.MemoryMapPages == 0)
        return false;

    plan.KernelStackUsablePages =
        WINOS_ALT_HANDOFF_KERNEL_STACK_USABLE_PAGES;
    plan.KernelStackGuardPages =
        WINOS_ALT_HANDOFF_KERNEL_STACK_GUARD_PAGES;
    plan.KernelStackTotalPages =
        WINOS_ALT_HANDOFF_KERNEL_STACK_TOTAL_PAGES;

    if (!WinOSAltAddNoOverflow(
            plan.BootInfoPages, plan.ArchitectureStatePages,
            &plan.TotalAllocationPages) ||
        !WinOSAltAddNoOverflow(
            plan.TotalAllocationPages, plan.MemoryMapPages,
            &plan.TotalAllocationPages) ||
        !WinOSAltAddNoOverflow(
            plan.TotalAllocationPages, plan.KernelStackTotalPages,
            &plan.TotalAllocationPages))
        return false;

    *Layout = plan;
    return true;
}
