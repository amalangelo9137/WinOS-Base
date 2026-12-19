#ifndef WINOS_ALT_HANDOFF_LAYOUT_H
#define WINOS_ALT_HANDOFF_LAYOUT_H

#include <stdbool.h>
#include <stdint.h>

#include "../Boot/WinOSBootProtocol.h"

#define WINOS_ALT_HANDOFF_PAGE_SIZE 4096ULL
#define WINOS_ALT_HANDOFF_KERNEL_STACK_USABLE_PAGES 64ULL
#define WINOS_ALT_HANDOFF_KERNEL_STACK_GUARD_PAGES 1ULL
#define WINOS_ALT_HANDOFF_KERNEL_STACK_TOTAL_PAGES \
    (WINOS_ALT_HANDOFF_KERNEL_STACK_USABLE_PAGES + \
     (2ULL * WINOS_ALT_HANDOFF_KERNEL_STACK_GUARD_PAGES))

typedef struct WINOS_ALT_HANDOFF_LAYOUT {
    uint64_t BootInfoPages;
    uint64_t ArchitectureStatePages;
    uint64_t MemoryMapDescriptorCapacity;
    uint64_t MemoryMapBytes;
    uint64_t MemoryMapPages;
    uint64_t KernelStackUsablePages;
    uint64_t KernelStackGuardPages;
    uint64_t KernelStackTotalPages;
    uint64_t TotalAllocationPages;
} WINOS_ALT_HANDOFF_LAYOUT;

/*
 * Plan page-isolated v3 handoff storage. Each metadata object receives its
 * own allocation; the kernel stack receives one allocation with one unmapped
 * guard page at each end. DescriptorCapacity is derived from the already
 * allocated EFI map buffer's byte capacity and descriptor stride.
 *
 * This function allocates nothing and does not authorize EBS, CR3 activation,
 * or kernel entry.
 */
bool WinOSAltPlanHandoffLayout(
    uint64_t EfiMapBufferCapacityBytes,
    uint64_t EfiDescriptorSize,
    WINOS_ALT_HANDOFF_LAYOUT* Layout);

#endif
