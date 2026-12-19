#include "HandoffPopulation.h"

#include "MemoryMapSizing.h"
#include "X64PageTables.h"
#include "GopSnapshot.h"

#define WINOS_ALT_HANDOFF_POPULATION_PAGE_SIZE 4096ULL
#define WINOS_ALT_HANDOFF_POPULATION_CANONICAL_LIMIT 0x0000800000000000ULL

static UINT32 WinOSAltTranslateMemoryType(UINT32 Type)
{
    switch (Type) {
    case EfiConventionalMemory:
        return WINOS_MEMORY_USABLE;
    case EfiBootServicesCode:
    case EfiBootServicesData:
        return WINOS_MEMORY_BOOTLOADER_RECLAIMABLE;
    case EfiACPIReclaimMemory:
        return WINOS_MEMORY_ACPI_RECLAIMABLE;
    case EfiMemoryMappedIO:
    case EfiMemoryMappedIOPortSpace:
        return WINOS_MEMORY_MMIO;
    case EfiUnusableMemory:
        return WINOS_MEMORY_BAD;
    default:
        return WINOS_MEMORY_RESERVED;
    }
}

static BOOLEAN WinOSAltPopulationExtentValid(
    UINT64 Base,
    UINT64 Size,
    UINT64 Limit)
{
    return Size != 0 &&
        (Base & (WINOS_ALT_HANDOFF_POPULATION_PAGE_SIZE - 1ULL)) == 0 &&
        (Size & (WINOS_ALT_HANDOFF_POPULATION_PAGE_SIZE - 1ULL)) == 0 &&
        Base < Limit &&
        Size <= Limit - Base &&
        Base < WINOS_ALT_HANDOFF_POPULATION_CANONICAL_LIMIT &&
        Size <= WINOS_ALT_HANDOFF_POPULATION_CANONICAL_LIMIT - Base;
}

