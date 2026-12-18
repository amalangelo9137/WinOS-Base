#include <Uefi.h>
#include <Library/BaseLib.h>

#include "CpuState.h"
#include "KernelFile.h"
#include "PeLoader.h"
#include "TransitionStack.h"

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
 * 11F-3B checkpoint:
 * discover KERNEL on the EFI application's own filesystem, read it into
 * owned memory, validate/load its PE32+ image, then return to the firmware
 * stack. No page tables, final memory map, ExitBootServices, or kernel entry
 * are attempted in this checkpoint.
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
                L"WinOS-AltEFI: KERNEL DISCOVERY/PE LOAD FAILED\r\n");
        } else {
            SystemTable->ConOut->OutputString(
                SystemTable->ConOut,
                L"WinOS-AltEFI: KERNEL PE LOADED; IMAGE RETAINED\r\n");
        }
    }

    return status;
}
