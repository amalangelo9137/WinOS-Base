#include <Uefi.h>
#include <Library/BaseLib.h>
#include <Library/UefiLib.h>
#include <Protocol/LoadedImage.h>
#include <intrin.h>

#include "CpuState.h"
#include "KernelFile.h"
#include "PeLoader.h"
#include "TransitionStack.h"
#include "X64PageTables.h"
#include "MapBufferUefi.h"
#include "MemoryMapSizing.h"
#include "BootstrapArenaUefi.h"
#include "BootstrapArenaSizing.h"
#include "BootstrapRoot.h"
#include "ExternalTableStoreUefi.h"
#include "PageTableBuilder.h"
#include "PageTableVerifier.h"
#include "FinalMemoryMap.h"
#include "EbsOrchestration.h"
#include "HandoffLayout.h"
#include "HandoffResources.h"
#include "HandoffPopulation.h"
#include "GopSnapshot.h"
#include "FramebufferMap.h"

static EFI_GUID gWinOSAltLoadedImageProtocolGuid = {
    0x5B1B31A1, 0x9562, 0x11D2,
    { 0x8E, 0x3F, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B }
};

/* EDK-II application-entry glue metadata. */
extern CONST UINT32 _gUefiDriverRevision = 0;

/* EDK-II glue symbols referenced by the application entry/library set. */
CHAR8* gEfiCallerBaseName = "WinOS-AltEFI";

typedef struct WINOS_ALT_KERNEL_LOAD_CONTEXT {
    EFI_BOOT_SERVICES* BootServices;
    EFI_HANDLE ImageHandle;
    UINT8 PhysicalAddressBits;
    UINT8* FileBytes;
    UINTN FileSize;
    WINOS_ALT_PE_LOADED_IMAGE LoadedImage;
    WINOS_ALT_PE_IMAGE_PLAN InspectionPlan;
    WINOS_ALT_PE_IMAGE_PLAN ProducerInspectionPlan;
    WINOS_ALT_X64_MAPPING_RANGE ProducerMappingRanges[WINOS_ALT_X64_MAX_MAPPING_RANGES];
    UINTN ProducerMappingRangeCount;
    WINOS_ALT_X64_MAPPING_RANGE MappingRanges[WINOS_ALT_X64_MAX_MAPPING_RANGES];
    UINTN MappingRangeCount;
    WINOS_ALT_X64_TABLE_BUDGET TableBudget;
    WINOS_ALT_MAP_BUFFER_ALLOCATION InitialMapBuffer;
    UINTN InitialMapSize;
    UINTN InitialMapKey;
    UINTN InitialDescriptorSize;
    UINT32 InitialDescriptorVersion;
    WINOS_ALT_MEMORY_MAP_SIZING MemoryMapSizing;
    EFI_PHYSICAL_ADDRESS ProducerImageBase;
    UINTN ProducerImagePages;
} WINOS_ALT_KERNEL_LOAD_CONTEXT;

/* These records must outlive UefiMain's firmware-stack frame. */
static WINOS_ALT_CPU_STATE gCpuState;
static WINOS_ALT_TRANSITION_STACK gTransitionStack;
static WINOS_ALT_HANDOFF_RESOURCES gHandoffResources;
static WINOS_ALT_GOP_SNAPSHOT gFramebufferSnapshot;
static WINOS_ALT_BOOTSTRAP_ARENA gBootstrapArena;
#define WINOS_ALT_EXTERNAL_INVENTORY_CAPACITY 512U
#define WINOS_ALT_HANDOFF_MAPPING_RESERVE_PAGES 64ULL
static WINOS_ALT_EXTERNAL_TABLE_STORE_ALLOCATION gExternalTableAllocation;
static WINOS_ALT_X64_EXTERNAL_TABLE_PAGE gExternalTableInventory[WINOS_ALT_EXTERNAL_INVENTORY_CAPACITY];
static UINT8 gPageTableOwnershipBitmap[(WINOS_ALT_EXTERNAL_INVENTORY_CAPACITY + 7U) / 8U];
static WINOS_ALT_BOOTSTRAP_ROOT_PAGE gPageTableRoot;
static WINOS_ALT_X64_EXTERNAL_TABLE_STORE gPageTableExternalStore;
static WINOS_ALT_X64_PAGE_TABLE_BUILD_REQUEST gPageTableBuildRequest;
static WINOS_ALT_X64_PAGE_TABLE_BUILD_RESULT gPageTableBuildResult;
static WINOS_ALT_X64_FORBIDDEN_RANGE gPageTableForbiddenRanges[4];
static WINOS_ALT_KERNEL_LOAD_CONTEXT gKernelLoad;
static CONST CHAR16* gFailureStage = L"not set";

static VOID WinOSAltWriteDebugCon(const CHAR8* Text)
{
    if (Text == NULL)
        return;

    while (*Text != '\0') {
        __outbyte(0x00E9U, (unsigned char)*Text);
        ++Text;
    }
    __outbyte(0x00E9U, 0x0AU);
}

#define WINOS_ALT_STACK_WATERMARK_PATTERN 0xA5U
#define WINOS_ALT_STACK_MAX_MEASURED_USE (128ULL * 1024ULL)

static UINT64 gTransitionStackHighWaterBytes;

static VOID WinOSAltFillTransitionStackWatermark(
    const WINOS_ALT_TRANSITION_STACK* Stack)
{
    volatile UINT8* bytes;
    UINT64 index;

    bytes = (volatile UINT8*)(UINTN)Stack->UsablePhysicalBase;
    for (index = 0; index < Stack->UsableSize; ++index)
        bytes[index] = WINOS_ALT_STACK_WATERMARK_PATTERN;
}

static UINT64 WinOSAltMeasureTransitionStackHighWater(
    const WINOS_ALT_TRANSITION_STACK* Stack)
{
    const volatile UINT8* bytes;
    UINT64 index;

    bytes = (const volatile UINT8*)(UINTN)Stack->UsablePhysicalBase;
    for (index = 0; index < Stack->UsableSize; ++index) {
        if (bytes[index] != WINOS_ALT_STACK_WATERMARK_PATTERN)
            return Stack->UsableTop -
                (Stack->UsablePhysicalBase + index);
    }

    return 0;
}

static UINT16 WinOSAltReadU16(const UINT8* Bytes)
{
    return (UINT16)((UINT16)Bytes[0] | ((UINT16)Bytes[1] << 8));
}