static BOOLEAN WinOSAltValidatePopulationInputs(
    const WINOS_ALT_BOOTSTRAP_ARENA* Arena,
    const WINOS_ALT_BOOTSTRAP_ROOT_PAGE* Root,
    const WINOS_ALT_TRANSITION_STACK* TransitionStack,
    const WINOS_ALT_HANDOFF_RESOURCES* Resources)
{
    UINT64 arena_end;
    UINT64 bitmap_end;
    UINT64 pool_end;
    UINT64 transition_end;
    UINT64 kernel_stack_base;
    UINT64 kernel_stack_size;

    if (Arena == NULL || Root == NULL || TransitionStack == NULL ||
        Resources == NULL ||
        EFI_ERROR(WinOSAltValidateHandoffResources(Resources, NULL, 0)) ||
        EFI_ERROR(WinOSAltValidateProducerRootPage(Arena, Root)) ||
        !Root->Selected ||
        Arena->Plan.TotalPages == 0 ||
        Arena->Plan.TotalPages > (UINT64)(~(UINTN)0) ||
        Arena->AllocationPages != (UINTN)Arena->Plan.TotalPages ||
        Arena->Plan.TotalPages > (~0ULL / WINOS_ALT_HANDOFF_POPULATION_PAGE_SIZE) ||
        Arena->Plan.TotalSize !=
            Arena->Plan.TotalPages * WINOS_ALT_HANDOFF_POPULATION_PAGE_SIZE ||
        !WinOSAltPopulationExtentValid(
            Arena->PhysicalBase, Arena->Plan.TotalSize,
            Resources->PhysicalAddressLimitExclusive))
        return FALSE;

    if (Arena->Plan.BitmapOffset > Arena->Plan.TotalSize ||
        Arena->Plan.BitmapSize == 0 ||
        Arena->Plan.BitmapBackingSize < Arena->Plan.BitmapSize ||
        Arena->Plan.BitmapBackingSize >
            Arena->Plan.TotalSize - Arena->Plan.BitmapOffset)
        return FALSE;
    bitmap_end = Arena->Plan.BitmapOffset + Arena->Plan.BitmapBackingSize;

    if (Arena->Plan.PageTablePoolSize < WINOS_ALT_HANDOFF_POPULATION_PAGE_SIZE ||
        (Arena->Plan.PageTablePoolOffset &
            (WINOS_ALT_HANDOFF_POPULATION_PAGE_SIZE - 1ULL)) != 0 ||
        (Arena->Plan.PageTablePoolSize &
            (WINOS_ALT_HANDOFF_POPULATION_PAGE_SIZE - 1ULL)) != 0 ||
        Arena->Plan.PageTablePoolOffset < bitmap_end ||
        Arena->Plan.PageTablePoolOffset > Arena->Plan.TotalSize ||
        Arena->Plan.PageTablePoolSize >
            Arena->Plan.TotalSize - Arena->Plan.PageTablePoolOffset)
        return FALSE;

    arena_end = Arena->PhysicalBase + Arena->Plan.TotalSize;
    pool_end = Arena->Plan.PageTablePoolOffset + Arena->Plan.PageTablePoolSize;
    if (arena_end < Arena->PhysicalBase ||
        pool_end > Arena->Plan.TotalSize ||
        Arena->Plan.PageTablePoolSize / WINOS_ALT_HANDOFF_POPULATION_PAGE_SIZE == 0)
        return FALSE;

    if (Arena->Plan.PageTablePoolOffset >
            (~0ULL - Arena->PhysicalBase) ||
        Root->PoolPhysicalBase !=
            Arena->PhysicalBase + Arena->Plan.PageTablePoolOffset ||
        Root->PoolSize != Arena->Plan.PageTablePoolSize ||
        Root->PoolPageCount !=
            Arena->Plan.PageTablePoolSize / WINOS_ALT_HANDOFF_POPULATION_PAGE_SIZE ||
        Root->RootPageIndex != 0 ||
        Root->RootPhysicalAddress != Root->PoolPhysicalBase ||
        Root->RootVirtualAddress != Root->RootPhysicalAddress)
        return FALSE;

    if (!TransitionStack->AllocationOwned ||
        TransitionStack->AllocationPages !=
            (UINTN)(64ULL + 2ULL) ||
        TransitionStack->PhysicalAddressLimitExclusive !=
            Resources->PhysicalAddressLimitExclusive ||
        (TransitionStack->AllocationBase &
            (WINOS_ALT_HANDOFF_POPULATION_PAGE_SIZE - 1ULL)) != 0 ||
        TransitionStack->AllocationPages >
            (UINT64)(~0ULL) / WINOS_ALT_HANDOFF_POPULATION_PAGE_SIZE)
        return FALSE;

    transition_end = (UINT64)TransitionStack->AllocationBase +
        (UINT64)TransitionStack->AllocationPages *
            WINOS_ALT_HANDOFF_POPULATION_PAGE_SIZE;
    if (transition_end < (UINT64)TransitionStack->AllocationBase ||
        !WinOSAltPopulationExtentValid(
            TransitionStack->AllocationBase,
            (UINT64)TransitionStack->AllocationPages *
                WINOS_ALT_HANDOFF_POPULATION_PAGE_SIZE,
            Resources->PhysicalAddressLimitExclusive) ||
        TransitionStack->LowerGuardPhysicalBase !=
            TransitionStack->AllocationBase ||
        TransitionStack->UsablePhysicalBase !=
            TransitionStack->AllocationBase +
                WINOS_ALT_HANDOFF_POPULATION_PAGE_SIZE ||
        TransitionStack->UsableSize != 64ULL *
            WINOS_ALT_HANDOFF_POPULATION_PAGE_SIZE ||
        TransitionStack->UsableTop !=
            TransitionStack->UsablePhysicalBase +
                TransitionStack->UsableSize ||
        TransitionStack->UpperGuardPhysicalBase !=
            TransitionStack->AllocationBase +
                65ULL * WINOS_ALT_HANDOFF_POPULATION_PAGE_SIZE ||
        TransitionStack->UsableTop >= transition_end)
        return FALSE;

    if (Resources->KernelStack.AllocationPages != 66U ||
        Resources->KernelStack.PhysicalBase >
            (~0ULL - WINOS_ALT_HANDOFF_POPULATION_PAGE_SIZE))
        return FALSE;
    kernel_stack_base = Resources->KernelStack.PhysicalBase +
        WINOS_ALT_HANDOFF_POPULATION_PAGE_SIZE;
    kernel_stack_size = 64ULL * WINOS_ALT_HANDOFF_POPULATION_PAGE_SIZE;
    if (kernel_stack_size >
            (~0ULL - kernel_stack_base) ||
        kernel_stack_base + kernel_stack_size >
            Resources->KernelStack.PhysicalBase +
                (UINT64)Resources->KernelStack.AllocationPages *
                    WINOS_ALT_HANDOFF_POPULATION_PAGE_SIZE)
        return FALSE;

    return TRUE;
}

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
    UINTN* RegionCount)
{
    WINOS_ALT_MEMORY_MAP_SIZING sizing;
    WINOS_BOOT_INFO boot_info = { 0 };
    WINOS_BOOT_X86_64_STATE architecture_state = { 0 };
    WINOS_ALT_GOP_SNAPSHOT framebuffer_snapshot;
    const UINT8* map_bytes = (const UINT8*)MemoryMap;
    UINTN index;

    if (RegionCount != NULL)
        *RegionCount = 0;

    if (MemoryMap == NULL || Framebuffer == NULL || Regions == NULL || BootInfo == NULL ||
        ArchitectureState == NULL || RegionCount == NULL ||
        DescriptorVersion != EFI_MEMORY_DESCRIPTOR_VERSION ||
        DescriptorSize < sizeof(EFI_MEMORY_DESCRIPTOR) ||
        (DescriptorSize % sizeof(UINT64)) != 0 ||
        RegionCapacity > (UINTN)(~(UINTN)0) / sizeof(WINOS_MEMORY_REGION) ||
        !WinOSAltValidatePopulationInputs(
            Arena, Root, TransitionStack, Resources))
        return EFI_INVALID_PARAMETER;

    if (MemoryMapSize == 0 || MemoryMapSize % DescriptorSize != 0)
        return EFI_COMPROMISED_DATA;

    framebuffer_snapshot = *Framebuffer;
    if (EFI_ERROR(WinOSAltValidateGopSnapshot(
            &framebuffer_snapshot,
            Resources->PhysicalAddressLimitExclusive)) ||
        !framebuffer_snapshot.Valid)
        return EFI_COMPROMISED_DATA;

    if (EFI_ERROR(WinOSAltCalculateMemoryMapSizing(
            MemoryMap, MemoryMapSize, DescriptorSize,
            Resources->PhysicalAddressLimitExclusive, &sizing)))
        return EFI_COMPROMISED_DATA;

    if (sizing.DescriptorCount == 0 ||
        sizing.DescriptorCount > RegionCapacity ||
        sizing.DescriptorCount > Resources->MemoryMapDescriptorCapacity ||
        Resources->MemoryMapBytes !=
            Resources->MemoryMapDescriptorCapacity * sizeof(WINOS_MEMORY_REGION))
        return EFI_OUT_OF_RESOURCES;

    for (index = 0; index < sizing.DescriptorCount; ++index) {
        const EFI_MEMORY_DESCRIPTOR* descriptor =
            (const EFI_MEMORY_DESCRIPTOR*)(
                map_bytes + index * DescriptorSize);
        WINOS_MEMORY_REGION* region = &Regions[index];
        UINT64 length = descriptor->NumberOfPages *
            WINOS_ALT_HANDOFF_POPULATION_PAGE_SIZE;

        region->Base = descriptor->PhysicalStart;
        region->Length = length;
        region->Type = WinOSAltTranslateMemoryType(descriptor->Type);
        region->Reserved = 0;
        region->Attributes = 0;
    }

    boot_info.Magic = WINOS_BOOT_PROTOCOL_MAGIC;
    boot_info.Version = WINOS_BOOT_PROTOCOL_VERSION;
    boot_info.HeaderSize = (UINT32)sizeof(WINOS_BOOT_INFO);
    boot_info.Architecture = WINOS_BOOT_ARCH_X86_64;
    boot_info.MemoryMapAddress = Resources->MemoryMap.PhysicalBase;
    boot_info.MemoryMapCount = sizing.DescriptorCount;
    boot_info.MemoryMapEntrySize = (UINT32)sizeof(WINOS_MEMORY_REGION);
    boot_info.Framebuffer.PhysicalAddress = framebuffer_snapshot.PhysicalBase;
    boot_info.Framebuffer.VirtualAddress = framebuffer_snapshot.PhysicalBase;
    boot_info.Framebuffer.Size = framebuffer_snapshot.Size;
    boot_info.Framebuffer.Width = framebuffer_snapshot.Width;
    boot_info.Framebuffer.Height = framebuffer_snapshot.Height;
    boot_info.Framebuffer.PixelsPerScanLine = framebuffer_snapshot.PixelsPerScanLine;
    switch (framebuffer_snapshot.PixelFormat) {
    case PixelRedGreenBlueReserved8BitPerColor:
        boot_info.Framebuffer.PixelFormat = WINOS_PIXEL_FORMAT_RGB_RESERVED_8;
        break;
    case PixelBlueGreenRedReserved8BitPerColor:
        boot_info.Framebuffer.PixelFormat = WINOS_PIXEL_FORMAT_BGR_RESERVED_8;
        break;
    case PixelBitMask:
        boot_info.Framebuffer.PixelFormat = WINOS_PIXEL_FORMAT_BIT_MASK;
        break;
    default:
        return EFI_UNSUPPORTED;
    }
    boot_info.Framebuffer.Flags = WINOS_FRAMEBUFFER_PRESENT |
        WINOS_FRAMEBUFFER_MAPPED | WINOS_FRAMEBUFFER_WRITABLE;
    boot_info.Framebuffer.RedMask = framebuffer_snapshot.RedMask;
    boot_info.Framebuffer.GreenMask = framebuffer_snapshot.GreenMask;
    boot_info.Framebuffer.BlueMask = framebuffer_snapshot.BlueMask;
    boot_info.Framebuffer.ReservedMask = framebuffer_snapshot.ReservedMask;
    boot_info.BootstrapMemory.PhysicalAddress = Arena->PhysicalBase;
    boot_info.BootstrapMemory.VirtualAddress = Arena->PhysicalBase;
    boot_info.BootstrapMemory.Size = Arena->Plan.TotalSize;
    boot_info.BootstrapMemory.BitmapOffset = Arena->Plan.BitmapOffset;
    boot_info.BootstrapMemory.BitmapSize = Arena->Plan.BitmapSize;
    boot_info.BootstrapMemory.PageTablePoolOffset =
        Arena->Plan.PageTablePoolOffset;
    boot_info.BootstrapMemory.PageTablePoolSize =
        Arena->Plan.PageTablePoolSize;
    boot_info.ArchitectureDataAddress =
        Resources->ArchitectureState.PhysicalBase;
    boot_info.ArchitectureDataSize = sizeof(WINOS_BOOT_X86_64_STATE);

    architecture_state.PageTableRootPhysicalAddress =
        Root->RootPhysicalAddress;
    architecture_state.PageTableRootVirtualAddress =
        Root->RootVirtualAddress;
    architecture_state.StackBase = TransitionStack->UsablePhysicalBase;
    architecture_state.StackSize = TransitionStack->UsableSize;
    architecture_state.KernelStackBase =
        Resources->KernelStack.PhysicalBase +
            WINOS_ALT_HANDOFF_POPULATION_PAGE_SIZE;
    architecture_state.KernelStackSize =
        64ULL * WINOS_ALT_HANDOFF_POPULATION_PAGE_SIZE;
    architecture_state.RecursiveMappingIndex = WINOS_ALT_X64_RECURSIVE_INDEX;

    *BootInfo = boot_info;
    *ArchitectureState = architecture_state;
    *RegionCount = sizing.DescriptorCount;
    return EFI_SUCCESS;
}
