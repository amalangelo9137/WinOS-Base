#ifndef WINOS_ALT_BOOTSTRAP_ROOT_H
#define WINOS_ALT_BOOTSTRAP_ROOT_H

#include <Uefi.h>

#include "BootstrapArenaUefi.h"

typedef struct WINOS_ALT_BOOTSTRAP_ROOT_PAGE {
    EFI_PHYSICAL_ADDRESS RootPhysicalAddress;
    EFI_VIRTUAL_ADDRESS RootVirtualAddress;
    EFI_PHYSICAL_ADDRESS PoolPhysicalBase;
    UINT64 PoolSize;
    UINT64 PoolPageCount;
    UINT64 RootPageIndex;
    BOOLEAN Selected;
} WINOS_ALT_BOOTSTRAP_ROOT_PAGE;

/*
 * Select pool page zero as the producer PML4 root. The arena allocator has
 * already zeroed the complete arena; this function records ownership only.
 * The root is identity-addressed and remains inside the kernel VMM pool.
 */
EFI_STATUS EFIAPI WinOSAltSelectProducerRootPage(
    const WINOS_ALT_BOOTSTRAP_ARENA* Arena,
    WINOS_ALT_BOOTSTRAP_ROOT_PAGE* Root);

/* Re-prove that the recorded root is exactly the selected page in this arena. */
EFI_STATUS EFIAPI WinOSAltValidateProducerRootPage(
    const WINOS_ALT_BOOTSTRAP_ARENA* Arena,
    const WINOS_ALT_BOOTSTRAP_ROOT_PAGE* Root);

#endif