static UINT32 WinOSAltReadU32(const UINT8* Bytes)
{
    return (UINT32)Bytes[0] | ((UINT32)Bytes[1] << 8) |
        ((UINT32)Bytes[2] << 16) | ((UINT32)Bytes[3] << 24);
}

static BOOLEAN WinOSAltIsPowerOfTwo(UINT32 Value)
{
    return Value != 0 && (Value & (Value - 1U)) == 0;
}


EFI_STATUS EFIAPI UefiUnload(VOID)
{
    return EFI_SUCCESS;
}

static EFI_STATUS WinOSAltAcquireInitialMemoryMap(WINOS_ALT_KERNEL_LOAD_CONTEXT* Load)
{
    EFI_STATUS status;
    UINTN required_bytes = 0, map_key = 0, descriptor_size = 0;
    UINT32 descriptor_version = 0;
    WINOS_ALT_MAP_BUFFER_PLAN plan;
    UINTN attempt;
    if (Load == NULL || Load->BootServices == NULL || Load->BootServices->GetMemoryMap == NULL)
        return EFI_INVALID_PARAMETER;
    status = Load->BootServices->GetMemoryMap(&required_bytes, NULL, &map_key, &descriptor_size, &descriptor_version);
    if (status != EFI_BUFFER_TOO_SMALL || required_bytes == 0 || descriptor_size < sizeof(EFI_MEMORY_DESCRIPTOR) || (descriptor_size % sizeof(UINT64)) != 0)
        return EFI_COMPROMISED_DATA;
    status = WinOSAltCalculateMapBufferPlan(required_bytes, descriptor_size, 32, &plan);
    if (EFI_ERROR(status)) return status;
    status = WinOSAltAllocateMapBuffer(Load->BootServices, gCpuState.PhysicalAddressLimitExclusive, &plan, &Load->InitialMapBuffer);
    if (EFI_ERROR(status)) return status;
    for (attempt = 0; attempt < 4; ++attempt) {
        required_bytes = Load->InitialMapBuffer.Active.CapacityBytes;
        descriptor_size = Load->InitialMapBuffer.Active.DescriptorSize;
        status = Load->BootServices->GetMemoryMap(&required_bytes, (EFI_MEMORY_DESCRIPTOR*)(UINTN)Load->InitialMapBuffer.Active.PhysicalBase, &map_key, &descriptor_size, &descriptor_version);
        if (status == EFI_BUFFER_TOO_SMALL) {
            status = WinOSAltCalculateMapBufferPlan(required_bytes, descriptor_size, 32, &plan);
            if (EFI_ERROR(status)) return status;
            status = WinOSAltGrowMapBuffer(Load->BootServices, &plan, &Load->InitialMapBuffer);
            if (EFI_ERROR(status)) return status;
            continue;
        }
        if (EFI_ERROR(status)) return status;
        status = WinOSAltValidateOwnedMapBufferResult(&Load->InitialMapBuffer, required_bytes, descriptor_size);
        if (EFI_ERROR(status)) return status;
        status = WinOSAltCalculateMemoryMapSizing((const VOID*)(UINTN)Load->InitialMapBuffer.Active.PhysicalBase, required_bytes, descriptor_size, gCpuState.PhysicalAddressLimitExclusive, &Load->MemoryMapSizing);
        if (EFI_ERROR(status)) return status;
        Load->InitialMapSize = required_bytes;
        Load->InitialMapKey = map_key;
        Load->InitialDescriptorSize = descriptor_size;
        Load->InitialDescriptorVersion = descriptor_version;
        return EFI_SUCCESS;
    }
    return EFI_ABORTED;
}

static EFI_STATUS WinOSAltRefreshMemoryMap(WINOS_ALT_KERNEL_LOAD_CONTEXT* Load)
{
    EFI_STATUS status;
    UINTN required_bytes, map_key, descriptor_size, attempt;
    UINT32 descriptor_version;
    WINOS_ALT_MAP_BUFFER_PLAN plan;
    if (Load == NULL || Load->BootServices == NULL || !Load->InitialMapBuffer.Active.Owned)
        return EFI_INVALID_PARAMETER;
    for (attempt = 0; attempt < 4; ++attempt) {
        required_bytes = Load->InitialMapBuffer.Active.CapacityBytes;
        map_key = 0;
        descriptor_size = Load->InitialMapBuffer.Active.DescriptorSize;
        descriptor_version = 0;
        status = Load->BootServices->GetMemoryMap(&required_bytes, (EFI_MEMORY_DESCRIPTOR*)(UINTN)Load->InitialMapBuffer.Active.PhysicalBase, &map_key, &descriptor_size, &descriptor_version);
        if (status == EFI_BUFFER_TOO_SMALL) {
            status = WinOSAltCalculateMapBufferPlan(required_bytes, descriptor_size, 32, &plan);
            if (EFI_ERROR(status)) return status;
            status = WinOSAltGrowMapBuffer(Load->BootServices, &plan, &Load->InitialMapBuffer);
            if (EFI_ERROR(status)) return status;
            continue;
        }
        if (EFI_ERROR(status)) return status;
        status = WinOSAltValidateOwnedMapBufferResult(&Load->InitialMapBuffer, required_bytes, descriptor_size);
        if (EFI_ERROR(status)) return status;
        status = WinOSAltCalculateMemoryMapSizing((const VOID*)(UINTN)Load->InitialMapBuffer.Active.PhysicalBase, required_bytes, descriptor_size, gCpuState.PhysicalAddressLimitExclusive, &Load->MemoryMapSizing);
        if (EFI_ERROR(status)) return status;
        Load->InitialMapSize = required_bytes;
        Load->InitialMapKey = map_key;
        Load->InitialDescriptorSize = descriptor_size;
        Load->InitialDescriptorVersion = descriptor_version;
        return EFI_SUCCESS;
    }
    return EFI_ABORTED;
}

