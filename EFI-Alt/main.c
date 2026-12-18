#include <Uefi.h>
#include <Library/BaseLib.h>

#include "TransitionStack.h"

/* EDK-II application-entry glue metadata. */
extern CONST UINT32 _gUefiDriverRevision = 0;

/* EDK-II glue symbols referenced by the application entry/library set. */
CHAR8* gEfiCallerBaseName = "WinOS-AltEFI";

/* These records must outlive UefiMain's firmware-stack frame. */
static WINOS_ALT_TRANSITION_STACK gTransitionStack;

EFI_STATUS EFIAPI UefiUnload(VOID)
{
    return EFI_SUCCESS;
}

static VOID EFIAPI WinOSAltStackContinuation(VOID* Context)
{
    EFI_SYSTEM_TABLE* system_table = (EFI_SYSTEM_TABLE*)Context;
    volatile UINT8 stack_probe = 0;
    const UINT64 probe_address = (UINT64)(UINTN)&stack_probe;
    const UINT64 stack_base = gTransitionStack.UsablePhysicalBase;
    const UINT64 stack_top = gTransitionStack.UsableTop;

    if (system_table != NULL && system_table->ConOut != NULL &&
        system_table->ConOut->OutputString != NULL) {
        if (probe_address >= stack_base && probe_address < stack_top) {
            system_table->ConOut->OutputString(
                system_table->ConOut,
                L"WinOS-AltEFI: OWNED TRANSITION STACK REACHED\r\n");
        } else {
            system_table->ConOut->OutputString(
                system_table->ConOut,
                L"WinOS-AltEFI: TRANSITION STACK VALIDATION FAILED\r\n");
        }
    }

    /* The continuation is intentionally terminal in this integration step. */
    CpuDeadLoop();
    for (;;) {
        /* Defensive fallback if the platform's CpuDeadLoop ever returns. */
    }
}

/*
 * 11F-2 integration checkpoint:
 * allocate the independently owned transition stack and enter a terminal
 * placeholder continuation on it. No map finalization, EBS, or CR3 change.
 */
EFI_STATUS EFIAPI UefiMain(
    IN EFI_HANDLE ImageHandle,
    IN EFI_SYSTEM_TABLE* SystemTable)
{
    EFI_STATUS status;

    (VOID)ImageHandle;
    if (SystemTable == NULL || SystemTable->BootServices == NULL) {
        return EFI_INVALID_PARAMETER;
    }

    status = WinOSAltAllocateTransitionStack(
        SystemTable->BootServices,
        &gTransitionStack);
    if (EFI_ERROR(status)) {
        return status;
    }

    if (!WinOSAltValidateTransitionStack(&gTransitionStack)) {
        return EFI_COMPROMISED_DATA;
    }

    WinOSAltEnterTransitionStack(
        gTransitionStack.UsableTop,
        WinOSAltStackContinuation,
        SystemTable,
        &gTransitionStack.OldFirmwareStackPointer);
}
