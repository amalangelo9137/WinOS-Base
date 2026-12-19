#include <Uefi.h>
#include <stdio.h>
#include <string.h>

#include "HandoffPopulation.h"
#include "X64PageTables.h"

static UINTN gFailures;

#define CHECK(Name, Expr) do { \
    if (Expr) printf("PASS: %s\\n", Name); \
    else { printf("FAIL: %s\\n", Name); ++gFailures; } \
} while (0)

static VOID InitializeDescriptor(
    EFI_MEMORY_DESCRIPTOR* Descriptor,
    UINT32 Type,
    UINT64 Base,
    UINT64 Pages)
{
    memset(Descriptor, 0, sizeof(*Descriptor));
    Descriptor->Type = Type;
    Descriptor->PhysicalStart = Base;
    Descriptor->NumberOfPages = Pages;
}

static VOID InitializeInputs(
    WINOS_ALT_BOOTSTRAP_ARENA* arena,
    WINOS_ALT_BOOTSTRAP_ROOT_PAGE* root,
    WINOS_ALT_TRANSITION_STACK* transition,
    WINOS_ALT_HANDOFF_RESOURCES* resources)
{
    memset(arena, 0, sizeof(*arena));
    memset(root, 0, sizeof(*root));
    memset(transition, 0, sizeof(*transition));
    memset(resources, 0, sizeof(*resources));

    arena->PhysicalBase = 0x00800000ULL;
    arena->AllocationPages = 17;
    arena->Plan.BitmapOffset = 0;
    arena->Plan.BitmapSize = 128;
    arena->Plan.BitmapBackingSize = 4096;
    arena->Plan.PageTablePoolOffset = 4096;
    arena->Plan.PageTablePoolSize = 16ULL * 4096ULL;
    arena->Plan.TotalSize = 17ULL * 4096ULL;
    arena->Plan.TotalPages = 17;

    root->RootPhysicalAddress = 0x00801000ULL;
    root->RootVirtualAddress = 0x00801000ULL;
    root->PoolPhysicalBase = 0x00801000ULL;
    root->PoolSize = 16ULL * 4096ULL;
    root->PoolPageCount = 16;
    root->RootPageIndex = 0;
    root->Selected = TRUE;

    transition->AllocationBase = 0x00900000ULL;
    transition->AllocationPages = 66;
    transition->UsablePhysicalBase = 0x00901000ULL;
    transition->UsableSize = 64ULL * 4096ULL;
    transition->UsableTop = 0x00941000ULL;
    transition->LowerGuardPhysicalBase = 0x00900000ULL;
    transition->UpperGuardPhysicalBase = 0x00941000ULL;
    transition->PhysicalAddressLimitExclusive = 1ULL << 36;
    transition->AllocationOwned = TRUE;

    resources->BootInfo.PhysicalBase = 0x00100000ULL;
    resources->BootInfo.AllocationPages = 1;
    resources->BootInfo.Owned = TRUE;
    resources->ArchitectureState.PhysicalBase = 0x00102000ULL;
    resources->ArchitectureState.AllocationPages = 1;
    resources->ArchitectureState.Owned = TRUE;
    resources->MemoryMap.PhysicalBase = 0x00104000ULL;
    resources->MemoryMap.AllocationPages = 1;
    resources->MemoryMap.Owned = TRUE;
    resources->KernelStack.PhysicalBase = 0x00200000ULL;
    resources->KernelStack.AllocationPages = 66;
    resources->KernelStack.Owned = TRUE;
    resources->MemoryMapDescriptorCapacity = 16;
    resources->MemoryMapBytes = 16U * sizeof(WINOS_MEMORY_REGION);
    resources->PhysicalAddressLimitExclusive = 1ULL << 36;
}