static EFI_STATUS WinOSAltAllocateAndVerifyBootstrapArena(WINOS_ALT_KERNEL_LOAD_CONTEXT* Load)
{
    EFI_STATUS status;
    UINTN attempt;
    UINT64 additional_reserve_pages;
#if defined(_DEBUG)
    additional_reserve_pages = WINOS_ALT_X64_BOOTSTRAP_DEBUG_STARTUP_TEST_RESERVE_PAGES;
#else
    additional_reserve_pages = WINOS_ALT_X64_BOOTSTRAP_RELEASE_EARLY_GROWTH_RESERVE_PAGES;
#endif
    additional_reserve_pages += WINOS_ALT_HANDOFF_MAPPING_RESERVE_PAGES;
    if (Load == NULL) return EFI_INVALID_PARAMETER;
    for (attempt = 0; attempt < 3; ++attempt) {
        WINOS_ALT_BOOTSTRAP_ARENA_PLAN plan;
        status = WinOSAltCalculateBootstrapArenaPlan(&Load->MemoryMapSizing, &Load->TableBudget, additional_reserve_pages, &plan);
        if (EFI_ERROR(status)) return status;
        status = WinOSAltAllocateBootstrapArena(Load->BootServices, gCpuState.PhysicalAddressLimitExclusive, &plan, &gBootstrapArena);
        if (EFI_ERROR(status)) {
            if (gBootstrapArena.AllocationPages != 0) {
                EFI_STATUS cleanup_status = WinOSAltReleaseBootstrapArena(Load->BootServices, &gBootstrapArena);
                if (EFI_ERROR(cleanup_status)) return cleanup_status;
            }
            return status;
        }
        status = WinOSAltRefreshMemoryMap(Load);
        if (EFI_ERROR(status)) {
            EFI_STATUS cleanup_status = WinOSAltReleaseBootstrapArena(Load->BootServices, &gBootstrapArena);
            return EFI_ERROR(cleanup_status) ? cleanup_status : status;
        }
        if (WinOSAltBootstrapArenaCoversMemoryMap(&gBootstrapArena.Plan, &Load->MemoryMapSizing)) {
            status = WinOSAltValidateBootstrapArenaMemoryMap((const VOID*)(UINTN)Load->InitialMapBuffer.Active.PhysicalBase, Load->InitialMapSize, Load->InitialDescriptorSize, &gBootstrapArena);
            if (!EFI_ERROR(status)) return EFI_SUCCESS;
            {
                EFI_STATUS cleanup_status = WinOSAltReleaseBootstrapArena(Load->BootServices, &gBootstrapArena);
                return EFI_ERROR(cleanup_status) ? cleanup_status : status;
            }
        }
        status = WinOSAltReleaseBootstrapArena(Load->BootServices, &gBootstrapArena);
        if (EFI_ERROR(status)) return status;
    }
    return EFI_ABORTED;
}
static EFI_STATUS WinOSAltBuildAndVerifyPageTables(WINOS_ALT_KERNEL_LOAD_CONTEXT* Load)
{
    EFI_STATUS status;
    WINOS_ALT_X64_PAGE_TABLE_VERIFY_REQUEST verify_request;

    if (Load == NULL || Load->BootServices == NULL ||
        Load->MappingRangeCount == 0 ||
        Load->MappingRangeCount > WINOS_ALT_X64_MAX_MAPPING_RANGES ||
        gBootstrapArena.AllocationPages == 0)
        return EFI_INVALID_PARAMETER;

    if (Load->TableBudget.ExternalReservePages >
            (~0ULL - WINOS_ALT_HANDOFF_MAPPING_RESERVE_PAGES) ||
        Load->TableBudget.ExternalCapacityPages >
            (~0ULL - WINOS_ALT_HANDOFF_MAPPING_RESERVE_PAGES) ||
        Load->TableBudget.ExternalCapacityPages +
            WINOS_ALT_HANDOFF_MAPPING_RESERVE_PAGES >
            WINOS_ALT_EXTERNAL_INVENTORY_CAPACITY)
        return EFI_OUT_OF_RESOURCES;
    Load->TableBudget.ExternalReservePages +=
        WINOS_ALT_HANDOFF_MAPPING_RESERVE_PAGES;
    Load->TableBudget.ExternalCapacityPages +=
        WINOS_ALT_HANDOFF_MAPPING_RESERVE_PAGES;

    if (Load->TableBudget.BootstrapPoolMinimumPages >
        gBootstrapArena.Plan.PageTablePoolSize / WINOS_ALT_X64_PAGE_SIZE)
        return EFI_OUT_OF_RESOURCES;

    status = WinOSAltAllocateExternalTableStore(
        Load->BootServices,
        gCpuState.PhysicalAddressLimitExclusive,
        &gBootstrapArena,
        &Load->TableBudget,
        gExternalTableInventory,
        WINOS_ALT_EXTERNAL_INVENTORY_CAPACITY,        &gExternalTableAllocation);
    if (EFI_ERROR(status))
        return status;

    status = WinOSAltRefreshMemoryMap(Load);
    if (EFI_ERROR(status))
        return status;
    if (!WinOSAltBootstrapArenaCoversMemoryMap(
            &gBootstrapArena.Plan, &Load->MemoryMapSizing))
        return EFI_COMPROMISED_DATA;
    status = WinOSAltValidateBootstrapArenaMemoryMap(
        (const VOID*)(UINTN)Load->InitialMapBuffer.Active.PhysicalBase,
        Load->InitialMapSize, Load->InitialDescriptorSize,
        &gBootstrapArena);
    if (EFI_ERROR(status))
        return status;
    status = WinOSAltValidateExternalTableStoreMemoryMap(
        (const VOID*)(UINTN)Load->InitialMapBuffer.Active.PhysicalBase,
        Load->InitialMapSize, Load->InitialDescriptorSize,
        &gBootstrapArena, &gExternalTableAllocation);
    if (EFI_ERROR(status))
        return status;

    status = WinOSAltSelectProducerRootPage(
        &gBootstrapArena, &gPageTableRoot);
    if (EFI_ERROR(status))
        return status;

    gPageTableExternalStore.Pages = gExternalTableInventory;
    gPageTableExternalStore.PageCount =
        gExternalTableAllocation.AllocationPages;

    gPageTableBuildRequest.Arena = &gBootstrapArena;
    gPageTableBuildRequest.Root = &gPageTableRoot;
    gPageTableBuildRequest.MappingRanges = Load->MappingRanges;
    gPageTableBuildRequest.MappingRangeCount = Load->MappingRangeCount;
    gPageTableBuildRequest.PhysicalAddressLimitExclusive =
        gCpuState.PhysicalAddressLimitExclusive;
    gPageTableBuildRequest.RecursiveIndex = WINOS_ALT_X64_RECURSIVE_INDEX;
    gPageTableBuildRequest.ExternalStore = &gPageTableExternalStore;

    gFailureStage = L"producer page-table hierarchy construction";
    if (WinOSAltBuildPageTableHierarchy(
            &gPageTableBuildRequest, &gPageTableBuildResult) !=
        WINOS_ALT_X64_BUILD_OK)
        return EFI_COMPROMISED_DATA;

    gPageTableForbiddenRanges[0].VirtualBase =
        (UINT64)gTransitionStack.LowerGuardPhysicalBase;
    gPageTableForbiddenRanges[0].Length = WINOS_ALT_X64_PAGE_SIZE;
    gPageTableForbiddenRanges[1].VirtualBase =
        (UINT64)gTransitionStack.UpperGuardPhysicalBase;
    gPageTableForbiddenRanges[1].Length = WINOS_ALT_X64_PAGE_SIZE;
    gPageTableForbiddenRanges[2].VirtualBase =
        (UINT64)gHandoffResources.KernelStack.PhysicalBase;
    gPageTableForbiddenRanges[2].Length = WINOS_ALT_X64_PAGE_SIZE;
    gPageTableForbiddenRanges[3].VirtualBase =
        (UINT64)gHandoffResources.KernelStack.PhysicalBase +
        (WINOS_ALT_HANDOFF_KERNEL_STACK_TOTAL_PAGES - 1ULL) *
            WINOS_ALT_X64_PAGE_SIZE;
    gPageTableForbiddenRanges[3].Length = WINOS_ALT_X64_PAGE_SIZE;

    verify_request.BuildRequest = &gPageTableBuildRequest;
    verify_request.BuildResult = &gPageTableBuildResult;
    verify_request.ForbiddenRanges = gPageTableForbiddenRanges;
    verify_request.ForbiddenRangeCount = 4;
    verify_request.OwnershipBitmap = gPageTableOwnershipBitmap;
    verify_request.OwnershipBitmapSize = sizeof(gPageTableOwnershipBitmap);

    gFailureStage = L"independent producer page-table verification";
    if (WinOSAltVerifyPageTableHierarchy(&verify_request) !=
        WINOS_ALT_X64_VERIFY_OK)
        return EFI_COMPROMISED_DATA;

    /*
     * This callback runs inside the live EBS orchestration frame, immediately
     * before the first attempt or a stale-key retry. Include that call depth
     * in the owned-stack high-water gate.
     */
    gTransitionStackHighWaterBytes =
        WinOSAltMeasureTransitionStackHighWater(&gTransitionStack);
    if (gTransitionStackHighWaterBytes >
        WINOS_ALT_STACK_MAX_MEASURED_USE)
        return EFI_OUT_OF_RESOURCES;

    return EFI_SUCCESS;
}

