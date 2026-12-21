#include <Uefi.h>
#include <Pi/PiDxeCis.h>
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

static EFI_GUID gWinOSAltDxeServicesTableGuid = {
    0x05AD34BA, 0x6F02, 0x4214,
    { 0x95, 0x2E, 0x4D, 0xA0, 0x39, 0x8E, 0x2B, 0xB9 }
};

static EFI_GUID gWinOSAltLoadedImageProtocolGuid = {
    0x5B1B31A1, 0x9562, 0x11D2,
    { 0x8E, 0x3F, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B }
};

/* EDK-II application-entry glue metadata. */
extern CONST UINT32 _gUefiDriverRevision = 0;

/* EDK-II glue symbols referenced by the application entry/library set. */
CHAR8* gEfiCallerBaseName = "WinOS-AltEFI";

typedef VOID (EFIAPI *WINOS_ALT_KERNEL_ENTRY)(
    VOID* BootInfo,
    UINT64 ProducerRootPhysical,
    UINT64 KernelStackTop,
    UINT64 RecursiveMappingIndex);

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
static WINOS_ALT_GCD_MMIO_SNAPSHOT gFramebufferGcdSnapshot;
static WINOS_ALT_BOOTSTRAP_ARENA gBootstrapArena;
#define WINOS_ALT_EXTERNAL_INVENTORY_CAPACITY 512U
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
static const CHAR8* gSnapshotFailureStage = "NOT_RUN";
static EFI_STATUS gSnapshotFailureStatus = EFI_SUCCESS;
static UINTN gSnapshotDescriptorCount = 0;
static UINTN gSnapshotDescriptorCapacity = 0;
static UINT64 gSnapshotUncoveredAddress = 0;
static VOID WinOSAltWriteDebugHex(const CHAR8* Label, UINT64 Value);
static const VOID* gSnapshotMemoryMap = NULL;
static UINTN gSnapshotDescriptorSize = 0;

#if defined(WINOS_ALT_TEST_FORCE_MEMORY_MAP_GROWTH)
static BOOLEAN gMemoryMapGrowthTestInjected = FALSE;
static BOOLEAN gMemoryMapGrowthTestCompleted = FALSE;
#endif

#if defined(WINOS_ALT_TEST_FORCE_EBS_STALE_KEY)
static EFI_BOOT_SERVICES* gEbsRetryTestBootServices = NULL;
static BOOLEAN gEbsRetryTestKeyInjected = FALSE;
static BOOLEAN gEbsRetryTestFirmwareRejected = FALSE;

static EFI_STATUS EFIAPI WinOSAltEbsRetryTestGetMemoryMap(
    UINTN* MemoryMapSize,
    EFI_MEMORY_DESCRIPTOR* MemoryMap,
    UINTN* MapKey,
    UINTN* DescriptorSize,
    UINT32* DescriptorVersion)
{
    EFI_STATUS status;

    status = gEbsRetryTestBootServices->GetMemoryMap(
        MemoryMapSize, MemoryMap, MapKey,
        DescriptorSize, DescriptorVersion);
    if (status == EFI_SUCCESS && !gEbsRetryTestKeyInjected) {
        *MapKey ^= ((UINTN)1 << (sizeof(UINTN) * 8 - 1));
        gEbsRetryTestKeyInjected = TRUE;
    }
    return status;
}

static EFI_STATUS EFIAPI WinOSAltEbsRetryTestExitBootServices(
    EFI_HANDLE ImageHandle,
    UINTN MapKey)
{
    EFI_STATUS status = gEbsRetryTestBootServices->ExitBootServices(
        ImageHandle, MapKey);

    if (gEbsRetryTestKeyInjected && status == EFI_INVALID_PARAMETER)
        gEbsRetryTestFirmwareRejected = TRUE;
    return status;
}
#endif

static VOID WinOSAltDumpFramebufferMapDescriptors(VOID)
{
    const UINT8* bytes = (const UINT8*)gSnapshotMemoryMap;
    UINTN index;
    UINTN nearby_matches = 0;
    UINTN mmio_matches = 0;
    UINTN type_counts[16] = { 0 };
    UINT64 maximum_end = 0;
    UINT64 maximum_start = 0;
    UINT64 maximum_pages = 0;
    UINT32 maximum_type = 0;
    BOOLEAN have_maximum = FALSE;
    const UINT64 window_base = 0x7F000000ULL;
    const UINT64 window_end = 0x81000000ULL;

    if (bytes == NULL || gSnapshotDescriptorSize <
            sizeof(EFI_MEMORY_DESCRIPTOR))
        return;

    for (index = 0; index < gSnapshotDescriptorCount; ++index) {
        const EFI_MEMORY_DESCRIPTOR* descriptor =
            (const EFI_MEMORY_DESCRIPTOR*)(
                bytes + index * gSnapshotDescriptorSize);
        UINT64 length;
        UINT64 end;
        BOOLEAN nearby;
        UINT32 type = (UINT32)descriptor->Type;

        if (type < 16U)
            ++type_counts[type];

        if (descriptor->NumberOfPages == 0 ||
            descriptor->NumberOfPages >
                (~0ULL / WINOS_ALT_X64_PAGE_SIZE))
            continue;
        length = descriptor->NumberOfPages * WINOS_ALT_X64_PAGE_SIZE;
        if (descriptor->PhysicalStart > (~0ULL - length))
            continue;
        end = descriptor->PhysicalStart + length;
        nearby = descriptor->PhysicalStart < window_end &&
            end > window_base;

        if (!have_maximum || end > maximum_end) {
            have_maximum = TRUE;
            maximum_end = end;
            maximum_start = descriptor->PhysicalStart;
            maximum_pages = descriptor->NumberOfPages;
            maximum_type = type;
        }

        if (nearby) {
            ++nearby_matches;
            WinOSAltWriteDebugHex("FB_NEAR_DESCRIPTOR_TYPE=0x",
                (UINT64)descriptor->Type);
            WinOSAltWriteDebugHex("FB_NEAR_DESCRIPTOR_START=0x",
                (UINT64)descriptor->PhysicalStart);
            WinOSAltWriteDebugHex("FB_NEAR_DESCRIPTOR_PAGES=0x",
                descriptor->NumberOfPages);
        }

        if (type == (UINT32)EfiMemoryMappedIO) {
            ++mmio_matches;
            WinOSAltWriteDebugHex("FB_ANY_MMIO_DESCRIPTOR_START=0x",
                (UINT64)descriptor->PhysicalStart);
            WinOSAltWriteDebugHex("FB_ANY_MMIO_DESCRIPTOR_PAGES=0x",
                descriptor->NumberOfPages);
        }
    }

    WinOSAltWriteDebugHex("FB_NEAR_DESCRIPTOR_COUNT=0x", nearby_matches);
    WinOSAltWriteDebugHex("FB_ANY_MMIO_DESCRIPTOR_COUNT=0x", mmio_matches);
    if (have_maximum) {
        WinOSAltWriteDebugHex("FB_MAP_MAX_END=0x", maximum_end);
        WinOSAltWriteDebugHex("FB_MAP_MAX_END_TYPE=0x",
            (UINT64)maximum_type);
        WinOSAltWriteDebugHex("FB_MAP_MAX_END_START=0x", maximum_start);
        WinOSAltWriteDebugHex("FB_MAP_MAX_END_PAGES=0x", maximum_pages);
    }
    for (index = 0; index < 16U; ++index) {
        CHAR8 label[24];
        static const CHAR8 prefix[] = "FB_MAP_TYPE_";
        UINTN position = 0;
        UINTN value = index;
        CHAR8 digits[2];
        UINTN digit_count = 0;

        while (prefix[position] != '\0') {
            label[position] = prefix[position];
            ++position;
        }
        do {
            digits[digit_count++] = (CHAR8)('0' + (value % 10U));
            value /= 10U;
        } while (value != 0 && digit_count < sizeof(digits));
        while (digit_count != 0)
            label[position++] = digits[--digit_count];
        label[position++] = '_';
        label[position++] = 'C';
        label[position++] = 'O';
        label[position++] = 'U';
        label[position++] = 'N';
        label[position++] = 'T';
        label[position++] = '=';
        label[position] = '\0';
        WinOSAltWriteDebugHex(label, (UINT64)type_counts[index]);
    }
}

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

