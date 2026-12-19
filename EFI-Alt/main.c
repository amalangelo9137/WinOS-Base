#include <Uefi.h>
#include <Library/BaseLib.h>

#include "CpuState.h"
#include "KernelFile.h"
#include "PeLoader.h"
#include "TransitionStack.h"
#include "X64PageTables.h"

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
    WINOS_ALT_X64_MAPPING_RANGE MappingRanges[WINOS_ALT_X64_MAX_MAPPING_RANGES];
    UINTN MappingRangeCount;
    WINOS_ALT_X64_TABLE_BUDGET TableBudget;
} WINOS_ALT_KERNEL_LOAD_CONTEXT;

/* These records must outlive UefiMain's firmware-stack frame. */
static WINOS_ALT_CPU_STATE gCpuState;
static WINOS_ALT_TRANSITION_STACK gTransitionStack;
static WINOS_ALT_KERNEL_LOAD_CONTEXT gKernelLoad;

EFI_STATUS EFIAPI UefiUnload(VOID)
{
    return EFI_SUCCESS;
}

static EFI_STATUS EFIAPI WinOSAltStackContinuation(VOID* Context)
{
    WINOS_ALT_KERNEL_LOAD_CONTEXT* load =
        (WINOS_ALT_KERNEL_LOAD_CONTEXT*)Context;
    volatile UINT8 stack_probe = 0;
    const UINT64 probe_address = (UINT64)(UINTN)&stack_probe;
    EFI_STATUS status;

    if (load == NULL || load->BootServices == NULL ||
        load->ImageHandle == NULL ||
        probe_address < gTransitionStack.UsablePhysicalBase ||
        probe_address >= gTransitionStack.UsableTop)
        return EFI_COMPROMISED_DATA;

    status = WinOSAltReadKernelFile(
        load->BootServices,
        load->ImageHandle,
        &load->FileBytes,
        &load->FileSize);
    if (EFI_ERROR(status))
        return status;

    status = WinOSAltPeLoadImage(
        load->BootServices,
        load->FileBytes,
        load->FileSize,
        load->PhysicalAddressBits,
        &load->LoadedImage);

    /* Independently inspect the source again before deriving PE mappings. */
    if (!EFI_ERROR(status)) {
        size_t mapping_count = 0;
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
            pe_result = WinOSAltPeBuildMappingRanges(
                &load->InspectionPlan,
                (UINT64)load->LoadedImage.AllocationBase,
                (UINT64)load->LoadedImage.AllocationBase,
                load->MappingRanges,
                WINOS_ALT_X64_MAX_MAPPING_RANGES,
                &mapping_count);

            /*
             * The producer must remain executable on its owned transition
             * stack after any future CR3 switch. Add the complete usable
             * stack as identity-mapped RW/NX; guard pages remain absent.
             */
            if (pe_result != WINOS_ALT_PE_OK || mapping_count == 0 ||
                mapping_count >= WINOS_ALT_X64_MAX_MAPPING_RANGES ||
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

    return status;
}

/*
 * 11F-3C checkpoint:
 * discover/load KERNEL, independently inspect its PE metadata, validate the
 * loaded allocation descriptor, derive identity-mapped PE ranges, add the guarded transition stack's usable
 * RW/NX range, and analyze the combined x64 page-table budget. No page tables
 * are written and no handoff occurs.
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

    status = WinOSAltEnterTransitionStack(
        gTransitionStack.UsableTop,
        WinOSAltStackContinuation,
        &gKernelLoad,
        &gTransitionStack.OldFirmwareStackPointer);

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

    /* Firmware console I/O stays on the original firmware stack. */
    if (SystemTable->ConOut != NULL &&
        SystemTable->ConOut->OutputString != NULL) {
        if (EFI_ERROR(status)) {
            SystemTable->ConOut->OutputString(
                SystemTable->ConOut,
                L"WinOS-AltEFI: PE/STACK MAPPING PLAN FAILED\r\n");
        } else {
            SystemTable->ConOut->OutputString(
                SystemTable->ConOut,
                L"WinOS-AltEFI: PE + TRANSITION STACK MAPPING PLAN READY\r\n");
        }
    }

    return status;
}