static EFI_STATUS WinOSAltAllocateProtocolHandoffResources(
    WINOS_ALT_KERNEL_LOAD_CONTEXT* Load)
{
    WINOS_ALT_HANDOFF_LAYOUT layout;
    WINOS_ALT_HANDOFF_FORBIDDEN_RANGE forbidden[4];
    if (Load == NULL || !Load->InitialMapBuffer.Active.Owned ||
        Load->InitialMapBuffer.Active.DescriptorSize == 0 ||
        Load->LoadedImage.AllocationPages == 0 ||
        Load->ProducerImagePages == 0)
        return EFI_INVALID_PARAMETER;
    if (!WinOSAltPlanHandoffLayout(
            Load->InitialMapBuffer.Active.CapacityBytes,
            Load->InitialMapBuffer.Active.DescriptorSize, &layout))
        return EFI_COMPROMISED_DATA;
    forbidden[0].PhysicalBase = Load->InitialMapBuffer.Active.PhysicalBase;
    forbidden[0].AllocationPages = Load->InitialMapBuffer.Active.AllocationPages;
    forbidden[1].PhysicalBase = gTransitionStack.AllocationBase;
    forbidden[1].AllocationPages = gTransitionStack.AllocationPages;
    forbidden[2].PhysicalBase = Load->LoadedImage.AllocationBase;
    forbidden[2].AllocationPages = Load->LoadedImage.AllocationPages;
    forbidden[3].PhysicalBase = Load->ProducerImageBase;
    forbidden[3].AllocationPages = Load->ProducerImagePages;
    return WinOSAltAllocateHandoffResources(
        Load->BootServices, gCpuState.PhysicalAddressLimitExclusive,
        &layout, forbidden, 4, &gHandoffResources);
}

static EFI_STATUS WinOSAltAppendIdentityMappingWithFlags(
    WINOS_ALT_KERNEL_LOAD_CONTEXT* Load,
    EFI_PHYSICAL_ADDRESS Base,
    UINT64 Length,
    UINT64 LeafFlags)
{
    WINOS_ALT_X64_MAPPING_RANGE* range;
    if (Load == NULL || Length == 0 ||
        Load->MappingRangeCount >= WINOS_ALT_X64_MAX_MAPPING_RANGES ||
        (Base & (WINOS_ALT_X64_PAGE_SIZE - 1ULL)) != 0 ||
        (Length & (WINOS_ALT_X64_PAGE_SIZE - 1ULL)) != 0 ||
        (UINT64)Base >= gCpuState.PhysicalAddressLimitExclusive ||
        Length > gCpuState.PhysicalAddressLimitExclusive - (UINT64)Base ||
        (UINT64)Base >= 0x0000800000000000ULL ||
        Length > 0x0000800000000000ULL - (UINT64)Base ||
        (LeafFlags & ~WINOS_ALT_X64_PTE_ALLOWED) != 0 ||
        (LeafFlags & WINOS_ALT_X64_PTE_PRESENT) == 0 ||
        (LeafFlags & WINOS_ALT_X64_PTE_USER) != 0 ||
        ((LeafFlags & WINOS_ALT_X64_PTE_WRITABLE) != 0 &&
            (LeafFlags & WINOS_ALT_X64_PTE_NX) == 0))
        return EFI_COMPROMISED_DATA;

    range = &Load->MappingRanges[Load->MappingRangeCount++];
    range->VirtualBase = (UINT64)Base;
    range->PhysicalBase = (UINT64)Base;
    range->Length = Length;
    range->LeafFlags = LeafFlags;
    return EFI_SUCCESS;
}

