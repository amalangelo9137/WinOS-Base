#include <Uefi.h>

#include <stdio.h>
#include <string.h>

#include "TransitionStack.h"

#define TEST_PAGE_SIZE 4096ULL
#define TEST_PHYSICAL_LIMIT (1ULL << 48)
#define TEST_CANONICAL_LIMIT 0x0000800000000000ULL

__declspec(align(4096)) static UINT8 gStackMemory[
    WINOS_ALT_STACK_TOTAL_PAGES * TEST_PAGE_SIZE];

static EFI_PHYSICAL_ADDRESS gReturnedAddress;
static EFI_PHYSICAL_ADDRESS gObservedCeiling;
static EFI_ALLOCATE_TYPE gObservedType;
static EFI_MEMORY_TYPE gObservedMemoryType;
static UINTN gObservedPages;
static UINTN gAllocateCalls;
static UINTN gFreeCalls;
static EFI_STATUS gAllocateStatus;
static EFI_STATUS gFreeStatus;

static EFI_STATUS EFIAPI MockAllocatePages(
    EFI_ALLOCATE_TYPE Type,
    EFI_MEMORY_TYPE MemoryType,
    UINTN Pages,
    EFI_PHYSICAL_ADDRESS* Memory)
{
    ++gAllocateCalls;
    gObservedType = Type;
    gObservedMemoryType = MemoryType;
    gObservedPages = Pages;
    gObservedCeiling = *Memory;

    if (EFI_ERROR(gAllocateStatus))
        return gAllocateStatus;

    *Memory = gReturnedAddress;
    return EFI_SUCCESS;
}

static EFI_STATUS EFIAPI MockFreePages(
    EFI_PHYSICAL_ADDRESS Memory,
    UINTN Pages)
{
    (void)Memory;
    (void)Pages;
    ++gFreeCalls;
    return gFreeStatus;
}

static unsigned int gAssertions;
static unsigned int gFailures;

static void Check(const char* Name, BOOLEAN Passed)
{
    ++gAssertions;
    if (Passed) {
        printf("PASS: %s\n", Name);
    } else {
        ++gFailures;
        printf("FAIL: %s\n", Name);
    }
}

static void ResetMocks(void)
{
    gReturnedAddress = (EFI_PHYSICAL_ADDRESS)(UINTN)gStackMemory;
    gObservedCeiling = 0;
    gObservedType = AllocateAnyPages;
    gObservedMemoryType = EfiReservedMemoryType;
    gObservedPages = 0;
    gAllocateCalls = 0;
    gFreeCalls = 0;
    gAllocateStatus = EFI_SUCCESS;
    gFreeStatus = EFI_SUCCESS;
}