int main(void)
{
    EFI_MEMORY_DESCRIPTOR map[9];
    WINOS_ALT_BOOTSTRAP_ARENA arena;
    WINOS_ALT_BOOTSTRAP_ROOT_PAGE root;
    WINOS_ALT_TRANSITION_STACK transition;
    WINOS_ALT_HANDOFF_RESOURCES resources;
    WINOS_MEMORY_REGION regions[16];
    WINOS_BOOT_INFO boot_info;
    WINOS_BOOT_X86_64_STATE architecture;
    WINOS_ALT_GOP_SNAPSHOT framebuffer;
    UINTN region_count = 0;
    EFI_STATUS status;

    memset(map, 0, sizeof(map));
    memset(regions, 0xCC, sizeof(regions));
    memset(&boot_info, 0xCC, sizeof(boot_info));
    memset(&architecture, 0xCC, sizeof(architecture));
    InitializeInputs(&arena, &root, &transition, &resources);
    memset(&framebuffer, 0, sizeof(framebuffer));
    framebuffer.PhysicalBase = 0x05000000ULL;
    framebuffer.Size = 4096ULL;
    framebuffer.Width = 32;
    framebuffer.Height = 32;
    framebuffer.PixelsPerScanLine = 32;
    framebuffer.PixelFormat = PixelBlueGreenRedReserved8BitPerColor;
    framebuffer.Valid = TRUE;

    InitializeDescriptor(&map[0], EfiConventionalMemory, 0x01000000ULL, 2);
    InitializeDescriptor(&map[1], EfiBootServicesCode, 0x02000000ULL, 1);
    InitializeDescriptor(&map[2], EfiBootServicesData, 0x03000000ULL, 1);
    InitializeDescriptor(&map[3], EfiACPIReclaimMemory, 0x04000000ULL, 1);
    InitializeDescriptor(&map[4], EfiMemoryMappedIO, 0x05000000ULL, 1);
    InitializeDescriptor(&map[5], EfiMemoryMappedIOPortSpace, 0x06000000ULL, 1);
    InitializeDescriptor(&map[6], EfiUnusableMemory, 0x07000000ULL, 1);
    InitializeDescriptor(&map[7], EfiLoaderData, 0x08000000ULL, 1);
    InitializeDescriptor(&map[8], 0x7FFFFFFFU, 0x09000000ULL, 1);

    status = WinOSAltPopulateProtocolV3Handoff(
        map, sizeof(map), sizeof(EFI_MEMORY_DESCRIPTOR),
        EFI_MEMORY_DESCRIPTOR_VERSION,
        &arena, &root, &transition, &resources, &framebuffer,
        regions, 16, &boot_info, &architecture, &region_count);
    CHECK("accepts a valid exact EFI memory-map snapshot", status == EFI_SUCCESS);
    CHECK("publishes nine translated memory regions", region_count == 9);
    status = WinOSAltValidatePopulatedProtocolV3Handoff(
        map, sizeof(map), sizeof(EFI_MEMORY_DESCRIPTOR),
        EFI_MEMORY_DESCRIPTOR_VERSION,
        &arena, &root, &transition, &resources, &framebuffer,
        regions, region_count, &boot_info, &architecture);
    CHECK("independently validates the complete populated v3 handoff",
        status == EFI_SUCCESS);

    boot_info.Magic ^= 1ULL;
    status = WinOSAltValidatePopulatedProtocolV3Handoff(
        map, sizeof(map), sizeof(EFI_MEMORY_DESCRIPTOR),
        EFI_MEMORY_DESCRIPTOR_VERSION,
        &arena, &root, &transition, &resources, &framebuffer,
        regions, region_count, &boot_info, &architecture);
    CHECK("rejects corrupted boot-info identity", status == EFI_COMPROMISED_DATA);
    boot_info.Magic ^= 1ULL;

    architecture.KernelStackBase += 4096ULL;
    status = WinOSAltValidatePopulatedProtocolV3Handoff(
        map, sizeof(map), sizeof(EFI_MEMORY_DESCRIPTOR),
        EFI_MEMORY_DESCRIPTOR_VERSION,
        &arena, &root, &transition, &resources, &framebuffer,
        regions, region_count, &boot_info, &architecture);
    CHECK("rejects mismatched architecture stack metadata",
        status == EFI_COMPROMISED_DATA);
    architecture.KernelStackBase -= 4096ULL;

    regions[3].Type = WINOS_MEMORY_RESERVED;
    status = WinOSAltValidatePopulatedProtocolV3Handoff(
        map, sizeof(map), sizeof(EFI_MEMORY_DESCRIPTOR),
        EFI_MEMORY_DESCRIPTOR_VERSION,
        &arena, &root, &transition, &resources, &framebuffer,
        regions, region_count, &boot_info, &architecture);
    CHECK("rejects a corrupted translated memory-region type",
        status == EFI_COMPROMISED_DATA);
    regions[3].Type = WINOS_MEMORY_ACPI_RECLAIMABLE;

    regions[4].Base += 4096ULL;
    status = WinOSAltValidatePopulatedProtocolV3Handoff(
        map, sizeof(map), sizeof(EFI_MEMORY_DESCRIPTOR),
        EFI_MEMORY_DESCRIPTOR_VERSION,
        &arena, &root, &transition, &resources, &framebuffer,
        regions, region_count, &boot_info, &architecture);
    CHECK("rejects a memory-region physical-base mismatch",
        status == EFI_COMPROMISED_DATA);
    regions[4].Base -= 4096ULL;

    boot_info.Framebuffer.Flags &= ~WINOS_FRAMEBUFFER_WRITABLE;
    status = WinOSAltValidatePopulatedProtocolV3Handoff(
        map, sizeof(map), sizeof(EFI_MEMORY_DESCRIPTOR),
        EFI_MEMORY_DESCRIPTOR_VERSION,
        &arena, &root, &transition, &resources, &framebuffer,
        regions, region_count, &boot_info, &architecture);
    CHECK("rejects inconsistent framebuffer mapping flags",
        status == EFI_COMPROMISED_DATA);
    boot_info.Framebuffer.Flags |= WINOS_FRAMEBUFFER_WRITABLE;
    CHECK("maps conventional memory to usable", regions[0].Type == WINOS_MEMORY_USABLE);
    CHECK("maps boot-services code to reclaimable", regions[1].Type == WINOS_MEMORY_BOOTLOADER_RECLAIMABLE);
    CHECK("maps boot-services data to reclaimable", regions[2].Type == WINOS_MEMORY_BOOTLOADER_RECLAIMABLE);
    CHECK("maps ACPI reclaim memory", regions[3].Type == WINOS_MEMORY_ACPI_RECLAIMABLE);
    CHECK("maps MMIO memory", regions[4].Type == WINOS_MEMORY_MMIO);
    CHECK("maps MMIO port space", regions[5].Type == WINOS_MEMORY_MMIO);
    CHECK("maps unusable memory to bad", regions[6].Type == WINOS_MEMORY_BAD);
    CHECK("keeps loader data reserved", regions[7].Type == WINOS_MEMORY_RESERVED);
    CHECK("maps unknown EFI types to reserved", regions[8].Type == WINOS_MEMORY_RESERVED);
    CHECK("zeroes v3 region reserved and attributes fields",
        regions[0].Reserved == 0 && regions[0].Attributes == 0 &&
        regions[8].Reserved == 0 && regions[8].Attributes == 0);

    CHECK("publishes protocol-v3 boot-info identity and size",
        boot_info.Magic == WINOS_BOOT_PROTOCOL_MAGIC &&
        boot_info.Version == WINOS_BOOT_PROTOCOL_VERSION &&
        boot_info.HeaderSize == sizeof(WINOS_BOOT_INFO) &&
        boot_info.Architecture == WINOS_BOOT_ARCH_X86_64 &&
        boot_info.Flags == 0 && boot_info.Reserved == 0);
    CHECK("publishes memory-map address, count, and stride",
        boot_info.MemoryMapAddress == resources.MemoryMap.PhysicalBase &&
        boot_info.MemoryMapCount == 9 &&
        boot_info.MemoryMapEntrySize == sizeof(WINOS_MEMORY_REGION));
    CHECK("publishes bootstrap arena layout",
        boot_info.BootstrapMemory.PhysicalAddress == arena.PhysicalBase &&
        boot_info.BootstrapMemory.VirtualAddress == arena.PhysicalBase &&
        boot_info.BootstrapMemory.Size == arena.Plan.TotalSize &&
        boot_info.BootstrapMemory.BitmapOffset == arena.Plan.BitmapOffset &&
        boot_info.BootstrapMemory.BitmapSize == arena.Plan.BitmapSize &&
        boot_info.BootstrapMemory.PageTablePoolOffset == arena.Plan.PageTablePoolOffset &&
        boot_info.BootstrapMemory.PageTablePoolSize == arena.Plan.PageTablePoolSize);
    CHECK("publishes architecture-state reference",
        boot_info.ArchitectureDataAddress == resources.ArchitectureState.PhysicalBase &&
        boot_info.ArchitectureDataSize == (UINT32)sizeof(WINOS_BOOT_X86_64_STATE));
    CHECK("publishes framebuffer physical/virtual extent and mode",
        boot_info.Framebuffer.PhysicalAddress == framebuffer.PhysicalBase &&
        boot_info.Framebuffer.VirtualAddress == framebuffer.PhysicalBase &&
        boot_info.Framebuffer.Size == framebuffer.Size &&
        boot_info.Framebuffer.Width == framebuffer.Width &&
        boot_info.Framebuffer.Height == framebuffer.Height &&
        boot_info.Framebuffer.PixelsPerScanLine == framebuffer.PixelsPerScanLine &&
        boot_info.Framebuffer.PixelFormat == WINOS_PIXEL_FORMAT_BGR_RESERVED_8);
    CHECK("publishes required framebuffer flags and pixel masks",
        boot_info.Framebuffer.Flags == (WINOS_FRAMEBUFFER_PRESENT |
            WINOS_FRAMEBUFFER_MAPPED | WINOS_FRAMEBUFFER_WRITABLE) &&
        boot_info.Framebuffer.RedMask == framebuffer.RedMask &&
        boot_info.Framebuffer.GreenMask == framebuffer.GreenMask &&
        boot_info.Framebuffer.BlueMask == framebuffer.BlueMask &&
        boot_info.Framebuffer.ReservedMask == framebuffer.ReservedMask);
    CHECK("publishes x64 root, transition stack, and kernel stack",
        architecture.PageTableRootPhysicalAddress == root.RootPhysicalAddress &&
        architecture.PageTableRootVirtualAddress == root.RootVirtualAddress &&
        architecture.StackBase == transition.UsablePhysicalBase &&
        architecture.StackSize == transition.UsableSize &&
        architecture.KernelStackBase == resources.KernelStack.PhysicalBase + 4096ULL &&
        architecture.KernelStackSize == 64ULL * 4096ULL &&
        architecture.RecursiveMappingIndex == WINOS_ALT_X64_RECURSIVE_INDEX &&
        architecture.Flags == 0);

    region_count = 99;
    status = WinOSAltPopulateProtocolV3Handoff(
        map, sizeof(map), sizeof(EFI_MEMORY_DESCRIPTOR) - 1,
        EFI_MEMORY_DESCRIPTOR_VERSION,
        &arena, &root, &transition, &resources, &framebuffer,
        regions, 16, &boot_info, &architecture, &region_count);
    CHECK("rejects undersized descriptor stride and clears output count",
        status == EFI_INVALID_PARAMETER && region_count == 0);

    status = WinOSAltPopulateProtocolV3Handoff(
        map, sizeof(map) - 1, sizeof(EFI_MEMORY_DESCRIPTOR),
        EFI_MEMORY_DESCRIPTOR_VERSION,
        &arena, &root, &transition, &resources, &framebuffer,
        regions, 16, &boot_info, &architecture, &region_count);
    CHECK("rejects a truncated descriptor array", status == EFI_COMPROMISED_DATA);

    InitializeDescriptor(&map[1], EfiBootServicesCode, 0x01001000ULL, 1);
    status = WinOSAltPopulateProtocolV3Handoff(
        map, sizeof(map), sizeof(EFI_MEMORY_DESCRIPTOR),
        EFI_MEMORY_DESCRIPTOR_VERSION,
        &arena, &root, &transition, &resources, &framebuffer,
        regions, 16, &boot_info, &architecture, &region_count);
    CHECK("rejects overlapping EFI descriptors", status == EFI_COMPROMISED_DATA);
    InitializeDescriptor(&map[1], EfiBootServicesCode, 0x02000000ULL, 1);

    resources.MemoryMapDescriptorCapacity = 5;
    resources.MemoryMapBytes = 5U * sizeof(WINOS_MEMORY_REGION);
    status = WinOSAltPopulateProtocolV3Handoff(
        map, sizeof(map), sizeof(EFI_MEMORY_DESCRIPTOR),
        EFI_MEMORY_DESCRIPTOR_VERSION,
        &arena, &root, &transition, &resources, &framebuffer,
        regions, 16, &boot_info, &architecture, &region_count);
    CHECK("rejects insufficient allocated memory-map capacity", status == EFI_OUT_OF_RESOURCES);
    resources.MemoryMapDescriptorCapacity = 16;
    resources.MemoryMapBytes = 16U * sizeof(WINOS_MEMORY_REGION);

    status = WinOSAltPopulateProtocolV3Handoff(
        map, sizeof(map), sizeof(EFI_MEMORY_DESCRIPTOR),
        EFI_MEMORY_DESCRIPTOR_VERSION,
        &arena, &root, &transition, &resources, &framebuffer,
        regions, 5, &boot_info, &architecture, &region_count);
    CHECK("rejects insufficient caller output capacity", status == EFI_OUT_OF_RESOURCES);

    root.RootPhysicalAddress += 4096ULL;
    status = WinOSAltPopulateProtocolV3Handoff(
        map, sizeof(map), sizeof(EFI_MEMORY_DESCRIPTOR),
        EFI_MEMORY_DESCRIPTOR_VERSION,
        &arena, &root, &transition, &resources, &framebuffer,
        regions, 16, &boot_info, &architecture, &region_count);
    CHECK("rejects a root page outside the selected pool root slot", status == EFI_INVALID_PARAMETER);
    root.RootPhysicalAddress -= 4096ULL;

    transition.UsableSize -= 4096ULL;
    status = WinOSAltPopulateProtocolV3Handoff(
        map, sizeof(map), sizeof(EFI_MEMORY_DESCRIPTOR),
        EFI_MEMORY_DESCRIPTOR_VERSION,
        &arena, &root, &transition, &resources, &framebuffer,
        regions, 16, &boot_info, &architecture, &region_count);
    CHECK("rejects an invalid producer transition-stack extent", status == EFI_INVALID_PARAMETER);

    printf("HandoffPopulationValidation: %s (%llu failures)\\n",
        gFailures == 0 ? "PASS" : "FAIL",
        (unsigned long long)gFailures);
    return gFailures == 0 ? 0 : 1;
}
