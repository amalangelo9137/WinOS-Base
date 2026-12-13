#include "CpuState.h"

#include <intrin.h>

#define WINOS_ALT_CPUID_PHYSICAL_WIDTH_LEAF 0x80000008U
#define WINOS_ALT_CPUID_FEATURES_LEAF       0x80000001U
#define WINOS_ALT_CPUID_NX_BIT              (1U << 20)

#define WINOS_ALT_CR0_WP                    (1ULL << 16)
#define WINOS_ALT_CR0_PG                    (1ULL << 31)

#define WINOS_ALT_CR4_LA57                  (1ULL << 12)
#define WINOS_ALT_CR4_PCIDE                 (1ULL << 17)
#define WINOS_ALT_CR4_PKE                   (1ULL << 22)
#define WINOS_ALT_CR4_CET                   (1ULL << 23)
#define WINOS_ALT_CR4_PKS                   (1ULL << 24)

#define WINOS_ALT_EFER_LMA                  (1ULL << 10)
#define WINOS_ALT_EFER_NXE                  (1ULL << 11)

static VOID WinOSAltZeroCpuState(WINOS_ALT_CPU_STATE* State)
{
    volatile UINT8* bytes = (volatile UINT8*)State;
    UINTN remaining = sizeof(*State);

    while (remaining != 0) {
        *bytes++ = 0;
        --remaining;
    }
}

WINOS_ALT_CPU_STATUS EFIAPI WinOSAltCpuValidateState(
    const WINOS_ALT_CPU_STATE* State)
{
    UINT64 expected_physical_limit;

    if (State == NULL)
        return WINOS_ALT_CPU_INVALID_ARGUMENT;

    if (State->MaximumExtendedLeaf < WINOS_ALT_CPUID_FEATURES_LEAF)
        return WINOS_ALT_CPU_EXTENDED_CPUID_UNAVAILABLE;

    if (State->MaximumExtendedLeaf < WINOS_ALT_CPUID_PHYSICAL_WIDTH_LEAF)
        return WINOS_ALT_CPU_PHYSICAL_WIDTH_LEAF_UNAVAILABLE;

    if (State->PhysicalAddressBits < 36U ||
        State->PhysicalAddressBits > 52U)
        return WINOS_ALT_CPU_PHYSICAL_WIDTH_UNSUPPORTED;

    expected_physical_limit = 1ULL << State->PhysicalAddressBits;
    if (State->PhysicalAddressLimitExclusive != expected_physical_limit)
        return WINOS_ALT_CPU_PHYSICAL_LIMIT_MISMATCH;

    if ((State->ExtendedFeatureEdx & WINOS_ALT_CPUID_NX_BIT) == 0)
        return WINOS_ALT_CPU_NX_UNSUPPORTED;

    if ((State->Cr0 & WINOS_ALT_CR0_PG) == 0)
        return WINOS_ALT_CPU_PAGING_DISABLED;

    if ((State->Cr0 & WINOS_ALT_CR0_WP) == 0)
        return WINOS_ALT_CPU_WRITE_PROTECT_DISABLED;

    if ((State->Cr4 & WINOS_ALT_CR4_LA57) != 0)
        return WINOS_ALT_CPU_FIVE_LEVEL_PAGING_ACTIVE;

    if ((State->Cr4 & WINOS_ALT_CR4_PCIDE) != 0)
        return WINOS_ALT_CPU_PCID_ACTIVE;

    if ((State->Cr4 & WINOS_ALT_CR4_PKE) != 0)
        return WINOS_ALT_CPU_PKE_ACTIVE;

    if ((State->Cr4 & WINOS_ALT_CR4_CET) != 0)
        return WINOS_ALT_CPU_CET_ACTIVE;

    if ((State->Cr4 & WINOS_ALT_CR4_PKS) != 0)
        return WINOS_ALT_CPU_PKS_ACTIVE;

    if ((State->Efer & WINOS_ALT_EFER_LMA) == 0)
        return WINOS_ALT_CPU_LONG_MODE_INACTIVE;

    if ((State->Efer & WINOS_ALT_EFER_NXE) == 0)
        return WINOS_ALT_CPU_NXE_DISABLED;

    return WINOS_ALT_CPU_OK;
}

WINOS_ALT_CPU_STATUS EFIAPI WinOSAltCpuReadAndValidate(
    WINOS_ALT_CPU_STATE* State)
{
    int registers[4];

    if (State == NULL)
        return WINOS_ALT_CPU_INVALID_ARGUMENT;

    WinOSAltZeroCpuState(State);

    __cpuid(registers, (int)0x80000000U);
    State->MaximumExtendedLeaf = (UINT32)registers[0];

    if (State->MaximumExtendedLeaf < WINOS_ALT_CPUID_FEATURES_LEAF)
        return WINOS_ALT_CPU_EXTENDED_CPUID_UNAVAILABLE;

    __cpuidex(registers, (int)WINOS_ALT_CPUID_FEATURES_LEAF, 0);
    State->ExtendedFeatureEdx = (UINT32)registers[3];

    if (State->MaximumExtendedLeaf < WINOS_ALT_CPUID_PHYSICAL_WIDTH_LEAF)
        return WINOS_ALT_CPU_PHYSICAL_WIDTH_LEAF_UNAVAILABLE;

    __cpuidex(registers, (int)WINOS_ALT_CPUID_PHYSICAL_WIDTH_LEAF, 0);
    State->PhysicalAddressBits = (UINT8)((UINT32)registers[0] & 0xFFU);

    if (State->PhysicalAddressBits >= 1U &&
        State->PhysicalAddressBits <= 63U) {
        State->PhysicalAddressLimitExclusive =
            1ULL << State->PhysicalAddressBits;
    }

    State->Cr0 = (UINT64)__readcr0();
    State->Cr4 = (UINT64)__readcr4();
    State->Efer = (UINT64)__readmsr(0xC0000080UL);

    return WinOSAltCpuValidateState(State);
}