static VOID WinOSAltWriteDebugHex(const CHAR8* Label, UINT64 Value)
{
    static const CHAR8 digits[] = "0123456789ABCDEF";
    CHAR8 buffer[17];
    UINTN index;

    if (Label != NULL)
        WinOSAltWriteDebugCon(Label);
    for (index = 0; index < 16; ++index) {
        UINTN shift = (15U - index) * 4U;
        buffer[index] = digits[(Value >> shift) & 0xFULL];
    }
    buffer[16] = 0;
    WinOSAltWriteDebugCon(buffer);
}
static EFI_STATUS WinOSAltCaptureFramebufferGcdSnapshot(
    EFI_BOOT_SERVICES* BootServices)
{
    EFI_DXE_SERVICES* dxe_services = NULL;
    EFI_GCD_MEMORY_SPACE_DESCRIPTOR* descriptors = NULL;
    EFI_STATUS status;
    EFI_STATUS free_status = EFI_SUCCESS;
    UINTN descriptor_count = 0;
    UINTN index;
    UINTN overlap_count = 0;
    UINT64 framebuffer_base = gFramebufferSnapshot.PhysicalBase;
    UINT64 framebuffer_end;
    WINOS_ALT_GCD_MMIO_SNAPSHOT candidate;

    candidate.Base = 0;
    candidate.Length = 0;
    candidate.Attributes = 0;
    candidate.Capabilities = 0;
    candidate.MemoryType = 0;
    candidate.Valid = FALSE;
    gFramebufferGcdSnapshot.Base = 0;
    gFramebufferGcdSnapshot.Length = 0;
    gFramebufferGcdSnapshot.Attributes = 0;
    gFramebufferGcdSnapshot.Capabilities = 0;
    gFramebufferGcdSnapshot.MemoryType = 0;
    gFramebufferGcdSnapshot.Valid = FALSE;

    if (BootServices == NULL || BootServices->FreePool == NULL ||
        gFramebufferSnapshot.MappingSize == 0 ||
        framebuffer_base > (~(UINT64)0 - gFramebufferSnapshot.MappingSize))
        return EFI_INVALID_PARAMETER;

    framebuffer_end = framebuffer_base + gFramebufferSnapshot.MappingSize;
    status = EfiGetSystemConfigurationTable(
        &gWinOSAltDxeServicesTableGuid, (VOID**)&dxe_services);
    WinOSAltWriteDebugHex("FB_GCD_TABLE_STATUS=0x", status);
    if (EFI_ERROR(status) || dxe_services == NULL)
        return EFI_ERROR(status) ? status : EFI_NOT_FOUND;
    if (dxe_services->GetMemorySpaceMap == NULL)
        return EFI_UNSUPPORTED;

    status = dxe_services->GetMemorySpaceMap(
        &descriptor_count, &descriptors);
    WinOSAltWriteDebugHex("FB_GCD_MAP_STATUS=0x", status);
    if (EFI_ERROR(status)) {
        if (descriptors != NULL)
            BootServices->FreePool(descriptors);
        return status;
    }
    if (descriptors == NULL || descriptor_count == 0) {
        if (descriptors != NULL) {
            free_status = BootServices->FreePool(descriptors);
            WinOSAltWriteDebugHex(
                "FB_GCD_MAP_FREE_STATUS=0x", free_status);
            if (EFI_ERROR(free_status))
                return free_status;
        }
        return EFI_COMPROMISED_DATA;
    }

    WinOSAltWriteDebugHex(
        "FB_GCD_DESCRIPTOR_COUNT=0x", descriptor_count);

    for (index = 0; index < descriptor_count; ++index) {
        const EFI_GCD_MEMORY_SPACE_DESCRIPTOR* descriptor =
            &descriptors[index];
        UINT64 descriptor_end;

        if (descriptor->Length == 0 ||
            descriptor->BaseAddress >
                (~(UINT64)0 - descriptor->Length)) {
            status = EFI_COMPROMISED_DATA;
            goto cleanup;
        }
        descriptor_end = descriptor->BaseAddress + descriptor->Length;
        if (descriptor->BaseAddress < framebuffer_end &&
            descriptor_end > framebuffer_base) {
            ++overlap_count;
            WinOSAltWriteDebugHex(
                "FB_GCD_OVERLAP_BASE=0x", descriptor->BaseAddress);
            WinOSAltWriteDebugHex(
                "FB_GCD_OVERLAP_LENGTH=0x", descriptor->Length);
            WinOSAltWriteDebugHex(
                "FB_GCD_OVERLAP_TYPE=0x",
                (UINT64)descriptor->GcdMemoryType);
            WinOSAltWriteDebugHex(
                "FB_GCD_OVERLAP_ATTRIBUTES=0x",
                descriptor->Attributes);
            WinOSAltWriteDebugHex(
                "FB_GCD_OVERLAP_CAPABILITIES=0x",
                descriptor->Capabilities);
            if (overlap_count == 1) {
                candidate.Base = descriptor->BaseAddress;
                candidate.Length = descriptor->Length;
                candidate.MemoryType = (UINT32)descriptor->GcdMemoryType;
                candidate.Attributes = descriptor->Attributes;
                candidate.Capabilities = descriptor->Capabilities;
            }
        }
    }

    WinOSAltWriteDebugHex("FB_GCD_OVERLAP_COUNT=0x", overlap_count);
    if (overlap_count != 1 ||
        candidate.MemoryType !=
            (UINT32)EfiGcdMemoryTypeMemoryMappedIo ||
        (candidate.Base & (WINOS_ALT_X64_PAGE_SIZE - 1ULL)) != 0 ||
        (candidate.Length & (WINOS_ALT_X64_PAGE_SIZE - 1ULL)) != 0 ||
        candidate.Base > framebuffer_base ||
        candidate.Length > (~(UINT64)0 - candidate.Base) ||
        candidate.Base + candidate.Length < framebuffer_end) {
        status = EFI_UNSUPPORTED;
        goto cleanup;
    }

    candidate.Valid = TRUE;
    status = EFI_SUCCESS;

cleanup:
    if (descriptors != NULL)
        free_status = BootServices->FreePool(descriptors);
    WinOSAltWriteDebugHex("FB_GCD_MAP_FREE_STATUS=0x", free_status);
    if (EFI_ERROR(free_status))
        return free_status;
    if (!EFI_ERROR(status))
        gFramebufferGcdSnapshot = candidate;
    return status;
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
#if defined(WINOS_ALT_TEST_FORCE_MEMORY_MAP_GROWTH)
        /*
         * Exercise the real pre-EBS replacement path once. The successful
         * snapshot and its key are deliberately discarded; the next loop
         * iteration must obtain a fresh map and key from firmware.
         */
        if (status == EFI_SUCCESS && !gMemoryMapGrowthTestInjected) {
            if (descriptor_size < sizeof(EFI_MEMORY_DESCRIPTOR) ||
                (descriptor_size % sizeof(UINT64)) != 0 ||
                Load->InitialMapBuffer.Active.CapacityBytes >
                    (UINTN)~(UINTN)0 - descriptor_size)
                return EFI_COMPROMISED_DATA;
            required_bytes =
                Load->InitialMapBuffer.Active.CapacityBytes + descriptor_size;
            status = EFI_BUFFER_TOO_SMALL;
            gMemoryMapGrowthTestInjected = TRUE;
            WinOSAltWriteDebugCon(
                "WINOS_ALT_TEST_MEMORY_MAP_GROWTH: INJECTED");
        } else if (status == EFI_SUCCESS &&
                   gMemoryMapGrowthTestInjected &&
                   !gMemoryMapGrowthTestCompleted) {
            gMemoryMapGrowthTestCompleted = TRUE;
            WinOSAltWriteDebugCon(
                "WINOS_ALT_TEST_MEMORY_MAP_GROWTH: FRESH_MAP_CONFIRMED");
        }
#endif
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
    if (Load == NULL) return EFI_INVALID_PARAMETER;

    /*
     * The arena must map itself. Its physical placement and full allocation
     * length are known only after AllocateBootstrapArena succeeds, so analyze
     * that candidate mapping and retry with the newly derived pool budget
     * when the first plan was too small.
     */
    for (attempt = 0; attempt < 8; ++attempt) {
        WINOS_ALT_BOOTSTRAP_ARENA_PLAN plan;
        UINTN original_mapping_count;
        WINOS_ALT_X64_PLAN_STATUS mapping_status;

        status = WinOSAltCalculateBootstrapArenaPlan(
            &Load->MemoryMapSizing, &Load->TableBudget,
            additional_reserve_pages, &plan);
        if (EFI_ERROR(status)) return status;

        status = WinOSAltAllocateBootstrapArena(
            Load->BootServices, gCpuState.PhysicalAddressLimitExclusive,
            &plan, &gBootstrapArena);
        if (EFI_ERROR(status)) {
            if (gBootstrapArena.AllocationPages != 0) {
                EFI_STATUS cleanup_status =
                    WinOSAltReleaseBootstrapArena(
                        Load->BootServices, &gBootstrapArena);
                if (EFI_ERROR(cleanup_status)) return cleanup_status;
            }
            return status;
        }

        status = WinOSAltRefreshMemoryMap(Load);
        if (EFI_ERROR(status)) {
            EFI_STATUS cleanup_status =
                WinOSAltReleaseBootstrapArena(
                    Load->BootServices, &gBootstrapArena);
            return EFI_ERROR(cleanup_status) ? cleanup_status : status;
        }

        if (!WinOSAltBootstrapArenaCoversMemoryMap(
                &gBootstrapArena.Plan, &Load->MemoryMapSizing)) {
            status = WinOSAltReleaseBootstrapArena(
                Load->BootServices, &gBootstrapArena);
            if (EFI_ERROR(status)) return status;
            continue;
        }

        status = WinOSAltValidateBootstrapArenaMemoryMap(
            (const VOID*)(UINTN)Load->InitialMapBuffer.Active.PhysicalBase,
            Load->InitialMapSize, Load->InitialDescriptorSize,
            &gBootstrapArena);
        if (EFI_ERROR(status)) {
            EFI_STATUS cleanup_status =
                WinOSAltReleaseBootstrapArena(
                    Load->BootServices, &gBootstrapArena);
            return EFI_ERROR(cleanup_status) ? cleanup_status : status;
        }

        original_mapping_count = Load->MappingRangeCount;
        if (original_mapping_count >= WINOS_ALT_X64_MAX_MAPPING_RANGES) {
            status = WinOSAltReleaseBootstrapArena(
                Load->BootServices, &gBootstrapArena);
            return EFI_ERROR(status) ? status : EFI_OUT_OF_RESOURCES;
        }

        Load->MappingRanges[original_mapping_count].VirtualBase =
            (UINT64)gBootstrapArena.PhysicalBase;
        Load->MappingRanges[original_mapping_count].PhysicalBase =
            (UINT64)gBootstrapArena.PhysicalBase;
        Load->MappingRanges[original_mapping_count].Length =
            gBootstrapArena.Plan.TotalSize;
        Load->MappingRanges[original_mapping_count].LeafFlags =
            WINOS_ALT_X64_PTE_PRESENT |
            WINOS_ALT_X64_PTE_WRITABLE |
            WINOS_ALT_X64_PTE_NX;
        Load->MappingRangeCount = original_mapping_count + 1;

        mapping_status = WinOSAltX64AnalyzeMappingPlan(
            Load->MappingRanges, Load->MappingRangeCount,
            gCpuState.PhysicalAddressLimitExclusive,
            WINOS_ALT_X64_RECURSIVE_INDEX, &Load->TableBudget);

        Load->MappingRangeCount = original_mapping_count;

        if (mapping_status != WINOS_ALT_X64_PLAN_OK) {
            status = WinOSAltReleaseBootstrapArena(
                Load->BootServices, &gBootstrapArena);
            return EFI_ERROR(status) ? status : EFI_COMPROMISED_DATA;
        }

        WinOSAltWriteDebugHex(
            "WINOS_ALT_ARENA_DIAG: FINAL_POOL_REQUIRED_PAGES=0x",
            Load->TableBudget.BootstrapPoolMinimumPages);
        WinOSAltWriteDebugHex(
            "WINOS_ALT_ARENA_DIAG: CANDIDATE_POOL_CAPACITY_PAGES=0x",
            gBootstrapArena.Plan.PageTablePoolSize /
                WINOS_ALT_X64_PAGE_SIZE);

        if (WinOSAltBootstrapArenaPoolCoversBudget(
                &gBootstrapArena.Plan, &Load->TableBudget))
            return EFI_SUCCESS;

        WinOSAltWriteDebugCon(
            "WINOS_ALT_ARENA_DIAG: SELF_MAP_CAPACITY_RETRY");
        status = WinOSAltReleaseBootstrapArena(
            Load->BootServices, &gBootstrapArena);
        if (EFI_ERROR(status)) return status;
    }

    WinOSAltWriteDebugCon(
        "WINOS_ALT_ARENA_DIAG: SELF_MAP_SIZING_DID_NOT_CONVERGE");
    return EFI_ABORTED;
}
static EFI_STATUS WinOSAltBuildAndVerifyPageTables(WINOS_ALT_KERNEL_LOAD_CONTEXT* Load)
{
    EFI_STATUS status;
    WINOS_ALT_X64_BUILD_STATUS build_status;
    WINOS_ALT_X64_VERIFY_STATUS verify_status;
    WINOS_ALT_X64_PAGE_TABLE_VERIFY_REQUEST verify_request;

    WinOSAltWriteDebugCon("WINOS_ALT_TABLE_DIAG: BUILD_AND_VERIFY_ENTERED");
    if (Load == NULL) {
        WinOSAltWriteDebugHex("WINOS_ALT_TABLE_DIAG: INPUT_STATUS=0x",
            EFI_INVALID_PARAMETER);
        return EFI_INVALID_PARAMETER;
    }
    WinOSAltWriteDebugHex("WINOS_ALT_TABLE_DIAG: MAPPING_RANGE_COUNT=0x",
        Load->MappingRangeCount);
    WinOSAltWriteDebugHex("WINOS_ALT_TABLE_DIAG: BOOTSTRAP_ALLOCATION_PAGES=0x",
        gBootstrapArena.AllocationPages);
    if (Load->BootServices == NULL ||
        Load->MappingRangeCount == 0 ||
        Load->MappingRangeCount > WINOS_ALT_X64_MAX_MAPPING_RANGES ||
        gBootstrapArena.AllocationPages == 0) {
        WinOSAltWriteDebugHex("WINOS_ALT_TABLE_DIAG: INPUT_STATUS=0x",
            EFI_INVALID_PARAMETER);
        return EFI_INVALID_PARAMETER;
    }

    WinOSAltWriteDebugHex("WINOS_ALT_TABLE_DIAG: BOOTSTRAP_POOL_REQUIRED_PAGES=0x",
        Load->TableBudget.BootstrapPoolMinimumPages);
    WinOSAltWriteDebugHex("WINOS_ALT_TABLE_DIAG: BOOTSTRAP_POOL_CAPACITY_PAGES=0x",
        gBootstrapArena.Plan.PageTablePoolSize / WINOS_ALT_X64_PAGE_SIZE);
    if (Load->TableBudget.BootstrapPoolMinimumPages >
        gBootstrapArena.Plan.PageTablePoolSize / WINOS_ALT_X64_PAGE_SIZE) {
        WinOSAltWriteDebugCon(
            "WINOS_ALT_TABLE_DIAG: BOOTSTRAP_POOL_CAPACITY_FAILED");
        return EFI_OUT_OF_RESOURCES;
    }

    status = WinOSAltAllocateExternalTableStore(
        Load->BootServices,
        gCpuState.PhysicalAddressLimitExclusive,
        &gBootstrapArena,
        &Load->TableBudget,
        gExternalTableInventory,
        WINOS_ALT_EXTERNAL_INVENTORY_CAPACITY,
        &gExternalTableAllocation);
    if (EFI_ERROR(status)) {
        WinOSAltWriteDebugHex("WINOS_ALT_TABLE_DIAG: EXTERNAL_ALLOC_EFI_STATUS=0x", status);
        return status;
    }
    WinOSAltWriteDebugHex("WINOS_ALT_TABLE_DIAG: EXTERNAL_ALLOC_PAGES=0x",
        gExternalTableAllocation.AllocationPages);

    status = WinOSAltRefreshMemoryMap(Load);
    if (EFI_ERROR(status)) {
        WinOSAltWriteDebugHex("WINOS_ALT_TABLE_DIAG: REFRESH_MAP_EFI_STATUS=0x", status);
        return status;
    }
    if (!WinOSAltBootstrapArenaCoversMemoryMap(
            &gBootstrapArena.Plan, &Load->MemoryMapSizing)) {
        WinOSAltWriteDebugCon("WINOS_ALT_TABLE_DIAG: BOOTSTRAP_ARENA_MAP_COVERAGE_FAILED");
        return EFI_COMPROMISED_DATA;
    }
    status = WinOSAltValidateBootstrapArenaMemoryMap(
        (const VOID*)(UINTN)Load->InitialMapBuffer.Active.PhysicalBase,
        Load->InitialMapSize, Load->InitialDescriptorSize,
        &gBootstrapArena);
    if (EFI_ERROR(status)) {
        WinOSAltWriteDebugHex("WINOS_ALT_TABLE_DIAG: BOOTSTRAP_MAP_VALIDATE_EFI_STATUS=0x", status);
        return status;
    }
    status = WinOSAltValidateExternalTableStoreMemoryMap(
        (const VOID*)(UINTN)Load->InitialMapBuffer.Active.PhysicalBase,
        Load->InitialMapSize, Load->InitialDescriptorSize,
        &gBootstrapArena, &gExternalTableAllocation);
    if (EFI_ERROR(status)) {
        WinOSAltWriteDebugHex("WINOS_ALT_TABLE_DIAG: EXTERNAL_MAP_VALIDATE_EFI_STATUS=0x", status);
        return status;
    }

    status = WinOSAltSelectProducerRootPage(
        &gBootstrapArena, &gPageTableRoot);
    WinOSAltWriteDebugHex(
        "WINOS_ALT_TABLE_DIAG: ROOT_SELECT_EFI_STATUS=0x", status);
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
    build_status = WinOSAltBuildPageTableHierarchy(
        &gPageTableBuildRequest, &gPageTableBuildResult);
    if (build_status != WINOS_ALT_X64_BUILD_OK) {
        WinOSAltWriteDebugHex("WINOS_ALT_TABLE_DIAG: BUILDER_STATUS=0x",
            (UINT64)build_status);
        WinOSAltWriteDebugHex("WINOS_ALT_TABLE_DIAG: REQUIRED_PAGES=0x",
            Load->TableBudget.ExternalPagesRequired);
        WinOSAltWriteDebugHex("WINOS_ALT_TABLE_DIAG: CAPACITY_PAGES=0x",
            gPageTableExternalStore.PageCount);
        return EFI_COMPROMISED_DATA;
    }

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
    verify_status = WinOSAltVerifyPageTableHierarchy(&verify_request);
    if (verify_status != WINOS_ALT_X64_VERIFY_OK) {
        WinOSAltWriteDebugHex("WINOS_ALT_TABLE_DIAG: VERIFIER_STATUS=0x",
            (UINT64)verify_status);
        WinOSAltWriteDebugHex("WINOS_ALT_TABLE_DIAG: REQUIRED_PAGES=0x",
            Load->TableBudget.ExternalPagesRequired);
        WinOSAltWriteDebugHex("WINOS_ALT_TABLE_DIAG: CAPACITY_PAGES=0x",
            gPageTableExternalStore.PageCount);
        return EFI_COMPROMISED_DATA;
    }

    /*
     * This callback runs inside the live EBS orchestration frame, immediately
     * before the first attempt or a stale-key retry. Include that call depth
     * in the owned-stack high-water gate.
     */
    gTransitionStackHighWaterBytes =
        WinOSAltMeasureTransitionStackHighWater(&gTransitionStack);
    WinOSAltWriteDebugHex(
        "WINOS_ALT_TABLE_DIAG: STACK_HIGH_WATER_BYTES=0x",
        gTransitionStackHighWaterBytes);
    if (gTransitionStackHighWaterBytes >
        WINOS_ALT_STACK_MAX_MEASURED_USE) {
        WinOSAltWriteDebugCon(
            "WINOS_ALT_TABLE_DIAG: STACK_HIGH_WATER_LIMIT_FAILED");
        return EFI_OUT_OF_RESOURCES;
    }

    WinOSAltWriteDebugCon("WINOS_ALT_TABLE_DIAG: BUILD_AND_VERIFY_SUCCEEDED");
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
            Load, gTransitionStack.UsablePhysicalBase,
            gTransitionStack.UsableSize,
            WINOS_ALT_X64_PTE_PRESENT | WINOS_ALT_X64_PTE_WRITABLE |
                WINOS_ALT_X64_PTE_NX) &&
        WinOSAltHasExactIdentityMapping(
            Load, gFramebufferSnapshot.PhysicalBase,
            gFramebufferSnapshot.MappingSize,
            WINOS_ALT_X64_PTE_PRESENT | WINOS_ALT_X64_PTE_WRITABLE |
                WINOS_ALT_X64_PTE_NX | WINOS_ALT_X64_PTE_PCD);
}

