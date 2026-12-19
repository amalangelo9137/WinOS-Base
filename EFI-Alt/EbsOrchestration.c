#include "EbsOrchestration.h"
#include "FinalMemoryMap.h"

#define WINOS_ALT_EBS_PAGE_SIZE 4096ULL
#define WINOS_ALT_EBS_PAGE_MASK (WINOS_ALT_EBS_PAGE_SIZE - 1ULL)
#define WINOS_ALT_EBS_LOWER_CANONICAL_LIMIT 0x0000800000000000ULL

static EFI_STATUS WinOSAltValidateMapBufferReservation(
    const VOID* MemoryMap,
    UINTN MemoryMapSize,
    UINTN DescriptorSize,
    const WINOS_ALT_MAP_BUFFER* Buffer,
    const WINOS_ALT_BOOTSTRAP_ARENA* Arena,
    const WINOS_ALT_EXTERNAL_TABLE_STORE_ALLOCATION* ExternalStore)
{
    const UINT8* bytes = (const UINT8*)MemoryMap;
    UINT64 buffer_size;
    UINT64 buffer_end;
    UINT64 arena_size;
    UINT64 arena_end;
    UINT64 store_size;
    UINT64 store_end;
    UINTN descriptor_count;
    UINTN index;
    UINTN containing_count = 0;

    if (MemoryMap == NULL || Buffer == NULL || Arena == NULL ||
        ExternalStore == NULL || !Buffer->Owned ||
        Buffer->AllocationPages == 0 ||
        Buffer->AllocationPages > (~0ULL / WINOS_ALT_EBS_PAGE_SIZE) ||
        Buffer->CapacityBytes == 0 ||
        Buffer->CapacityBytes > (UINT64)Buffer->AllocationPages *
            WINOS_ALT_EBS_PAGE_SIZE ||
        (Buffer->PhysicalBase & WINOS_ALT_EBS_PAGE_MASK) != 0 ||
        Buffer->PhysicalBase >= WINOS_ALT_EBS_LOWER_CANONICAL_LIMIT ||
        DescriptorSize < sizeof(EFI_MEMORY_DESCRIPTOR) ||
        (DescriptorSize % sizeof(UINT64)) != 0 ||
        (((UINTN)MemoryMap) & (sizeof(UINT64) - 1)) != 0 ||
        MemoryMapSize == 0 || MemoryMapSize % DescriptorSize != 0)
        return EFI_INVALID_PARAMETER;

    buffer_size = (UINT64)Buffer->AllocationPages *
        WINOS_ALT_EBS_PAGE_SIZE;
    if (buffer_size > (~0ULL - Buffer->PhysicalBase) ||
        buffer_size > WINOS_ALT_EBS_LOWER_CANONICAL_LIMIT -
            Buffer->PhysicalBase)
        return EFI_COMPROMISED_DATA;
    buffer_end = Buffer->PhysicalBase + buffer_size;

    if (Arena->AllocationPages == 0 ||
        Arena->AllocationPages > (~0ULL / WINOS_ALT_EBS_PAGE_SIZE) ||
        ExternalStore->AllocationPages == 0 ||
        ExternalStore->AllocationPages > (~0ULL / WINOS_ALT_EBS_PAGE_SIZE))
        return EFI_COMPROMISED_DATA;

    arena_size = (UINT64)Arena->AllocationPages * WINOS_ALT_EBS_PAGE_SIZE;
    store_size = (UINT64)ExternalStore->AllocationPages *
        WINOS_ALT_EBS_PAGE_SIZE;
    if (arena_size != Arena->Plan.TotalSize ||
        ExternalStore->PhysicalBase > (~0ULL - store_size) ||
        Arena->PhysicalBase > (~0ULL - arena_size))
        return EFI_COMPROMISED_DATA;
    arena_end = Arena->PhysicalBase + arena_size;
    store_end = ExternalStore->PhysicalBase + store_size;

    if ((Buffer->PhysicalBase < arena_end &&
            Arena->PhysicalBase < buffer_end) ||
        (Buffer->PhysicalBase < store_end &&
            ExternalStore->PhysicalBase < buffer_end))
        return EFI_COMPROMISED_DATA;

    descriptor_count = MemoryMapSize / DescriptorSize;
    for (index = 0; index < descriptor_count; ++index) {
        const EFI_MEMORY_DESCRIPTOR* descriptor =
            (const EFI_MEMORY_DESCRIPTOR*)(bytes + index * DescriptorSize);
        UINT64 descriptor_start = descriptor->PhysicalStart;
        UINT64 descriptor_size;
        UINT64 descriptor_end;

        if (descriptor->NumberOfPages == 0 ||
            (descriptor_start & WINOS_ALT_EBS_PAGE_MASK) != 0 ||
            descriptor->NumberOfPages >
                (~0ULL / WINOS_ALT_EBS_PAGE_SIZE))
            return EFI_COMPROMISED_DATA;

        descriptor_size = descriptor->NumberOfPages *
            WINOS_ALT_EBS_PAGE_SIZE;
        if (descriptor_size > (~0ULL - descriptor_start))
            return EFI_COMPROMISED_DATA;
        descriptor_end = descriptor_start + descriptor_size;

        if (descriptor_start < buffer_end &&
            Buffer->PhysicalBase < descriptor_end) {
            if (descriptor_start > Buffer->PhysicalBase ||
                descriptor_end < buffer_end ||
                descriptor->Type != EfiLoaderData)
                return EFI_COMPROMISED_DATA;
            ++containing_count;
            if (containing_count > 1)
                return EFI_COMPROMISED_DATA;
        }
    }

    return containing_count == 1 ? EFI_SUCCESS : EFI_NOT_FOUND;
}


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
    UINT64 map_allocation_bytes;
    UINT64 map_buffer_end;

    if (Result == NULL)
        return EFI_INVALID_PARAMETER;

    Result->ExitAttempts = 0;
    Result->MapSnapshots = 0;
    WinOSAltEbsStateInitialize(&Result->State);

    if (Operations == NULL || Operations->GetMemoryMap == NULL ||
        Operations->ExitBootServices == NULL ||
        Operations->ValidateSnapshot == NULL || MapBuffer == NULL ||
        Arena == NULL || ExternalStore == NULL || MaxExitAttempts == 0 ||
        !MapBuffer->Active.Owned ||
        MapBuffer->Active.ExitBootServicesAttempted ||
        MapBuffer->PendingCleanupOwned ||
        MapBuffer->Active.CapacityBytes == 0 ||
        MapBuffer->Active.DescriptorSize < sizeof(EFI_MEMORY_DESCRIPTOR) ||
        (MapBuffer->Active.DescriptorSize % sizeof(UINT64)) != 0 ||
        MapBuffer->Active.AllocationPages == 0 ||
        MapBuffer->Active.AllocationPages >
            (~0ULL / WINOS_ALT_EBS_PAGE_SIZE) ||
        (MapBuffer->Active.PhysicalBase & WINOS_ALT_EBS_PAGE_MASK) != 0 ||
        MapBuffer->Active.PhysicalBase >=
            WINOS_ALT_EBS_LOWER_CANONICAL_LIMIT ||
        MapBuffer->Active.PhysicalBase >
            (EFI_PHYSICAL_ADDRESS)(~(UINTN)0))
        return EFI_INVALID_PARAMETER;

    map_allocation_bytes = (UINT64)MapBuffer->Active.AllocationPages *
        WINOS_ALT_EBS_PAGE_SIZE;
    if (MapBuffer->Active.CapacityBytes > map_allocation_bytes ||
        map_allocation_bytes > WINOS_ALT_EBS_LOWER_CANONICAL_LIMIT -
            MapBuffer->Active.PhysicalBase ||
        map_allocation_bytes > (UINT64)(~(UINTN)0) -
            (UINTN)MapBuffer->Active.PhysicalBase)
        return EFI_INVALID_PARAMETER;
    map_buffer_end = MapBuffer->Active.PhysicalBase + map_allocation_bytes;
    if (map_buffer_end <= MapBuffer->Active.PhysicalBase)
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

        status = WinOSAltValidateMapBufferReservation(
            map, map_size, descriptor_size, &MapBuffer->Active,
            Arena, ExternalStore);
        if (EFI_ERROR(status)) {
            (void)WinOSAltEbsFail(&Result->State);
            return status;
        }

        
        /*
         * Validate every producer-owned range and the built hierarchy against
         * this exact snapshot. This callback must not call firmware, allocate,
         * free, or log.
         */
        status = Operations->ValidateSnapshot(
            Operations->ValidationContext,
            map, map_size, descriptor_size, descriptor_version);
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
        /*
         * Commit the monotonic state transition first. From this point the
         * caller must not return to UefiMain even if the buffer latch cannot
         * be recorded; that path is fail-closed on the owned stack.
         */
        if (!WinOSAltEbsBeginExitAttempt(&Result->State, map_key)) {
            (void)WinOSAltEbsFail(&Result->State);
            return EFI_ACCESS_DENIED;
        }

        if (!MapBuffer->Active.ExitBootServicesAttempted &&
            !WinOSAltMapBufferAllocationMarkExitAttempted(MapBuffer))
            return EFI_ACCESS_DENIED;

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
