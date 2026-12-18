#include "EbsOrchestration.h"

EFI_STATUS EFIAPI WinOSAltRunEbsOrchestration(
    EFI_HANDLE ImageHandle,
    const WINOS_ALT_EBS_FIRMWARE_OPERATIONS* Operations,
    WINOS_ALT_MAP_BUFFER_ALLOCATION* MapBuffer,
    const WINOS_ALT_BOOTSTRAP_ARENA* Arena,
    const WINOS_ALT_EXTERNAL_TABLE_STORE_ALLOCATION* ExternalStore,
    UINTN MaxExitAttempts,
    WINOS_ALT_EBS_ORCHESTRATION_RESULT* Result)
{
    EFI_STATUS status;
    UINTN attempt;

    if (Result == NULL)
        return EFI_INVALID_PARAMETER;

    Result->ExitAttempts = 0;
    Result->MapSnapshots = 0;
    WinOSAltEbsStateInitialize(&Result->State);

    if (Operations == NULL || Operations->GetMemoryMap == NULL ||
        Operations->ExitBootServices == NULL || MapBuffer == NULL ||
        Arena == NULL || ExternalStore == NULL || MaxExitAttempts == 0 ||
        !MapBuffer->Active.Owned ||
        MapBuffer->Active.ExitBootServicesAttempted ||
        MapBuffer->PendingCleanupOwned ||
        MapBuffer->Active.CapacityBytes == 0 ||
        MapBuffer->Active.DescriptorSize == 0 ||
        MapBuffer->Active.PhysicalBase > (EFI_PHYSICAL_ADDRESS)(~(UINTN)0))
        return EFI_INVALID_PARAMETER;

    for (attempt = 0; attempt < MaxExitAttempts; ++attempt) {
        UINTN map_size = MapBuffer->Active.CapacityBytes;
        UINTN map_key = 0;
        UINTN descriptor_size = 0;
        UINT32 descriptor_version = 0;
        VOID* map = (VOID*)(UINTN)MapBuffer->Active.PhysicalBase;

        if (!WinOSAltEbsCanGetMemoryMap(&Result->State)) {
            (void)WinOSAltEbsFail(&Result->State);
            return EFI_ACCESS_DENIED;
        }

        /*
         * No other firmware operation is available through Operations.
         * After the first EBS attempt this is the only permitted operation
         * before the next retry attempt.
         */
        status = Operations->GetMemoryMap(
            &map_size, map, &map_key,
            &descriptor_size, &descriptor_version);
        if (status != EFI_SUCCESS) {
            (void)WinOSAltEbsFail(&Result->State);
            return status;
        }

        ++Result->MapSnapshots;

        status = WinOSAltValidateOwnedMapBufferResult(
            MapBuffer, map_size, descriptor_size);
        if (EFI_ERROR(status) ||
            descriptor_version != EFI_MEMORY_DESCRIPTOR_VERSION) {
            (void)WinOSAltEbsFail(&Result->State);
            return EFI_ERROR(status) ? status : EFI_COMPROMISED_DATA;
        }

        status = WinOSAltValidateFinalMemoryMapReservations(
            map, map_size, descriptor_size, Arena, ExternalStore);
        if (EFI_ERROR(status)) {
            (void)WinOSAltEbsFail(&Result->State);
            return status;
        }

        if (!WinOSAltEbsRecordMemoryMap(&Result->State, map_key) ||
            !WinOSAltEbsMarkMapValidated(&Result->State, map_key)) {
            (void)WinOSAltEbsFail(&Result->State);
            return EFI_COMPROMISED_DATA;
        }

        /*
         * Freeze the map buffer exactly once, immediately before the first
         * EBS attempt. It remains frozen across every stale-key retry.
         */
        if (!Result->State.Attempted &&
            !WinOSAltMapBufferAllocationMarkExitAttempted(MapBuffer)) {
            (void)WinOSAltEbsFail(&Result->State);
            return EFI_ACCESS_DENIED;
        }

        if (!WinOSAltEbsBeginExitAttempt(&Result->State, map_key)) {
            (void)WinOSAltEbsFail(&Result->State);
            return EFI_ACCESS_DENIED;
        }

        ++Result->ExitAttempts;
        status = Operations->ExitBootServices(ImageHandle, map_key);
        if (!WinOSAltEbsCompleteExitAttempt(
                &Result->State, map_key, status)) {
            (void)WinOSAltEbsFail(&Result->State);
            return EFI_COMPROMISED_DATA;
        }

        if (status == EFI_SUCCESS)
            return EFI_SUCCESS;

        if (status != EFI_INVALID_PARAMETER)
            return status;

        /* Stale key: loop to GetMemoryMap with the exact same frozen buffer. */
    }

    (void)WinOSAltEbsFail(&Result->State);
    return EFI_INVALID_PARAMETER;
}