static EFI_STATUS WinOSAltAppendIdentityMapping(
    WINOS_ALT_KERNEL_LOAD_CONTEXT* Load,
    EFI_PHYSICAL_ADDRESS Base,
    UINT64 Length)
{
    return WinOSAltAppendIdentityMappingWithFlags(
        Load, Base, Length,
        WINOS_ALT_X64_PTE_PRESENT |
            WINOS_ALT_X64_PTE_WRITABLE | WINOS_ALT_X64_PTE_NX);
}

static EFI_STATUS WinOSAltAppendFramebufferMapping(
    WINOS_ALT_KERNEL_LOAD_CONTEXT* Load)
{
    if (!gFramebufferSnapshot.Valid ||
        gFramebufferSnapshot.MappingSize == 0)
        return EFI_COMPROMISED_DATA;

    return WinOSAltAppendIdentityMappingWithFlags(
        Load,
        (EFI_PHYSICAL_ADDRESS)gFramebufferSnapshot.PhysicalBase,
        gFramebufferSnapshot.MappingSize,
        WINOS_ALT_X64_PTE_PRESENT |
            WINOS_ALT_X64_PTE_WRITABLE |
            WINOS_ALT_X64_PTE_NX |
            WINOS_ALT_X64_PTE_PCD);
}

static EFI_STATUS WinOSAltAppendHandoffMappings(
    WINOS_ALT_KERNEL_LOAD_CONTEXT* Load)
{
    EFI_STATUS status;
    UINT64 stack_base;
    UINT64 stack_bytes;

    if (Load == NULL ||
        EFI_ERROR(WinOSAltValidateHandoffResources(
            &gHandoffResources, NULL, 0)))
        return EFI_INVALID_PARAMETER;

    status = WinOSAltAppendIdentityMapping(
        Load, gHandoffResources.BootInfo.PhysicalBase,
        WINOS_ALT_X64_PAGE_SIZE);
    if (EFI_ERROR(status)) return status;

    status = WinOSAltAppendIdentityMapping(
        Load, gHandoffResources.ArchitectureState.PhysicalBase,
        WINOS_ALT_X64_PAGE_SIZE);
    if (EFI_ERROR(status)) return status;

    status = WinOSAltAppendIdentityMapping(
        Load, gHandoffResources.MemoryMap.PhysicalBase,
        (UINT64)gHandoffResources.MemoryMap.AllocationPages *
            WINOS_ALT_X64_PAGE_SIZE);
    if (EFI_ERROR(status)) return status;

    if (gHandoffResources.KernelStack.AllocationPages !=
            WINOS_ALT_HANDOFF_KERNEL_STACK_TOTAL_PAGES ||
        gHandoffResources.KernelStack.PhysicalBase >
            (~(EFI_PHYSICAL_ADDRESS)0 - WINOS_ALT_X64_PAGE_SIZE))
        return EFI_COMPROMISED_DATA;

    stack_base = (UINT64)gHandoffResources.KernelStack.PhysicalBase +
        WINOS_ALT_X64_PAGE_SIZE;
    stack_bytes = WINOS_ALT_HANDOFF_KERNEL_STACK_USABLE_PAGES *
        WINOS_ALT_X64_PAGE_SIZE;
    return WinOSAltAppendIdentityMapping(
        Load, (EFI_PHYSICAL_ADDRESS)stack_base, stack_bytes);
}

static BOOLEAN WinOSAltHandoffMapCapacityCovers(
    UINTN MemoryMapSize,
    UINTN DescriptorSize)
{
    if (DescriptorSize == 0 || MemoryMapSize % DescriptorSize != 0)
        return FALSE;
    return MemoryMapSize / DescriptorSize <=
        gHandoffResources.MemoryMapDescriptorCapacity;
}

static EFI_STATUS WinOSAltAppendBootstrapArenaMapping(
    WINOS_ALT_KERNEL_LOAD_CONTEXT* Load)
{
    return WinOSAltAppendIdentityMapping(
        Load, gBootstrapArena.PhysicalBase, gBootstrapArena.Plan.TotalSize);
}

static BOOLEAN WinOSAltHasExactIdentityMapping(
    const WINOS_ALT_KERNEL_LOAD_CONTEXT* Load,
    UINT64 PhysicalBase,
    UINT64 Length,
    UINT64 ExpectedFlags)
{
    UINTN index;
    UINTN matches = 0;

    if (Load == NULL || Length == 0)
        return FALSE;

    for (index = 0; index < Load->MappingRangeCount; ++index) {
        const WINOS_ALT_X64_MAPPING_RANGE* range =
            &Load->MappingRanges[index];
        if (range->VirtualBase == PhysicalBase &&
            range->PhysicalBase == PhysicalBase &&
            range->Length == Length &&
            range->LeafFlags == ExpectedFlags)
            ++matches;
    }

    return matches == 1;
}

