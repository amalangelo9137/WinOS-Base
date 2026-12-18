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

static EFI_STATUS EFIAPI WinOSAltStackContinuation(VOID* Context)
{
    const WINOS_ALT_TRANSITION_STACK* stack =
        (const WINOS_ALT_TRANSITION_STACK*)Context;
    volatile UINT8 stack_probe = 0;
    const UINT64 probe_address = (UINT64)(UINTN)&stack_probe;
    if (stack == NULL || !stack->AllocationOwned ||
        probe_address < stack->UsablePhysicalBase ||
        probe_address >= stack->UsableTop) {
        return EFI_COMPROMISED_DATA;
    }

    /* No firmware protocol calls are permitted on the transition stack. */
    return EFI_SUCCESS;
}

/*
 * 11F-2 address-safety checkpoint:
 * validate the current CPU paging/address policy, allocate the complete
 * transition-stack extent below both the physical and lower-canonical limits,
 * then enter a bounded continuation that returns to the original firmware
 * stack before any firmware protocol is called.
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

    status = WinOSAltEnterTransitionStack(
        gTransitionStack.UsableTop,
        WinOSAltStackContinuation,
        &gTransitionStack,
        &gTransitionStack.OldFirmwareStackPointer);

    /* Firmware console I/O stays on the original firmware stack. */
    if (SystemTable->ConOut != NULL &&
        SystemTable->ConOut->OutputString != NULL) {
        if (EFI_ERROR(status)) {
            SystemTable->ConOut->OutputString(
                SystemTable->ConOut,
                L"WinOS-AltEFI: TRANSITION STACK VALIDATION FAILED\r\n");
        } else {
            SystemTable->ConOut->OutputString(
                SystemTable->ConOut,
                L"WinOS-AltEFI: OWNED TRANSITION STACK REACHED\r\n");
        }
    }

    return status;
}
