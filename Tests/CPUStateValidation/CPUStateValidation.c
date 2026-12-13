#include <stdio.h>
#include <string.h>

#include "CpuState.h"

#define TEST_CR0_PG       (1ULL << 31)
#define TEST_CR0_WP       (1ULL << 16)
#define TEST_CR4_LA57     (1ULL << 12)
#define TEST_CR4_PCIDE    (1ULL << 17)
#define TEST_CR4_PKE      (1ULL << 22)
#define TEST_CR4_CET      (1ULL << 23)
#define TEST_CR4_PKS      (1ULL << 24)
#define TEST_EFER_LMA     (1ULL << 10)
#define TEST_EFER_NXE     (1ULL << 11)
#define TEST_NX_BIT       (1U << 20)

static unsigned int gAssertions;
static unsigned int gFailures;

static void Check(
    const char* Name,
    WINOS_ALT_CPU_STATUS Expected,
    WINOS_ALT_CPU_STATUS Actual)
{
    ++gAssertions;
    if (Expected == Actual) {
        printf("PASS: %s\n", Name);
    } else {
        ++gFailures;
        printf("FAIL: %s (expected %u, got %u)\n",
            Name, (unsigned int)Expected, (unsigned int)Actual);
    }
}

static WINOS_ALT_CPU_STATE ValidState(void)
{
    WINOS_ALT_CPU_STATE state;
    memset(&state, 0, sizeof(state));
    state.MaximumExtendedLeaf = 0x80000008U;
    state.ExtendedFeatureEdx = TEST_NX_BIT;
    state.PhysicalAddressBits = 48U;
    state.PhysicalAddressLimitExclusive = 1ULL << 48;
    state.Cr0 = TEST_CR0_PG | TEST_CR0_WP;
    state.Cr4 = 0;
    state.Efer = TEST_EFER_LMA | TEST_EFER_NXE;
    return state;
}

int main(void)
{
    WINOS_ALT_CPU_STATE state;

    printf("WinOS independent producer CPU-state validation tests\n");

    state = ValidState();
    Check("accept-valid-48-bit-state", WINOS_ALT_CPU_OK,
        WinOSAltCpuValidateState(&state));

    state = ValidState();
    state.PhysicalAddressBits = 36U;
    state.PhysicalAddressLimitExclusive = 1ULL << 36;
    Check("accept-minimum-36-bit-width", WINOS_ALT_CPU_OK,
        WinOSAltCpuValidateState(&state));

    state = ValidState();
    state.PhysicalAddressBits = 52U;
    state.PhysicalAddressLimitExclusive = 1ULL << 52;
    Check("accept-maximum-52-bit-width", WINOS_ALT_CPU_OK,
        WinOSAltCpuValidateState(&state));

    Check("reject-null-state", WINOS_ALT_CPU_INVALID_ARGUMENT,
        WinOSAltCpuValidateState(NULL));

    state = ValidState();
    state.MaximumExtendedLeaf = 0x80000000U;
    Check("reject-missing-extended-feature-leaf",
        WINOS_ALT_CPU_EXTENDED_CPUID_UNAVAILABLE,
        WinOSAltCpuValidateState(&state));

    state = ValidState();
    state.MaximumExtendedLeaf = 0x80000001U;
    Check("reject-missing-physical-width-leaf",
        WINOS_ALT_CPU_PHYSICAL_WIDTH_LEAF_UNAVAILABLE,
        WinOSAltCpuValidateState(&state));

    state = ValidState();
    state.PhysicalAddressBits = 35U;
    state.PhysicalAddressLimitExclusive = 1ULL << 35;
    Check("reject-physical-width-below-36",
        WINOS_ALT_CPU_PHYSICAL_WIDTH_UNSUPPORTED,
        WinOSAltCpuValidateState(&state));

    state = ValidState();
    state.PhysicalAddressBits = 53U;
    state.PhysicalAddressLimitExclusive = 1ULL << 53;
    Check("reject-physical-width-above-52",
        WINOS_ALT_CPU_PHYSICAL_WIDTH_UNSUPPORTED,
        WinOSAltCpuValidateState(&state));

    state = ValidState();
    state.PhysicalAddressLimitExclusive = 1ULL << 47;
    Check("reject-inconsistent-exclusive-physical-limit",
        WINOS_ALT_CPU_PHYSICAL_LIMIT_MISMATCH,
        WinOSAltCpuValidateState(&state));

    state = ValidState();
    state.ExtendedFeatureEdx = 0;
    Check("reject-cpu-without-nx-support", WINOS_ALT_CPU_NX_UNSUPPORTED,
        WinOSAltCpuValidateState(&state));

    state = ValidState();
    state.Cr0 &= ~TEST_CR0_PG;
    Check("reject-paging-disabled", WINOS_ALT_CPU_PAGING_DISABLED,
        WinOSAltCpuValidateState(&state));

    state = ValidState();
    state.Cr0 &= ~TEST_CR0_WP;
    Check("reject-write-protect-disabled",
        WINOS_ALT_CPU_WRITE_PROTECT_DISABLED,
        WinOSAltCpuValidateState(&state));

    state = ValidState();
    state.Cr4 |= TEST_CR4_LA57;
    Check("reject-five-level-paging-active",
        WINOS_ALT_CPU_FIVE_LEVEL_PAGING_ACTIVE,
        WinOSAltCpuValidateState(&state));

    state = ValidState();
    state.Cr4 |= TEST_CR4_PCIDE;
    Check("reject-pcid-active", WINOS_ALT_CPU_PCID_ACTIVE,
        WinOSAltCpuValidateState(&state));

    state = ValidState();
    state.Cr4 |= TEST_CR4_PKE;
    Check("reject-pke-active", WINOS_ALT_CPU_PKE_ACTIVE,
        WinOSAltCpuValidateState(&state));

    state = ValidState();
    state.Cr4 |= TEST_CR4_CET;
    Check("reject-cet-active", WINOS_ALT_CPU_CET_ACTIVE,
        WinOSAltCpuValidateState(&state));

    state = ValidState();
    state.Cr4 |= TEST_CR4_PKS;
    Check("reject-pks-active", WINOS_ALT_CPU_PKS_ACTIVE,
        WinOSAltCpuValidateState(&state));

    state = ValidState();
    state.Efer &= ~TEST_EFER_LMA;
    Check("reject-long-mode-inactive",
        WINOS_ALT_CPU_LONG_MODE_INACTIVE,
        WinOSAltCpuValidateState(&state));

    state = ValidState();
    state.Efer &= ~TEST_EFER_NXE;
    Check("reject-nxe-disabled", WINOS_ALT_CPU_NXE_DISABLED,
        WinOSAltCpuValidateState(&state));

    state = ValidState();
    state.Cr4 |= (1ULL << 5); /* PAE is expected in long mode. */
    Check("allow-required-or-unrestricted-cr4-bits",
        WINOS_ALT_CPU_OK, WinOSAltCpuValidateState(&state));

    printf("Assertions: %u, Failures: %u\n", gAssertions, gFailures);
    return gFailures == 0 ? 0 : 1;
}