static BOOLEAN WinOSAltValidateHandoffMappingInventory(
    const WINOS_ALT_KERNEL_LOAD_CONTEXT* Load)
{
    UINT64 kernel_stack_base;
    UINT64 kernel_stack_size;
    UINT64 memory_map_size;

    if (Load == NULL ||
        gHandoffResources.KernelStack.PhysicalBase >
            (~0ULL - WINOS_ALT_X64_PAGE_SIZE) ||
        gHandoffResources.KernelStack.AllocationPages >
            (~0ULL / WINOS_ALT_X64_PAGE_SIZE) ||
        gHandoffResources.MemoryMap.AllocationPages >
            (~0ULL / WINOS_ALT_X64_PAGE_SIZE))
        return FALSE;

    kernel_stack_base =
        (UINT64)gHandoffResources.KernelStack.PhysicalBase +
        WINOS_ALT_X64_PAGE_SIZE;
    kernel_stack_size =
        WINOS_ALT_HANDOFF_KERNEL_STACK_USABLE_PAGES *
        WINOS_ALT_X64_PAGE_SIZE;
    memory_map_size =
        (UINT64)gHandoffResources.MemoryMap.AllocationPages *
        WINOS_ALT_X64_PAGE_SIZE;

    return
        WinOSAltHasExactIdentityMapping(
            Load, gHandoffResources.BootInfo.PhysicalBase,
            WINOS_ALT_X64_PAGE_SIZE, WINOS_ALT_X64_PTE_PRESENT | WINOS_ALT_X64_PTE_WRITABLE | WINOS_ALT_X64_PTE_NX) &&
        WinOSAltHasExactIdentityMapping(
            Load, gHandoffResources.ArchitectureState.PhysicalBase,
            WINOS_ALT_X64_PAGE_SIZE, WINOS_ALT_X64_PTE_PRESENT | WINOS_ALT_X64_PTE_WRITABLE | WINOS_ALT_X64_PTE_NX) &&
        WinOSAltHasExactIdentityMapping(
            Load, gHandoffResources.MemoryMap.PhysicalBase,
            memory_map_size, WINOS_ALT_X64_PTE_PRESENT | WINOS_ALT_X64_PTE_WRITABLE | WINOS_ALT_X64_PTE_NX) &&
        WinOSAltHasExactIdentityMapping(
            Load, kernel_stack_base, kernel_stack_size, WINOS_ALT_X64_PTE_PRESENT | WINOS_ALT_X64_PTE_WRITABLE | WINOS_ALT_X64_PTE_NX) &&
        WinOSAltHasExactIdentityMapping(
            Load, gBootstrapArena.PhysicalBase,
            gBootstrapArena.Plan.TotalSize, WINOS_ALT_X64_PTE_PRESENT | WINOS_ALT_X64_PTE_WRITABLE | WINOS_ALT_X64_PTE_NX) &&
        WinOSAltHasExactIdentityMapping(
            Load, gTransitionStack.UsablePhysicalBase,            gTransitionStack.UsableSize,
            WINOS_ALT_X64_PTE_PRESENT | WINOS_ALT_X64_PTE_WRITABLE |
                WINOS_ALT_X64_PTE_NX) &&
        WinOSAltHasExactIdentityMapping(
            Load, gFramebufferSnapshot.PhysicalBase,
            gFramebufferSnapshot.MappingSize,
            WINOS_ALT_X64_PTE_PRESENT | WINOS_ALT_X64_PTE_WRITABLE |
                WINOS_ALT_X64_PTE_NX | WINOS_ALT_X64_PTE_PCD);
}

static EFI_STATUS WinOSAltFinalizeHandoffPreparation(
    WINOS_ALT_KERNEL_LOAD_CONTEXT* Load)
{
    EFI_STATUS status;
    UINTN map_size, map_key = 0, descriptor_size;
    UINT32 descriptor_version = 0;
    WINOS_ALT_FINAL_OWNED_RANGE owned_ranges[8];
    WINOS_ALT_PHYSICAL_RANGE framebuffer_forbidden[10];
    UINTN framebuffer_forbidden_index;
    WINOS_ALT_X64_PAGE_TABLE_VERIFY_REQUEST verify_request;

    if (Load == NULL || Load->BootServices == NULL ||
        Load->BootServices->GetMemoryMap == NULL ||
        !Load->InitialMapBuffer.Active.Owned ||
        Load->ProducerImageBase == 0 || Load->ProducerImagePages == 0 ||
        Load->LoadedImage.AllocationPages == 0 ||
        !WinOSAltValidateTransitionStack(&gTransitionStack))
        return EFI_INVALID_PARAMETER;

    /* No-grow final snapshot: allocation is forbidden from this point. */
    map_size = Load->InitialMapBuffer.Active.CapacityBytes;
    descriptor_size = Load->InitialMapBuffer.Active.DescriptorSize;
    status = Load->BootServices->GetMemoryMap(
        &map_size,
        (EFI_MEMORY_DESCRIPTOR*)(UINTN)Load->InitialMapBuffer.Active.PhysicalBase,
        &map_key, &descriptor_size, &descriptor_version);
    if (EFI_ERROR(status))
        return status == EFI_BUFFER_TOO_SMALL ? EFI_OUT_OF_RESOURCES : status;

    status = WinOSAltValidateOwnedMapBufferResult(
        &Load->InitialMapBuffer, map_size, descriptor_size);
    if (EFI_ERROR(status) ||
        descriptor_version != EFI_MEMORY_DESCRIPTOR_VERSION ||
        !WinOSAltHandoffMapCapacityCovers(map_size, descriptor_size))
        return EFI_ERROR(status) ? status : EFI_COMPROMISED_DATA;

    status = WinOSAltCalculateMemoryMapSizing(
        (const VOID*)(UINTN)Load->InitialMapBuffer.Active.PhysicalBase,
        map_size, descriptor_size,
        gCpuState.PhysicalAddressLimitExclusive,
        &Load->MemoryMapSizing);
    if (EFI_ERROR(status) ||
        !WinOSAltBootstrapArenaCoversMemoryMap(
            &gBootstrapArena.Plan, &Load->MemoryMapSizing))
        return EFI_ERROR(status) ? status : EFI_COMPROMISED_DATA;

    status = WinOSAltValidateFinalMemoryMapReservations(
        (const VOID*)(UINTN)Load->InitialMapBuffer.Active.PhysicalBase,
        map_size, descriptor_size,
        &gBootstrapArena, &gExternalTableAllocation);
    if (EFI_ERROR(status))
        return status;

    owned_ranges[0].PhysicalBase = Load->InitialMapBuffer.Active.PhysicalBase;
    owned_ranges[0].AllocationPages = Load->InitialMapBuffer.Active.AllocationPages;
    owned_ranges[0].ExpectedType = EfiLoaderData;

    owned_ranges[1].PhysicalBase = gTransitionStack.AllocationBase;
    owned_ranges[1].AllocationPages = gTransitionStack.AllocationPages;
    owned_ranges[1].ExpectedType = EfiLoaderData;

    owned_ranges[2].PhysicalBase = Load->LoadedImage.AllocationBase;
    owned_ranges[2].AllocationPages = Load->LoadedImage.AllocationPages;
    owned_ranges[2].ExpectedType = EfiLoaderData;

    owned_ranges[3].PhysicalBase = Load->ProducerImageBase;
    owned_ranges[3].AllocationPages = Load->ProducerImagePages;
    owned_ranges[3].ExpectedType = EfiLoaderCode;
    owned_ranges[4].PhysicalBase = gHandoffResources.BootInfo.PhysicalBase;
    owned_ranges[4].AllocationPages = gHandoffResources.BootInfo.AllocationPages;
    owned_ranges[4].ExpectedType = EfiLoaderData;
    owned_ranges[5].PhysicalBase = gHandoffResources.ArchitectureState.PhysicalBase;
    owned_ranges[5].AllocationPages = gHandoffResources.ArchitectureState.AllocationPages;
    owned_ranges[5].ExpectedType = EfiLoaderData;
    owned_ranges[6].PhysicalBase = gHandoffResources.MemoryMap.PhysicalBase;
    owned_ranges[6].AllocationPages = gHandoffResources.MemoryMap.AllocationPages;
    owned_ranges[6].ExpectedType = EfiLoaderData;
    owned_ranges[7].PhysicalBase = gHandoffResources.KernelStack.PhysicalBase;
    owned_ranges[7].AllocationPages = gHandoffResources.KernelStack.AllocationPages;
    owned_ranges[7].ExpectedType = EfiLoaderData;

    for (framebuffer_forbidden_index = 0;
         framebuffer_forbidden_index < 8; ++framebuffer_forbidden_index) {
        if (owned_ranges[framebuffer_forbidden_index].AllocationPages >
                (~0ULL / WINOS_ALT_X64_PAGE_SIZE))
            return EFI_COMPROMISED_DATA;
        framebuffer_forbidden[framebuffer_forbidden_index].Base =
            owned_ranges[framebuffer_forbidden_index].PhysicalBase;
        framebuffer_forbidden[framebuffer_forbidden_index].Length =
            (UINT64)owned_ranges[framebuffer_forbidden_index].AllocationPages *
                WINOS_ALT_X64_PAGE_SIZE;
    }
    framebuffer_forbidden[8].Base = gBootstrapArena.PhysicalBase;
    framebuffer_forbidden[8].Length = gBootstrapArena.Plan.TotalSize;
    framebuffer_forbidden[9].Base = gExternalTableAllocation.PhysicalBase;
    if (gExternalTableAllocation.AllocationPages >
            (~0ULL / WINOS_ALT_X64_PAGE_SIZE))
        return EFI_COMPROMISED_DATA;
    framebuffer_forbidden[9].Length =
        (UINT64)gExternalTableAllocation.AllocationPages *
            WINOS_ALT_X64_PAGE_SIZE;

    status = WinOSAltValidateFinalMemoryMapOwnedRanges(
        (const VOID*)(UINTN)Load->InitialMapBuffer.Active.PhysicalBase,
        map_size, descriptor_size, owned_ranges,
        sizeof(owned_ranges) / sizeof(owned_ranges[0]),
        &gBootstrapArena, &gExternalTableAllocation);
    if (EFI_ERROR(status))
        return status;

    verify_request.BuildRequest = &gPageTableBuildRequest;
    verify_request.BuildResult = &gPageTableBuildResult;
    verify_request.ForbiddenRanges = gPageTableForbiddenRanges;
    verify_request.ForbiddenRangeCount = 4;
    verify_request.OwnershipBitmap = gPageTableOwnershipBitmap;
    verify_request.OwnershipBitmapSize = sizeof(gPageTableOwnershipBitmap);
    if (WinOSAltVerifyPageTableHierarchy(&verify_request) !=
        WINOS_ALT_X64_VERIFY_OK)
        return EFI_COMPROMISED_DATA;

    Load->InitialMapSize = map_size;
    Load->InitialMapKey = map_key;
    Load->InitialDescriptorSize = descriptor_size;
    Load->InitialDescriptorVersion = descriptor_version;
    return EFI_SUCCESS;
}