int main(void)
{
    EFI_BOOT_SERVICES services;
    WINOS_ALT_TRANSITION_STACK stack;
    EFI_STATUS status;
    UINT64 lowest_base;
    UINT64 canonical_edge_base;

    memset(&services, 0, sizeof(services));
    services.AllocatePages = MockAllocatePages;
    services.FreePages = MockFreePages;

    printf("WinOS EFI-Alt transition-stack allocation validation\n");

    ResetMocks();
    memset(&stack, 0xCC, sizeof(stack));
    status = WinOSAltAllocateTransitionStack(
        &services, TEST_PHYSICAL_LIMIT, &stack);
    Check("valid-allocation-succeeds", status == EFI_SUCCESS);
    Check("uses-AllocateMaxAddress", gObservedType == AllocateMaxAddress);
    Check("uses-EfiLoaderData", gObservedMemoryType == EfiLoaderData);
    Check("requests-exact-66-pages",
        gObservedPages == (UINTN)WINOS_ALT_STACK_TOTAL_PAGES);
    Check("bounds-maximum-base-by-complete-allocation-size",
        gObservedCeiling == TEST_CANONICAL_LIMIT - WINOS_ALT_STACK_ALLOCATION_SIZE);
    Check("records-complete-owned-allocation",
        stack.AllocationOwned && stack.PhysicalAddressLimitExclusive == TEST_PHYSICAL_LIMIT &&
        stack.AllocationBase == gReturnedAddress &&
        stack.AllocationPages == (UINTN)WINOS_ALT_STACK_TOTAL_PAGES);
    Check("records-usable-stack-and-guard-layout",
        stack.LowerGuardPhysicalBase == stack.AllocationBase &&
        stack.UsablePhysicalBase == stack.AllocationBase + TEST_PAGE_SIZE &&
        stack.UsableSize == WINOS_ALT_STACK_USABLE_SIZE &&
        stack.UsableTop == stack.UsablePhysicalBase + stack.UsableSize &&
        stack.UpperGuardPhysicalBase == stack.UsableTop);
    Check("validates-complete-allocation",
        WinOSAltValidateTransitionStack(&stack));
    Check("does-not-free-successful-allocation", gFreeCalls == 0);

    status = WinOSAltReleaseTransitionStack(&services, &stack);
    Check("release-succeeds", status == EFI_SUCCESS);
    Check("successful-release-clears-ownership",
        !stack.AllocationOwned && stack.AllocationPages == 0 &&
        stack.AllocationBase == 0);

    ResetMocks();
    lowest_base = (1ULL << 36) - WINOS_ALT_STACK_ALLOCATION_SIZE;
    gReturnedAddress = lowest_base;
    status = WinOSAltAllocateTransitionStack(
        &services, (1ULL << 36), &stack);
    Check("accepts-minimum-physical-limit-boundary",
        status == EFI_SUCCESS && WinOSAltValidateTransitionStack(&stack));

    ResetMocks();
    canonical_edge_base =
        TEST_CANONICAL_LIMIT - WINOS_ALT_STACK_ALLOCATION_SIZE;
    gReturnedAddress = canonical_edge_base;
    status = WinOSAltAllocateTransitionStack(
        &services, TEST_PHYSICAL_LIMIT, &stack);
    Check("accepts-allocation-ending-at-lower-canonical-boundary",
        status == EFI_SUCCESS && WinOSAltValidateTransitionStack(&stack));

    ResetMocks();
    gReturnedAddress = TEST_CANONICAL_LIMIT - TEST_PAGE_SIZE;
    status = WinOSAltAllocateTransitionStack(
        &services, TEST_PHYSICAL_LIMIT, &stack);
    Check("rejects-allocation-crossing-lower-canonical-boundary",
        status == EFI_COMPROMISED_DATA);
    Check("canonical-overrun-attempts-rollback", gFreeCalls == 1);

    ResetMocks();
    gReturnedAddress = (EFI_PHYSICAL_ADDRESS)(UINTN)gStackMemory + 1ULL;
    status = WinOSAltAllocateTransitionStack(
        &services, TEST_PHYSICAL_LIMIT, &stack);
    Check("rejects-misaligned-firmware-result",
        status == EFI_COMPROMISED_DATA);
    Check("misaligned-result-attempts-rollback", gFreeCalls == 1);

    ResetMocks();
    gReturnedAddress = (EFI_PHYSICAL_ADDRESS)(UINTN)gStackMemory + 1ULL;
    gFreeStatus = EFI_DEVICE_ERROR;
    status = WinOSAltAllocateTransitionStack(
        &services, TEST_PHYSICAL_LIMIT, &stack);
    Check("rollback-error-propagates", status == EFI_DEVICE_ERROR);
    Check("rollback-error-retains-exact-allocation-ownership",
        stack.AllocationOwned &&
        stack.AllocationBase == gReturnedAddress &&
        stack.AllocationPages == (UINTN)WINOS_ALT_STACK_TOTAL_PAGES &&
        stack.PhysicalAddressLimitExclusive == TEST_PHYSICAL_LIMIT);
    gFreeStatus = EFI_SUCCESS;
    status = WinOSAltReleaseTransitionStack(&services, &stack);
    Check("retained-malformed-allocation-can-be-explicitly-released",
        status == EFI_SUCCESS && !stack.AllocationOwned);

    ResetMocks();
    gAllocateStatus = EFI_OUT_OF_RESOURCES;
    status = WinOSAltAllocateTransitionStack(
        &services, TEST_PHYSICAL_LIMIT, &stack);
    Check("allocation-error-propagates", status == EFI_OUT_OF_RESOURCES);
    Check("allocation-error-leaves-no-owned-pages",
        !stack.AllocationOwned && stack.AllocationPages == 0);

    ResetMocks();
    status = WinOSAltAllocateTransitionStack(
        &services, (1ULL << 35), &stack);
    Check("rejects-unsupported-physical-width-limit",
        status == EFI_INVALID_PARAMETER);
    Check("invalid-limit-does-not-call-allocator", gAllocateCalls == 0);

    ResetMocks();
    status = WinOSAltAllocateTransitionStack(
        &services, (1ULL << 47) + 4096ULL, &stack);
    Check("rejects-non-power-of-two-physical-limit",
        status == EFI_INVALID_PARAMETER);
    Check("malformed-limit-does-not-call-allocator", gAllocateCalls == 0);

    ResetMocks();
    status = WinOSAltAllocateTransitionStack(
        &services, TEST_PAGE_SIZE, &stack);
    Check("rejects-limit-too-small-for-stack",
        status == EFI_INVALID_PARAMETER || status == EFI_OUT_OF_RESOURCES);
    Check("undersized-limit-does-not-call-allocator",
        gAllocateCalls == 0);

    ResetMocks();
    status = WinOSAltAllocateTransitionStack(
        NULL, TEST_PHYSICAL_LIMIT, &stack);
    Check("rejects-null-boot-services", status == EFI_INVALID_PARAMETER);

    ResetMocks();
    status = WinOSAltAllocateTransitionStack(
        &services, TEST_PHYSICAL_LIMIT, NULL);
    Check("rejects-null-stack-output", status == EFI_INVALID_PARAMETER);

    Check("validator-rejects-null-stack",
        !WinOSAltValidateTransitionStack(NULL));

    printf("Assertions: %u, Failures: %u\n", gAssertions, gFailures);
    return gFailures == 0 ? 0 : 1;
}
