#ifndef WINOS_ALT_CPU_STATE_H
#define WINOS_ALT_CPU_STATE_H

#include <Uefi.h>

/*
 * Read-only snapshot of the processor state required by the independent
 * x86-64 producer. This module never changes CR0, CR4, EFER, paging, or IF.
 */
typedef struct WINOS_ALT_CPU_STATE {
    UINT32 MaximumExtendedLeaf;
    UINT32 ExtendedFeatureEdx;
    UINT8 PhysicalAddressBits;
    UINT64 PhysicalAddressLimitExclusive;
    UINT64 Cr0;
    UINT64 Cr4;
    UINT64 Efer;
} WINOS_ALT_CPU_STATE;

typedef enum WINOS_ALT_CPU_STATUS {
    WINOS_ALT_CPU_OK = 0,
    WINOS_ALT_CPU_INVALID_ARGUMENT,
    WINOS_ALT_CPU_EXTENDED_CPUID_UNAVAILABLE,
    WINOS_ALT_CPU_PHYSICAL_WIDTH_LEAF_UNAVAILABLE,
    WINOS_ALT_CPU_PHYSICAL_WIDTH_UNSUPPORTED,
    WINOS_ALT_CPU_PHYSICAL_LIMIT_MISMATCH,
    WINOS_ALT_CPU_NX_UNSUPPORTED,
    WINOS_ALT_CPU_PAGING_DISABLED,
    WINOS_ALT_CPU_WRITE_PROTECT_DISABLED,
    WINOS_ALT_CPU_FIVE_LEVEL_PAGING_ACTIVE,
    WINOS_ALT_CPU_PCID_ACTIVE,
    WINOS_ALT_CPU_PKE_ACTIVE,
    WINOS_ALT_CPU_CET_ACTIVE,
    WINOS_ALT_CPU_PKS_ACTIVE,
    WINOS_ALT_CPU_LONG_MODE_INACTIVE,
    WINOS_ALT_CPU_NXE_DISABLED
} WINOS_ALT_CPU_STATUS;

/*
 * Captures CPUID, CR0, CR4, and EFER from the current processor, then applies
 * the same validation used by the synthetic test harness. Requires execution
 * in the privileged x86-64 firmware environment.
 */
WINOS_ALT_CPU_STATUS EFIAPI WinOSAltCpuReadAndValidate(
    WINOS_ALT_CPU_STATE* State);

/* Pure validator: safe to exercise with synthetic snapshots in host tests. */
WINOS_ALT_CPU_STATUS EFIAPI WinOSAltCpuValidateState(
    const WINOS_ALT_CPU_STATE* State);

#endif