static EFI_STATUS EFIAPI WinOSAltValidateEbsSnapshot(
    VOID* Context,
    const VOID* MemoryMap,
    UINTN MemoryMapSize,
    UINTN DescriptorSize,
    UINT32 DescriptorVersion)
{
    WINOS_ALT_KERNEL_LOAD_CONTEXT* load =
        (WINOS_ALT_KERNEL_LOAD_CONTEXT*)Context;
    WINOS_ALT_FINAL_OWNED_RANGE owned_ranges[8];
    WINOS_ALT_PHYSICAL_RANGE framebuffer_forbidden[10];
    UINTN framebuffer_forbidden_index;
    WINOS_ALT_X64_PAGE_TABLE_VERIFY_REQUEST verify_request;
    EFI_STATUS status;

    if (load == NULL || MemoryMap == NULL ||
        DescriptorVersion != EFI_MEMORY_DESCRIPTOR_VERSION ||
        load->ProducerImageBase == 0 || load->ProducerImagePages == 0 ||
        load->LoadedImage.AllocationPages == 0 ||
        !WinOSAltHandoffMapCapacityCovers(MemoryMapSize, DescriptorSize) ||
        EFI_ERROR(WinOSAltValidateHandoffResources(
            &gHandoffResources, NULL, 0)))
        return EFI_INVALID_PARAMETER;

    status = WinOSAltCalculateMemoryMapSizing(
        MemoryMap, MemoryMapSize, DescriptorSize,
        gCpuState.PhysicalAddressLimitExclusive,
        &load->MemoryMapSizing);
    if (EFI_ERROR(status) ||
        !WinOSAltBootstrapArenaCoversMemoryMap(
            &gBootstrapArena.Plan, &load->MemoryMapSizing))
        return EFI_ERROR(status) ? status : EFI_COMPROMISED_DATA;

    owned_ranges[0].PhysicalBase = load->InitialMapBuffer.Active.PhysicalBase;
    owned_ranges[0].AllocationPages = load->InitialMapBuffer.Active.AllocationPages;
    owned_ranges[0].ExpectedType = EfiLoaderData;
    owned_ranges[1].PhysicalBase = gTransitionStack.AllocationBase;
    owned_ranges[1].AllocationPages = gTransitionStack.AllocationPages;
    owned_ranges[1].ExpectedType = EfiLoaderData;
    owned_ranges[2].PhysicalBase = load->LoadedImage.AllocationBase;
    owned_ranges[2].AllocationPages = load->LoadedImage.AllocationPages;
    owned_ranges[2].ExpectedType = EfiLoaderData;
    owned_ranges[3].PhysicalBase = load->ProducerImageBase;
    owned_ranges[3].AllocationPages = load->ProducerImagePages;
    owned_ranges[3].ExpectedType = EfiLoaderCode;
    owned_ranges[4].PhysicalBase = gHandoffResources.BootInfo.PhysicalBase;
    owned_ranges[4].AllocationPages = gHandoffResources.BootInfo.AllocationPages;
    owned_ranges[4].ExpectedType = EfiLoaderData;
    owned_ranges[5].PhysicalBase = gHandoffResources.ArchitectureState.PhysicalBase;
    owned_ranges[5].AllocationPages = gHandoffResources.ArchitectureState.AllocationPages;
    owned_ranges[5].ExpectedType = EfiLoaderData;
    owned_ranges[6].PhysicalBase = gHandoffResources.MemoryMap.PhysicalBase;
    owned_ranges[6].AllocationPages = gHandoffResources.MemoryMap.AllocationPages;
    owned_ranges[6].ExpectedType = EfiLoaderData;
    owned_ranges[7].PhysicalBase = gHandoffResources.KernelStack.PhysicalBase;
    owned_ranges[7].AllocationPages = gHandoffResources.KernelStack.AllocationPages;
    owned_ranges[7].ExpectedType = EfiLoaderData;

    for (framebuffer_forbidden_index = 0;
         framebuffer_forbidden_index < 8; ++framebuffer_forbidden_index) {
        if (owned_ranges[framebuffer_forbidden_index].AllocationPages >
                (~0ULL / WINOS_ALT_X64_PAGE_SIZE))
            return EFI_COMPROMISED_DATA;
        framebuffer_forbidden[framebuffer_forbidden_index].Base =
            owned_ranges[framebuffer_forbidden_index].PhysicalBase;
        framebuffer_forbidden[framebuffer_forbidden_index].Length =
            (UINT64)owned_ranges[framebuffer_forbidden_index].AllocationPages *
                WINOS_ALT_X64_PAGE_SIZE;
    }
    framebuffer_forbidden[8].Base = gBootstrapArena.PhysicalBase;
    framebuffer_forbidden[8].Length = gBootstrapArena.Plan.TotalSize;
    framebuffer_forbidden[9].Base = gExternalTableAllocation.PhysicalBase;
    if (gExternalTableAllocation.AllocationPages >
            (~0ULL / WINOS_ALT_X64_PAGE_SIZE))
        return EFI_COMPROMISED_DATA;
    framebuffer_forbidden[9].Length =
        (UINT64)gExternalTableAllocation.AllocationPages *
            WINOS_ALT_X64_PAGE_SIZE;

    status = WinOSAltValidateFinalMemoryMapOwnedRanges(
        MemoryMap, MemoryMapSize, DescriptorSize,
        owned_ranges, sizeof(owned_ranges) / sizeof(owned_ranges[0]),
        &gBootstrapArena, &gExternalTableAllocation);
    if (EFI_ERROR(status))
        return status;

    status = WinOSAltValidateFramebufferMemoryMap(
        MemoryMap, MemoryMapSize, DescriptorSize,
        &gFramebufferSnapshot, framebuffer_forbidden,
        sizeof(framebuffer_forbidden) / sizeof(framebuffer_forbidden[0]));
    if (EFI_ERROR(status))
        return status;

    verify_request.BuildRequest = &gPageTableBuildRequest;
    verify_request.BuildResult = &gPageTableBuildResult;
    verify_request.ForbiddenRanges = gPageTableForbiddenRanges;
    verify_request.ForbiddenRangeCount = 4;
    verify_request.OwnershipBitmap = gPageTableOwnershipBitmap;
    verify_request.OwnershipBitmapSize = sizeof(gPageTableOwnershipBitmap);
    if (WinOSAltVerifyPageTableHierarchy(&verify_request) !=
        WINOS_ALT_X64_VERIFY_OK)
        return EFI_COMPROMISED_DATA;

    {
        WINOS_BOOT_INFO* boot_info =
            (WINOS_BOOT_INFO*)(UINTN)gHandoffResources.BootInfo.PhysicalBase;
        WINOS_BOOT_X86_64_STATE* architecture_state =
            (WINOS_BOOT_X86_64_STATE*)(UINTN)
                gHandoffResources.ArchitectureState.PhysicalBase;
        WINOS_MEMORY_REGION* regions =
            (WINOS_MEMORY_REGION*)(UINTN)gHandoffResources.MemoryMap.PhysicalBase;
        UINTN region_count = 0;

        if ((UINT64)(UINTN)boot_info !=
                (UINT64)gHandoffResources.BootInfo.PhysicalBase ||
            (UINT64)(UINTN)architecture_state !=
                (UINT64)gHandoffResources.ArchitectureState.PhysicalBase ||
            (UINT64)(UINTN)regions !=
                (UINT64)gHandoffResources.MemoryMap.PhysicalBase)
            return EFI_COMPROMISED_DATA;

        status = WinOSAltPopulateProtocolV3Handoff(
            MemoryMap, MemoryMapSize, DescriptorSize, DescriptorVersion,
            &gBootstrapArena, &gPageTableRoot, &gTransitionStack,
            &gHandoffResources, &gFramebufferSnapshot, regions,
            gHandoffResources.MemoryMapDescriptorCapacity,
            boot_info, architecture_state, &region_count);
        if (EFI_ERROR(status) ||
            region_count == 0 ||
            !WinOSAltValidateHandoffMappingInventory(load))
            return EFI_ERROR(status) ? status : EFI_COMPROMISED_DATA;

        WinOSAltWriteDebugCon(
            "WINOS_ALT_FRAMEBUFFER_HANDOFF: VALIDATED");
    }

    return EFI_SUCCESS;
}