static BOOLEAN WinOSAltValidateKernelEntryEnvelope(
    const WINOS_ALT_KERNEL_LOAD_CONTEXT* Load)
{
    UINT64 kernel_stack_offset;
    UINT64 kernel_stack_top;

    if (Load == NULL ||
        Load->LoadedImage.EntryPoint == 0 ||
        Load->LoadedImage.AllocationBase == 0 ||
        Load->LoadedImage.ImageSize == 0 ||
        Load->LoadedImage.EntryPoint < Load->LoadedImage.AllocationBase ||
        Load->LoadedImage.EntryPoint - Load->LoadedImage.AllocationBase >=
            Load->LoadedImage.ImageSize ||
        !gPageTableRoot.Selected ||
        gPageTableRoot.RootPhysicalAddress == 0 ||
        gPageTableRoot.RootPhysicalAddress !=
            gPageTableRoot.RootVirtualAddress ||
        (gPageTableRoot.RootPhysicalAddress &
            (WINOS_ALT_X64_PAGE_SIZE - 1ULL)) != 0 ||
        gHandoffResources.BootInfo.PhysicalBase == 0 ||
        (gHandoffResources.BootInfo.PhysicalBase &
            (WINOS_ALT_X64_PAGE_SIZE - 1ULL)) != 0 ||
        gHandoffResources.KernelStack.AllocationPages !=
            WINOS_ALT_HANDOFF_KERNEL_STACK_TOTAL_PAGES ||
        gHandoffResources.KernelStack.PhysicalBase >
            (~0ULL - ((WINOS_ALT_HANDOFF_KERNEL_STACK_TOTAL_PAGES - 1ULL) *
                WINOS_ALT_X64_PAGE_SIZE)))
        return FALSE;

    kernel_stack_offset =
        (WINOS_ALT_HANDOFF_KERNEL_STACK_TOTAL_PAGES - 1ULL) *
        WINOS_ALT_X64_PAGE_SIZE;
    kernel_stack_top =
        (UINT64)gHandoffResources.KernelStack.PhysicalBase +
        kernel_stack_offset;

    return kernel_stack_top != 0 &&
        (kernel_stack_top & 0xFULL) == 0 &&
        WINOS_ALT_X64_RECURSIVE_INDEX > 0 &&
        WINOS_ALT_X64_RECURSIVE_INDEX < 512;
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
        !WinOSAltValidateTransitionStack(&gTransitionStack) ||
        !WinOSAltValidateKernelEntryEnvelope(Load))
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
    gSnapshotFailureStage = "CALLBACK_INPUT_VALIDATION";
    gSnapshotFailureStatus = EFI_INVALID_PARAMETER;
    gSnapshotDescriptorCount = 0;
    gSnapshotDescriptorCapacity = gHandoffResources.MemoryMapDescriptorCapacity;
    gSnapshotMemoryMap = MemoryMap;
    gSnapshotDescriptorSize = DescriptorSize;
    if (load == NULL || MemoryMap == NULL ||
        DescriptorVersion != EFI_MEMORY_DESCRIPTOR_VERSION ||
        load->ProducerImageBase == 0 || load->ProducerImagePages == 0 ||
        load->LoadedImage.AllocationPages == 0 ||
        !WinOSAltHandoffMapCapacityCovers(MemoryMapSize, DescriptorSize) ||
        EFI_ERROR(WinOSAltValidateHandoffResources(
            &gHandoffResources, NULL, 0)))
        return EFI_INVALID_PARAMETER;

    gSnapshotFailureStage = "MEMORY_MAP_SIZING";
    status = WinOSAltCalculateMemoryMapSizing(
        MemoryMap, MemoryMapSize, DescriptorSize,
        gCpuState.PhysicalAddressLimitExclusive,
        &load->MemoryMapSizing);
    if (EFI_ERROR(status)) {
        gSnapshotFailureStatus = status;
        return status;
    }
    gSnapshotDescriptorCount = load->MemoryMapSizing.DescriptorCount;
    if (!WinOSAltBootstrapArenaCoversMemoryMap(
            &gBootstrapArena.Plan, &load->MemoryMapSizing)) {
        gSnapshotFailureStage = "BOOTSTRAP_ARENA_COVERAGE";
        gSnapshotFailureStatus = EFI_COMPROMISED_DATA;
        return EFI_COMPROMISED_DATA;
    }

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

    gSnapshotFailureStage = "FINAL_OWNED_RANGES";
    status = WinOSAltValidateFinalMemoryMapOwnedRanges(
        MemoryMap, MemoryMapSize, DescriptorSize,
        owned_ranges, sizeof(owned_ranges) / sizeof(owned_ranges[0]),
        &gBootstrapArena, &gExternalTableAllocation);
    if (EFI_ERROR(status)) {
        gSnapshotFailureStatus = status;
        return status;
    }

    gSnapshotFailureStage = "FRAMEBUFFER_MEMORY_MAP";
    gSnapshotFailureStage = "FRAMEBUFFER_MEMORY_MAP";
    gSnapshotUncoveredAddress = 0;
    status = WinOSAltValidateFramebufferMemoryMapWithGcdEx(
        MemoryMap, MemoryMapSize, DescriptorSize,
        &gFramebufferSnapshot, &gFramebufferGcdSnapshot,
        framebuffer_forbidden,
        sizeof(framebuffer_forbidden) / sizeof(framebuffer_forbidden[0]),
        &gSnapshotUncoveredAddress);
    if (EFI_ERROR(status)) {
        gSnapshotFailureStatus = status;
        return status;
    }

    verify_request.BuildRequest = &gPageTableBuildRequest;
    verify_request.BuildResult = &gPageTableBuildResult;
    verify_request.ForbiddenRanges = gPageTableForbiddenRanges;
    verify_request.ForbiddenRangeCount = 4;
    verify_request.OwnershipBitmap = gPageTableOwnershipBitmap;
    verify_request.OwnershipBitmapSize = sizeof(gPageTableOwnershipBitmap);
    gSnapshotFailureStage = "PAGE_TABLE_HIERARCHY";
    if (WinOSAltVerifyPageTableHierarchy(&verify_request) !=
        WINOS_ALT_X64_VERIFY_OK) {
        gSnapshotFailureStatus = EFI_COMPROMISED_DATA;
        return EFI_COMPROMISED_DATA;
    }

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

        gSnapshotFailureStage = "V3_HANDOFF_POPULATION";
        gSnapshotDescriptorCount = MemoryMapSize / DescriptorSize;
        status = WinOSAltPopulateProtocolV3Handoff(
            MemoryMap, MemoryMapSize, DescriptorSize, DescriptorVersion,
            &gBootstrapArena, &gPageTableRoot, &gTransitionStack,
            &gHandoffResources, &gFramebufferSnapshot, regions,
            gHandoffResources.MemoryMapDescriptorCapacity,
            boot_info, architecture_state, &region_count);
        if (EFI_ERROR(status)) {
            gSnapshotFailureStatus = status;
            return status;
        }
        if (region_count == 0) {
            gSnapshotFailureStage = "V3_HANDOFF_EMPTY_REGION_MAP";
            gSnapshotFailureStatus = EFI_COMPROMISED_DATA;
            return EFI_COMPROMISED_DATA;
        }
        gSnapshotFailureStage = "V3_HANDOFF_CONSISTENCY";
        status = WinOSAltValidatePopulatedProtocolV3Handoff(
            MemoryMap, MemoryMapSize, DescriptorSize, DescriptorVersion,
            &gBootstrapArena, &gPageTableRoot, &gTransitionStack,
            &gHandoffResources, &gFramebufferSnapshot, regions,
            region_count, boot_info, architecture_state);
        if (EFI_ERROR(status)) {
            gSnapshotFailureStatus = status;
            return status;
        }

        gSnapshotFailureStage = "HANDOFF_MAPPING_INVENTORY";
        if (!WinOSAltValidateHandoffMappingInventory(load)) {
            gSnapshotFailureStatus = EFI_COMPROMISED_DATA;
            return EFI_COMPROMISED_DATA;
        }

        gSnapshotFailureStage = "NONE";
        gSnapshotFailureStatus = EFI_SUCCESS;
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

    status = WinOSAltCaptureFramebufferGcdSnapshot(load->BootServices);
    if (EFI_ERROR(status)) {
        gFailureStage = L"framebuffer GCD MMIO snapshot";
        return status;
    }

    gFailureStage = L"producer loaded-image protocol";
    status = load->BootServices->HandleProtocol(
        load->ImageHandle,
        &gWinOSAltLoadedImageProtocolGuid,
        (VOID**)&producer_image);
    if (EFI_ERROR(status))
        return status;
    if (producer_image == NULL || producer_image->ImageBase == NULL ||
        producer_image->ImageSize == 0 ||
        producer_image->ImageSize > (UINT64)(~(UINTN)0))
        return EFI_COMPROMISED_DATA;
    load->ProducerImageBase = (EFI_PHYSICAL_ADDRESS)(UINTN)producer_image->ImageBase;
    load->ProducerImagePages = (UINTN)(producer_image->ImageSize / WINOS_ALT_X64_PAGE_SIZE);
    if ((producer_image->ImageSize % WINOS_ALT_X64_PAGE_SIZE) != 0)
        ++load->ProducerImagePages;
    if (load->ProducerImagePages == 0 ||
        load->ProducerImagePages > (UINTN)(~(UINTN)0) / (UINTN)WINOS_ALT_X64_PAGE_SIZE)
        return EFI_COMPROMISED_DATA;

    {
        gFailureStage = L"producer PE inspection";
        WINOS_ALT_PE_RESULT producer_result = WINOS_ALT_PE_OK;
        producer_result = WinOSAltPeInspectLoadedImage(
            (const UINT8*)producer_image->ImageBase,
            (size_t)producer_image->ImageSize,
            &load->ProducerInspectionPlan);
        if (producer_result != WINOS_ALT_PE_OK) {
            switch (producer_result) {
            case WINOS_ALT_PE_INVALID_ARGUMENT:
                gFailureStage = L"producer PE: invalid argument";
                break;
            case WINOS_ALT_PE_TRUNCATED_DOS_HEADER:
                gFailureStage = L"producer PE: truncated DOS header";
                break;
            case WINOS_ALT_PE_BAD_DOS_SIGNATURE:
                gFailureStage = L"producer PE: bad DOS signature";
                break;
            case WINOS_ALT_PE_INVALID_NT_OFFSET:
                gFailureStage = L"producer PE: invalid NT offset";
                break;
            case WINOS_ALT_PE_TRUNCATED_NT_HEADERS:
                gFailureStage = L"producer PE: truncated NT headers";
                break;
            case WINOS_ALT_PE_BAD_NT_SIGNATURE:
                gFailureStage = L"producer PE: bad NT signature";
                break;
            case WINOS_ALT_PE_UNSUPPORTED_MACHINE:
                gFailureStage = L"producer PE: unsupported machine";
                break;
            case WINOS_ALT_PE_INVALID_OPTIONAL_HEADER: {
                const UINT8* image_bytes = (const UINT8*)producer_image->ImageBase;
                const UINT32 nt_offset = WinOSAltReadU32(image_bytes + 0x3CU);
                const UINT8* file_header = image_bytes + nt_offset + 4U;
                const UINT16 section_count = WinOSAltReadU16(file_header + 2U);
                const UINT16 optional_size = WinOSAltReadU16(file_header + 16U);
                const UINT16 characteristics = WinOSAltReadU16(file_header + 18U);
                const UINT8* optional = file_header + 20U;
                if (section_count == 0 || section_count > WINOS_ALT_PE_MAX_SECTIONS)
                    gFailureStage = L"producer PE: invalid section count";
                else if ((characteristics & 0x0002U) == 0)
                    gFailureStage = L"producer PE: executable flag absent";
                else if ((characteristics & 0x2000U) != 0)
                    gFailureStage = L"producer PE: image marked DLL";
                else if (optional_size < 240U)
                    gFailureStage = L"producer PE: optional header too small";
                else if (WinOSAltReadU16(optional) != 0x020BU)
                    gFailureStage = L"producer PE: optional header is not PE32+";
                else
                    gFailureStage = L"producer PE: unclassified optional-header rejection";
                break;
            }
            case WINOS_ALT_PE_INVALID_IMAGE_LAYOUT: {
                const UINT8* image_bytes = (const UINT8*)producer_image->ImageBase;
                const UINT32 nt_offset = WinOSAltReadU32(image_bytes + 0x3CU);
                const UINT8* optional = image_bytes + nt_offset + 4U + 20U;
                const UINT32 entry_rva = WinOSAltReadU32(optional + 16U);
                const UINT64 preferred_base =
                    (UINT64)WinOSAltReadU32(optional + 24U) |
                    ((UINT64)WinOSAltReadU32(optional + 28U) << 32);
                const UINT32 section_alignment = WinOSAltReadU32(optional + 32U);
                const UINT32 file_alignment = WinOSAltReadU32(optional + 36U);
                const UINT32 size_of_image = WinOSAltReadU32(optional + 56U);
                const UINT32 size_of_headers = WinOSAltReadU32(optional + 60U);
                if (!WinOSAltIsPowerOfTwo(section_alignment))
                    gFailureStage = L"producer PE: section alignment not power of two";
                else if (!WinOSAltIsPowerOfTwo(file_alignment))
                    gFailureStage = L"producer PE: file alignment not power of two";
                else if (section_alignment < 4096U)
                    gFailureStage = L"producer PE: section alignment below page size";
                else if (file_alignment < 0x200U || file_alignment > 0x10000U)
                    gFailureStage = L"producer PE: file alignment out of range";
                else if (file_alignment > section_alignment)
                    gFailureStage = L"producer PE: file alignment exceeds section alignment";
                else if ((section_alignment & 4095U) != 0)
                    gFailureStage = L"producer PE: section alignment not page multiple";
                else if (size_of_image == 0 || size_of_headers == 0 ||
                         size_of_headers > size_of_image)
                    gFailureStage = L"producer PE: invalid image/header sizes";
                else if ((UINT64)size_of_image > producer_image->ImageSize)
                    gFailureStage = L"producer PE: SizeOfImage exceeds loaded extent";
                else if ((size_of_image & (section_alignment - 1U)) != 0)                    gFailureStage = L"producer PE: SizeOfImage misaligned";
                else if ((size_of_headers & (file_alignment - 1U)) != 0)
                    gFailureStage = L"producer PE: SizeOfHeaders misaligned";
                else if (entry_rva == 0 || entry_rva >= size_of_image)
                    gFailureStage = L"producer PE: entry RVA outside image";
                else if ((preferred_base & 0xFFFFULL) != 0) {
                    Print(L"WinOS-AltEFI: producer preferred ImageBase = 0x%016lx\\r\\n",
                        preferred_base);
                    gFailureStage = L"producer PE: preferred base not 64K aligned";
                }
                else if (preferred_base >= 0x0000800000000000ULL)
                    gFailureStage = L"producer PE: preferred base noncanonical";
                else if ((UINT64)size_of_image >
                         0x0000800000000000ULL - preferred_base)
                    gFailureStage = L"producer PE: preferred image crosses canonical limit";
                else
                    gFailureStage = L"producer PE: unclassified image-layout rejection";
                break;
            }
            case WINOS_ALT_PE_INVALID_SECTION_TABLE:
                gFailureStage = L"producer PE: invalid section table";
                break;
            case WINOS_ALT_PE_INVALID_SECTION:
                gFailureStage = L"producer PE: invalid section";
                break;
            case WINOS_ALT_PE_INVALID_ENTRY_POINT:
                gFailureStage = L"producer PE: invalid entry point";
                break;
            default:
                gFailureStage = L"producer PE: unknown inspection result";
                break;
            }
            return EFI_COMPROMISED_DATA;
        }
        if (load->ProducerInspectionPlan.SizeOfImage > producer_image->ImageSize) {
            gFailureStage = L"producer PE: image exceeds firmware extent";
            return EFI_COMPROMISED_DATA;
        }

        gFailureStage = L"producer mapping-range construction";
        producer_result = WinOSAltPeBuildMappingRanges(
            &load->ProducerInspectionPlan,
            (UINT64)(UINTN)producer_image->ImageBase,
            (UINT64)(UINTN)producer_image->ImageBase,
            load->ProducerMappingRanges,
            WINOS_ALT_X64_MAX_MAPPING_RANGES,
            &producer_mapping_count);
        if (producer_result != WINOS_ALT_PE_OK ||
            producer_mapping_count == 0 ||
            producer_mapping_count > WINOS_ALT_X64_MAX_MAPPING_RANGES)
            return EFI_COMPROMISED_DATA;

        load->ProducerMappingRangeCount = (UINTN)producer_mapping_count;
    }

    gFailureStage = L"kernel file discovery/read";
    status = WinOSAltReadKernelFile(
        load->BootServices,
        load->ImageHandle,
        &load->FileBytes,
        &load->FileSize);
    if (EFI_ERROR(status))
        return status;

    gFailureStage = L"kernel PE load";
    status = WinOSAltPeLoadImage(
        load->BootServices,
        load->FileBytes,
        load->FileSize,
        load->PhysicalAddressBits,
        &load->LoadedImage);

    /* Independently inspect the source again before deriving PE mappings. */
    if (!EFI_ERROR(status)) {
        size_t mapping_count = 0;
        gFailureStage = L"kernel PE inspection";
        WINOS_ALT_PE_RESULT pe_result = WinOSAltPeInspectFile(
            load->FileBytes, load->FileSize, &load->InspectionPlan);

        if (pe_result != WINOS_ALT_PE_OK ||
            load->LoadedImage.AllocationPages == 0 ||
            load->LoadedImage.AllocationBase == 0 ||
            load->LoadedImage.ImageSize != load->InspectionPlan.SizeOfImage ||
            load->LoadedImage.PreferredImageBase != load->InspectionPlan.PreferredImageBase ||
            load->InspectionPlan.EntryPointRva >= load->InspectionPlan.SizeOfImage ||
            load->LoadedImage.AllocationBase >
                (~(EFI_PHYSICAL_ADDRESS)0 - load->InspectionPlan.EntryPointRva) ||
            load->LoadedImage.EntryPoint !=
                load->LoadedImage.AllocationBase + load->InspectionPlan.EntryPointRva ||
            load->LoadedImage.AllocationPages >
                (~(UINTN)0 / (UINTN)WINOS_ALT_X64_PAGE_SIZE) ||
            load->LoadedImage.AllocationSize !=
                (UINT64)load->LoadedImage.AllocationPages * WINOS_ALT_X64_PAGE_SIZE ||
            load->InspectionPlan.SizeOfImage > load->LoadedImage.AllocationSize) {
            status = EFI_COMPROMISED_DATA;
        } else {
            gFailureStage = L"kernel mapping-range construction";
            pe_result = WinOSAltPeBuildMappingRanges(
                &load->InspectionPlan,
                (UINT64)load->LoadedImage.AllocationBase,
                (UINT64)load->LoadedImage.AllocationBase,
                load->MappingRanges,
                WINOS_ALT_X64_MAX_MAPPING_RANGES,
                &mapping_count);

            /*
             * Retain the producer's own loaded code/data as well as the
             * kernel image. The new CR3 must not strand this continuation
             * before it transfers control to the kernel entry point.
             */
            gFailureStage = L"combined mapping-range capacity";
            if (pe_result != WINOS_ALT_PE_OK || mapping_count == 0 ||
                load->ProducerMappingRangeCount == 0 ||
                load->ProducerMappingRangeCount >
                    WINOS_ALT_X64_MAX_MAPPING_RANGES - mapping_count) {
                status = EFI_COMPROMISED_DATA;
            } else {
                UINTN producer_index;
                for (producer_index = 0;
                     producer_index < load->ProducerMappingRangeCount;
                     ++producer_index) {
                    load->MappingRanges[mapping_count++] =
                        load->ProducerMappingRanges[producer_index];
                }
            }

            /*
             * The producer must remain executable on its owned transition
             * stack after any future CR3 switch. Add the complete usable
             * stack as identity-mapped RW/NX; guard pages remain absent.
             */
            gFailureStage = L"transition-stack mapping range";
            if (EFI_ERROR(status) || mapping_count >= WINOS_ALT_X64_MAX_MAPPING_RANGES ||
                gTransitionStack.UsablePhysicalBase == 0 ||
                (gTransitionStack.UsablePhysicalBase &
                    (WINOS_ALT_X64_PAGE_SIZE - 1ULL)) != 0 ||
                (gTransitionStack.UsableSize &
                    (WINOS_ALT_X64_PAGE_SIZE - 1ULL)) != 0 ||
                gTransitionStack.UsableSize == 0) {
                status = EFI_COMPROMISED_DATA;
            } else {
                load->MappingRanges[mapping_count].VirtualBase =
                    (UINT64)gTransitionStack.UsablePhysicalBase;
                load->MappingRanges[mapping_count].PhysicalBase =
                    (UINT64)gTransitionStack.UsablePhysicalBase;
                load->MappingRanges[mapping_count].Length =
                    gTransitionStack.UsableSize;
                load->MappingRanges[mapping_count].LeafFlags =
                    WINOS_ALT_X64_PTE_PRESENT |
                    WINOS_ALT_X64_PTE_WRITABLE |
                    WINOS_ALT_X64_PTE_NX;
                ++mapping_count;

                gFailureStage = L"combined x64 mapping-plan analysis";
                if (WinOSAltX64AnalyzeMappingPlan(
                        load->MappingRanges, mapping_count,
                        gCpuState.PhysicalAddressLimitExclusive,
                        WINOS_ALT_X64_RECURSIVE_INDEX,
                        &load->TableBudget) != WINOS_ALT_X64_PLAN_OK) {
                    status = EFI_COMPROMISED_DATA;
                } else {
                    load->MappingRangeCount = (UINTN)mapping_count;
                }
            }
        }
    }

    if (!EFI_ERROR(status)) {
        gFailureStage = L"initial EFI memory-map sizing";
        status = WinOSAltAcquireInitialMemoryMap(load);
    }
    if (!EFI_ERROR(status)) {
        gFailureStage = L"protocol-v3 handoff resource allocation";
        status = WinOSAltAllocateProtocolHandoffResources(load);
    }
    if (!EFI_ERROR(status)) {
        gFailureStage = L"protocol-v3 handoff resource mapping inventory";
        status = WinOSAltAppendHandoffMappings(load);
    }
    if (!EFI_ERROR(status)) {
        gFailureStage = L"framebuffer cache-disabled identity mapping";
        status = WinOSAltAppendFramebufferMapping(load);
    }
    if (!EFI_ERROR(status) &&
        WinOSAltX64AnalyzeMappingPlan(
            load->MappingRanges, load->MappingRangeCount,
            gCpuState.PhysicalAddressLimitExclusive,
            WINOS_ALT_X64_RECURSIVE_INDEX,
            &load->TableBudget) != WINOS_ALT_X64_PLAN_OK)
        status = EFI_COMPROMISED_DATA;
    if (!EFI_ERROR(status)) {
        gFailureStage = L"bootstrap arena allocation/bitmap coverage";
        status = WinOSAltAllocateAndVerifyBootstrapArena(load);
    }
    if (!EFI_ERROR(status)) {
        gFailureStage = L"bootstrap arena identity mapping inventory";
        status = WinOSAltAppendBootstrapArenaMapping(load);
    }
    if (!EFI_ERROR(status) &&
        WinOSAltX64AnalyzeMappingPlan(
            load->MappingRanges, load->MappingRangeCount,
            gCpuState.PhysicalAddressLimitExclusive,
            WINOS_ALT_X64_RECURSIVE_INDEX,
            &load->TableBudget) != WINOS_ALT_X64_PLAN_OK)
        status = EFI_COMPROMISED_DATA;
    if (!EFI_ERROR(status)) {
        gFailureStage = L"external table store/page-table build";
        status = WinOSAltBuildAndVerifyPageTables(load);
    }

    /*
     * The loaded PE allocation remains owned for the later mapping/handoff
     * stages. The temporary source-file buffer is no longer needed.
     */
    {
        EFI_STATUS release_status = WinOSAltReleaseKernelFile(
            load->BootServices, &load->FileBytes, &load->FileSize);
        if (!EFI_ERROR(status) && EFI_ERROR(release_status))
            status = release_status;
    }

    if (!EFI_ERROR(status)) {
        gFailureStage = L"final memory map and owned-range proof";
        status = WinOSAltFinalizeHandoffPreparation(load);
    }

    if (!EFI_ERROR(status)) {
        WINOS_ALT_EBS_FIRMWARE_OPERATIONS operations;
        WINOS_ALT_EBS_ORCHESTRATION_RESULT result;

        /*
         * Measure while still on the owned stack and before the irreversible
         * latch. Once any EBS attempt occurs, this continuation never returns.
         */
        gTransitionStackHighWaterBytes =
            WinOSAltMeasureTransitionStackHighWater(&gTransitionStack);
        if (gTransitionStackHighWaterBytes >
            WINOS_ALT_STACK_MAX_MEASURED_USE)
            return EFI_OUT_OF_RESOURCES;

#if defined(WINOS_ALT_TEST_FORCE_EBS_STALE_KEY)
        gEbsRetryTestBootServices = load->BootServices;
        gEbsRetryTestKeyInjected = FALSE;
        gEbsRetryTestFirmwareRejected = FALSE;
        operations.GetMemoryMap = WinOSAltEbsRetryTestGetMemoryMap;
        operations.ExitBootServices = WinOSAltEbsRetryTestExitBootServices;
#else
        operations.GetMemoryMap = load->BootServices->GetMemoryMap;
        operations.ExitBootServices = load->BootServices->ExitBootServices;
#endif
        operations.ValidateSnapshot = WinOSAltValidateEbsSnapshot;
        operations.ValidationContext = load;

        gFailureStage = L"ExitBootServices orchestration";
        status = WinOSAltRunEbsOrchestration(
            load->ImageHandle,
            &operations,
            &load->InitialMapBuffer,            &gBootstrapArena,
            &gExternalTableAllocation,
            4,
            &result);

        if (EFI_ERROR(status) && !result.State.Attempted) {
            WinOSAltWriteDebugCon("WINOS_ALT_EBS_ORCHESTRATION_FAILURE");
            WinOSAltWriteDebugCon(result.FailureStage);
            WinOSAltWriteDebugHex("STATUS=0x", (UINT64)result.FailureStatus);
            WinOSAltWriteDebugHex("MAP_SNAPSHOTS=0x", (UINT64)result.MapSnapshots);
            WinOSAltWriteDebugHex("EXIT_ATTEMPTS=0x", (UINT64)result.ExitAttempts);
            WinOSAltWriteDebugHex("DESCRIPTOR_SIZE=0x", (UINT64)result.DescriptorSize);
            WinOSAltWriteDebugHex("DESCRIPTOR_VERSION=0x", (UINT64)result.DescriptorVersion);
            WinOSAltWriteDebugCon(gSnapshotFailureStage);
            WinOSAltWriteDebugHex("SNAPSHOT_STATUS=0x", (UINT64)gSnapshotFailureStatus);
            WinOSAltWriteDebugHex("SNAPSHOT_DESCRIPTORS=0x", (UINT64)gSnapshotDescriptorCount);
            WinOSAltWriteDebugHex("SNAPSHOT_CAPACITY=0x", (UINT64)gSnapshotDescriptorCapacity);
            WinOSAltWriteDebugHex("FB_BASE=0x", (UINT64)gFramebufferSnapshot.PhysicalBase);
            WinOSAltWriteDebugHex("FB_LENGTH=0x", (UINT64)gFramebufferSnapshot.MappingSize);
            WinOSAltWriteDebugHex("FB_UNCOVERED_ADDRESS=0x", gSnapshotUncoveredAddress);
            WinOSAltDumpFramebufferMapDescriptors();
        }

        /*
         * After the first EBS attempt, neither success nor failure may return
         * to UefiMain: its firmware stack and cleanup/console path are no
         * longer part of the permitted execution environment.
         */
        if (result.State.Attempted) {
            if (status == EFI_SUCCESS &&
                result.State.Outcome == WinOSAltEbsOutcomeExited) {
#if defined(WINOS_ALT_TEST_FORCE_EBS_STALE_KEY)
                if (gEbsRetryTestKeyInjected &&
                    gEbsRetryTestFirmwareRejected &&
                    result.ExitAttempts == 2 &&
                    result.MapSnapshots == 2) {
                    WinOSAltWriteDebugCon(
                        "WINOS_ALT_TEST_EBS_STALE_KEY: REAL_FIRMWARE_REJECTED");
                    WinOSAltWriteDebugCon(
                        "WINOS_ALT_TEST_EBS_STALE_KEY: FRESH_KEY_RETRY_SUCCEEDED");
                } else {
                    WinOSAltWriteDebugCon(
                        "WINOS_ALT_TEST_EBS_STALE_KEY: VALIDATION_FAILED");
                }
#endif
                WinOSAltWriteDebugCon(
                    "WINOS_ALT_GOP_SNAPSHOT: READY");
                WinOSAltWriteDebugCon(
                    "WINOS_ALT_V3_HANDOFF_POPULATED: PROTOCOL_V3_READY");
                WinOSAltWriteDebugCon(
                    "WINOS_ALT_EBS_SUCCESS: BOOT_SERVICES_EXITED");
                WinOSAltWriteDebugHex(
                    "WINOS_ALT_KERNEL_ENTRY=0x",
                    load->LoadedImage.EntryPoint);
                WinOSAltWriteDebugHex(
                    "WINOS_ALT_KERNEL_LOAD_BASE=0x",
                    (UINT64)load->LoadedImage.AllocationBase);
                WinOSAltWriteDebugHex(
                    "WINOS_ALT_KERNEL_PREFERRED_BASE=0x",
                    load->LoadedImage.PreferredImageBase);
                if ((UINT64)load->LoadedImage.AllocationBase ==
                    load->LoadedImage.PreferredImageBase) {
                    WinOSAltWriteDebugCon(
                        "WINOS_ALT_KERNEL_RELOCATION=NOT_REQUIRED");
                    WinOSAltWriteDebugHex(
                        "WINOS_ALT_KERNEL_RELOCATION_DELTA=0x", 0);
                } else if ((UINT64)load->LoadedImage.AllocationBase >
                    load->LoadedImage.PreferredImageBase) {
                    WinOSAltWriteDebugCon(
                        "WINOS_ALT_KERNEL_RELOCATION=APPLIED_POSITIVE");
                    WinOSAltWriteDebugHex(
                        "WINOS_ALT_KERNEL_RELOCATION_DELTA=0x",
                        (UINT64)load->LoadedImage.AllocationBase -
                            load->LoadedImage.PreferredImageBase);
                } else {
                    WinOSAltWriteDebugCon(
                        "WINOS_ALT_KERNEL_RELOCATION=APPLIED_NEGATIVE");
                    WinOSAltWriteDebugHex(
                        "WINOS_ALT_KERNEL_RELOCATION_DELTA=0x",
                        load->LoadedImage.PreferredImageBase -
                            (UINT64)load->LoadedImage.AllocationBase);
                }
                WinOSAltWriteDebugHex(
                    "WINOS_ALT_KERNEL_BOOT_INFO=0x",
                    (UINT64)gHandoffResources.BootInfo.PhysicalBase);
                WinOSAltWriteDebugHex(
                    "WINOS_ALT_KERNEL_ROOT=0x",
                    (UINT64)gPageTableRoot.RootPhysicalAddress);
                WinOSAltWriteDebugHex(
                    "WINOS_ALT_KERNEL_STACK_TOP=0x",
                    (UINT64)gHandoffResources.KernelStack.PhysicalBase +
                        ((WINOS_ALT_HANDOFF_KERNEL_STACK_TOTAL_PAGES - 1ULL) *
                            WINOS_ALT_X64_PAGE_SIZE));
                WinOSAltWriteDebugHex(
                    "WINOS_ALT_KERNEL_RECURSIVE_INDEX=0x",
                    (UINT64)WINOS_ALT_X64_RECURSIVE_INDEX);
                WinOSAltWriteDebugCon(
                    "WINOS_ALT_KERNEL_TRANSFER: BEGIN");

                /*
                 * KernelMain is the loaded PE's configured entry point.
                 * EFIAPI uses the Microsoft x64 ABI: RCX=boot info,
                 * RDX=producer PML4 root, R8=dedicated stack top,
                 * R9=recursive slot. Keep executing on the mapped producer
                 * transition stack; KernelStartV2 owns the CR3 transition
                 * and switches to the dedicated kernel stack only after
                 * validating the complete incoming handoff.
                 */
                ((WINOS_ALT_KERNEL_ENTRY)(UINTN)
                    load->LoadedImage.EntryPoint)(
                    (VOID*)(UINTN)gHandoffResources.BootInfo.PhysicalBase,
                    (UINT64)gPageTableRoot.RootPhysicalAddress,
                    (UINT64)gHandoffResources.KernelStack.PhysicalBase +
                        ((WINOS_ALT_HANDOFF_KERNEL_STACK_TOTAL_PAGES - 1ULL) *
                            WINOS_ALT_X64_PAGE_SIZE),
                    (UINT64)WINOS_ALT_X64_RECURSIVE_INDEX);

                /* KernelMain/KernelStartV2 is specified as non-returning. */
                WinOSAltWriteDebugCon(
                    "WINOS_ALT_KERNEL_RETURNED_UNEXPECTEDLY");
            } else {
                WinOSAltWriteDebugCon(
                    "WINOS_ALT_EBS_TERMINAL_FAILURE");
            }
            CpuDeadLoop();
        }
    }

    return status;
}

