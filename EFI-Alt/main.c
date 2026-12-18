#include <Uefi.h>
#include <Library/BaseLib.h>

#include "CpuState.h"
#include "TransitionStack.h"

/* EDK-II application-entry glue metadata. */
extern CONST UINT32 _gUefiDriverRevision = 0;

/* EDK-II glue symbols referenced by the application entry/library set. */
CHAR8* gEfiCallerBaseName = "WinOS-AltEFI";

/* These records must outlive UefiMain's firmware-stack frame. */
static WINOS_ALT_CPU_STATE gCpuState;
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
 * 11F-2 address-safety checkpoint:
 * validate the current CPU paging/address policy, allocate the complete
 * transition-stack extent below both the physical and lower-canonical limits,
 * then enter the terminal placeholder continuation.
 */
EFI_STATUS EFIAPI UefiMain(
    IN EFI_HANDLE ImageHandle,
    IN EFI_SYSTEM_TABLE* SystemTable)
{
    EFI_STATUS status;
    WINOS_ALT_CPU_STATUS cpu_status;

    (VOID)ImageHandle;
    if (SystemTable == NULL || SystemTable->BootServices == NULL) {
        return EFI_INVALID_PARAMETER;
    }

    cpu_status = WinOSAltCpuReadAndValidate(&gCpuState);
    if (cpu_status != WINOS_ALT_CPU_OK) {
        return EFI_UNSUPPORTED;
    }

    status = WinOSAltAllocateTransitionStack(
        SystemTable->BootServices,
        gCpuState.PhysicalAddressLimitExclusive,
        &gTransitionStack);
    if (EFI_ERROR(status)) {
        if (gTransitionStack.AllocationOwned) {
            EFI_STATUS cleanup_status = WinOSAltReleaseTransitionStack(
                SystemTable->BootServices, &gTransitionStack);
            if (EFI_ERROR(cleanup_status)) {
                /* Do not unload the only ownership record after failed cleanup. */
                CpuDeadLoop();
            }
        }
        return status;
    }

    if (!WinOSAltValidateTransitionStack(&gTransitionStack)) {
        status = WinOSAltReleaseTransitionStack(
            SystemTable->BootServices, &gTransitionStack);
        if (EFI_ERROR(status)) {
            /* Retain the static ownership record by failing closed in place. */
            CpuDeadLoop();
        }
        return EFI_COMPROMISED_DATA;
    }

    WinOSAltEnterTransitionStack(
        gTransitionStack.UsableTop,
        WinOSAltStackContinuation,
        SystemTable,
        &gTransitionStack.OldFirmwareStackPointer);
}