static EFI_STATUS EFIAPI WinOSAltStackContinuation(VOID* Context)
{
    WINOS_ALT_KERNEL_LOAD_CONTEXT* load =
        (WINOS_ALT_KERNEL_LOAD_CONTEXT*)Context;
    volatile UINT8 stack_probe = 0;
    const UINT64 probe_address = (UINT64)(UINTN)&stack_probe;
    EFI_STATUS status;
    EFI_LOADED_IMAGE_PROTOCOL* producer_image = NULL;
    size_t producer_mapping_count = 0;

    gFailureStage = L"transition-stack continuation validation";
    if (load == NULL || load->BootServices == NULL ||
        load->ImageHandle == NULL ||
        probe_address < gTransitionStack.UsablePhysicalBase ||
        probe_address >= gTransitionStack.UsableTop)
        return EFI_COMPROMISED_DATA;

    gFailureStage = L"GOP discovery and framebuffer snapshot";
    status = WinOSAltCaptureGopSnapshot(
        load->BootServices,
        gCpuState.PhysicalAddressLimitExclusive,
        &gFramebufferSnapshot);
    if (EFI_ERROR(status) || !gFramebufferSnapshot.Valid)
        return EFI_ERROR(status) ? status : EFI_COMPROMISED_DATA;

    gFailureStage = L"producer loaded-image protocol";