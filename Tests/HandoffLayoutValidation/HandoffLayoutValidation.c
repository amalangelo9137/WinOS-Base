#include <stdio.h>
#include <string.h>

#include "HandoffLayout.h"

static unsigned int gAssertions;
static unsigned int gFailures;

static void Check(const char* Name, int Passed)
{
    ++gAssertions;
    if (Passed)
        printf("PASS: %s\n", Name);
    else {
        ++gFailures;
        printf("FAIL: %s\n", Name);
    }
}

int main(void)
{
    WINOS_ALT_HANDOFF_LAYOUT layout;
    int valid;

    memset(&layout, 0, sizeof(layout));
    valid = WinOSAltPlanHandoffLayout(4096ULL, 48ULL, &layout);
    Check("accepts-valid-efi-map-buffer", valid);
    Check("allocates-page-isolated-boot-info-and-architecture-state",
        layout.BootInfoPages == 1 && layout.ArchitectureStatePages == 1);
    Check("sizes-map-array-for-full-descriptor-capacity",
        layout.MemoryMapDescriptorCapacity == 85 &&
        layout.MemoryMapBytes == 85ULL * sizeof(WINOS_MEMORY_REGION) &&
        layout.MemoryMapPages == 1);
    Check("plans-kernel-stack-with-two-guard-pages",
        layout.KernelStackUsablePages == 64 &&
        layout.KernelStackGuardPages == 1 &&
        layout.KernelStackTotalPages == 66);
    Check("total-page-count-is-checked-sum",
        layout.TotalAllocationPages == 69);

    memset(&layout, 0xCC, sizeof(layout));
    valid = WinOSAltPlanHandoffLayout(4096ULL, 40ULL, &layout);
    Check("accepts-minimum-efi-descriptor-stride",
        valid && layout.MemoryMapDescriptorCapacity == 102 &&
        layout.MemoryMapPages == 1);

    Check("rejects-zero-map-capacity",
        !WinOSAltPlanHandoffLayout(0, 48, &layout));
    Check("rejects-short-descriptor",
        !WinOSAltPlanHandoffLayout(4096, 32, &layout));
    Check("rejects-unaligned-descriptor-stride",
        !WinOSAltPlanHandoffLayout(4096, 41, &layout));
    Check("rejects-buffer-smaller-than-one-descriptor",
        !WinOSAltPlanHandoffLayout(47, 48, &layout));
    Check("rejects-null-output",
        !WinOSAltPlanHandoffLayout(4096, 48, 0));

    printf("Assertions: %u, Failures: %u\n", gAssertions, gFailures);
    return gFailures == 0 ? 0 : 1;
}
