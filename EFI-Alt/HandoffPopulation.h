#ifndef WINOS_ALT_HANDOFF_POPULATION_H
#define WINOS_ALT_HANDOFF_POPULATION_H

#include <Uefi.h>

#include "BootstrapArenaUefi.h"
#include "BootstrapRoot.h"
#include "HandoffResources.h"
#include "GopSnapshot.h"
#include "TransitionStack.h"

/*
 * Translate one exact EFI memory-map snapshot and populate the protocol-v3
 * boot-info and x86-64 state records. This is a producer-side, allocation-free
 * operation; it does not call firmware or change the active page tables.
 */
EFI_STATUS EFIAPI WinOSAltPopulateProtocolV3Handoff(
    const VOID* MemoryMap,
    UINTN MemoryMapSize,
    UINTN DescriptorSize,
    UINT32 DescriptorVersion,
    const WINOS_ALT_BOOTSTRAP_ARENA* Arena,
    const WINOS_ALT_BOOTSTRAP_ROOT_PAGE* Root,
    const WINOS_ALT_TRANSITION_STACK* TransitionStack,
    const WINOS_ALT_HANDOFF_RESOURCES* Resources,
    const WINOS_ALT_GOP_SNAPSHOT* Framebuffer,
    WINOS_MEMORY_REGION* Regions,
    UINTN RegionCapacity,
    WINOS_BOOT_INFO* BootInfo,
    WINOS_BOOT_X86_64_STATE* ArchitectureState,
    UINTN* RegionCount);


/*
 * Independently validates the published v3 records and translated memory map
 * against the exact EFI snapshot and the producer-owned backing allocations.
 */
EFI_STATUS EFIAPI WinOSAltValidatePopulatedProtocolV3Handoff(
    const VOID* MemoryMap,
    UINTN MemoryMapSize,
    UINTN DescriptorSize,
    UINT32 DescriptorVersion,
    const WINOS_ALT_BOOTSTRAP_ARENA* Arena,
    const WINOS_ALT_BOOTSTRAP_ROOT_PAGE* Root,
    const WINOS_ALT_TRANSITION_STACK* TransitionStack,
    const WINOS_ALT_HANDOFF_RESOURCES* Resources,
    const WINOS_ALT_GOP_SNAPSHOT* Framebuffer,
    const WINOS_MEMORY_REGION* Regions,
    UINTN RegionCount,
    const WINOS_BOOT_INFO* BootInfo,
    const WINOS_BOOT_X86_64_STATE* ArchitectureState);

#endif