/*
 * EBS integration boundary:
 * the preparation snapshot above is provisional. The orchestration loop
 * reacquires a fresh map key, revalidates every retained range and the page
 * table hierarchy against each exact snapshot, and retries stale keys using
 * the same frozen buffer. Once an EBS attempt occurs, this continuation
 * cannot return to the firmware-stack cleanup path.
 */
EFI_STATUS EFIAPI UefiMain(
    IN EFI_HANDLE ImageHandle,
    IN EFI_SYSTEM_TABLE* SystemTable)
{
    EFI_STATUS status;
    WINOS_ALT_CPU_STATUS cpu_status;

    if (SystemTable == NULL || SystemTable->BootServices == NULL ||
        ImageHandle == NULL)
        return EFI_INVALID_PARAMETER;

    cpu_status = WinOSAltCpuReadAndValidate(&gCpuState);
    if (cpu_status != WINOS_ALT_CPU_OK)
        return EFI_UNSUPPORTED;

    gKernelLoad.BootServices = SystemTable->BootServices;
    gKernelLoad.ImageHandle = ImageHandle;
    gKernelLoad.PhysicalAddressBits = gCpuState.PhysicalAddressBits;
    gKernelLoad.FileBytes = NULL;
    gKernelLoad.FileSize = 0;
    gKernelLoad.MappingRangeCount = 0;
    gFailureStage = L"initialization";
    gKernelLoad.ProducerMappingRangeCount = 0;
    gKernelLoad.ProducerImageBase = 0;
    gKernelLoad.ProducerImagePages = 0;
    WinOSAltMapBufferAllocationInitialize(&gKernelLoad.InitialMapBuffer);
    gBootstrapArena = (WINOS_ALT_BOOTSTRAP_ARENA){ 0 };
    gExternalTableAllocation = (WINOS_ALT_EXTERNAL_TABLE_STORE_ALLOCATION){ 0 };
    gHandoffResources = (WINOS_ALT_HANDOFF_RESOURCES){ 0 };
    gKernelLoad.InitialMapSize = 0;
    gKernelLoad.InitialMapKey = 0;
    gKernelLoad.InitialDescriptorSize = 0;
    gKernelLoad.InitialDescriptorVersion = 0;

    gFailureStage = L"transition-stack allocation";
    status = WinOSAltAllocateTransitionStack(
        SystemTable->BootServices,
        gCpuState.PhysicalAddressLimitExclusive,
        &gTransitionStack);
    if (EFI_ERROR(status)) {
        if (gTransitionStack.AllocationOwned) {
            EFI_STATUS cleanup_status = WinOSAltReleaseTransitionStack(
                SystemTable->BootServices, &gTransitionStack);
            if (EFI_ERROR(cleanup_status))
                CpuDeadLoop();
        }
        return status;
    }

    if (!WinOSAltValidateTransitionStack(&gTransitionStack)) {
        status = WinOSAltReleaseTransitionStack(
            SystemTable->BootServices, &gTransitionStack);
        if (EFI_ERROR(status))
            CpuDeadLoop();
        return EFI_COMPROMISED_DATA;
    }

    /*
     * Fill the usable stack before switching. After the trampoline restores
     * the firmware RSP, scan the untouched pattern to measure the deepest
     * byte written by the continuation, including firmware calls.
     */
    WinOSAltFillTransitionStackWatermark(&gTransitionStack);

    gFailureStage = L"transition-stack continuation";
    status = WinOSAltEnterTransitionStack(
        gTransitionStack.UsableTop,
        WinOSAltStackContinuation,
        &gKernelLoad,
        &gTransitionStack.OldFirmwareStackPointer);

    gTransitionStackHighWaterBytes =
        WinOSAltMeasureTransitionStackHighWater(&gTransitionStack);
    if (gTransitionStackHighWaterBytes >
        WINOS_ALT_STACK_MAX_MEASURED_USE) {
        status = EFI_OUT_OF_RESOURCES;
        gFailureStage = L"transition-stack high-water exceeded 128 KiB";
    }

    /*
     * A failed FreePool inside the continuation leaves the exact file-buffer
     * ownership record intact. Retry cleanup only after the trampoline has
     * restored the original firmware stack.
     */
    if (gKernelLoad.FileBytes != NULL) {
        EFI_STATUS release_status = WinOSAltReleaseKernelFile(
            SystemTable->BootServices,
            &gKernelLoad.FileBytes,
            &gKernelLoad.FileSize);
        if (!EFI_ERROR(status) && EFI_ERROR(release_status))
            status = release_status;
    }

    if (EFI_ERROR(status) &&
        (gHandoffResources.BootInfo.Owned ||
         gHandoffResources.ArchitectureState.Owned ||
         gHandoffResources.MemoryMap.Owned ||
         gHandoffResources.KernelStack.Owned)) {
        EFI_STATUS cleanup_status = WinOSAltReleaseHandoffResources(
            SystemTable->BootServices, &gHandoffResources);
        if (EFI_ERROR(cleanup_status))
            CpuDeadLoop();
    }

    if (EFI_ERROR(status) && gExternalTableAllocation.AllocationPages != 0) {
        EFI_STATUS cleanup_status = WinOSAltReleaseExternalTableStore(
            SystemTable->BootServices, FALSE, &gExternalTableAllocation);
        if (EFI_ERROR(cleanup_status))
            CpuDeadLoop();
    }

    if (EFI_ERROR(status) && gBootstrapArena.AllocationPages != 0) {
        EFI_STATUS cleanup_status = WinOSAltReleaseBootstrapArena(
            SystemTable->BootServices, &gBootstrapArena);
        if (EFI_ERROR(cleanup_status))
            CpuDeadLoop();
    }
    if (EFI_ERROR(status) &&
        (gKernelLoad.InitialMapBuffer.Active.Owned ||
         gKernelLoad.InitialMapBuffer.PendingCleanupOwned)) {
        EFI_STATUS cleanup_status = WinOSAltReleaseMapBufferAllocation(
            SystemTable->BootServices, &gKernelLoad.InitialMapBuffer);
        if (EFI_ERROR(cleanup_status))
            CpuDeadLoop();
    }

    /* Firmware console I/O stays on the original firmware stack. */
    if (SystemTable->ConOut != NULL &&
        SystemTable->ConOut->OutputString != NULL) {
        if (EFI_ERROR(status)) {
            SystemTable->ConOut->OutputString(
                SystemTable->ConOut,
                L"WinOS-AltEFI: MAPPING PLAN FAILED AT: ");
            SystemTable->ConOut->OutputString(
                SystemTable->ConOut,
                (CHAR16*)gFailureStage);
            SystemTable->ConOut->OutputString(
                SystemTable->ConOut, L"\r\n");
        } else {
            SystemTable->ConOut->OutputString(
                SystemTable->ConOut,
                L"WinOS-AltEFI: FINAL HANDOFF VERIFIED; STACK HIGH-WATER WITHIN 128 KiB\r\n");
        }
    }

    return status;
}