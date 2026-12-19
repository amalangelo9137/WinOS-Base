#ifndef WINOS_ALT_EBS_ORCHESTRATION_H
#define WINOS_ALT_EBS_ORCHESTRATION_H

#include <Uefi.h>

#include "BootstrapArenaUefi.h"
#include "EbsAttemptState.h"
#include "ExternalTableStoreUefi.h"
#include "MapBufferUefi.h"

typedef EFI_STATUS (EFIAPI *WINOS_ALT_GET_MEMORY_MAP_OPERATION)(
    UINTN* MemoryMapSize,
    EFI_MEMORY_DESCRIPTOR* MemoryMap,
    UINTN* MapKey,
    UINTN* DescriptorSize,
    UINT32* DescriptorVersion);

typedef EFI_STATUS (EFIAPI *WINOS_ALT_EXIT_BOOT_SERVICES_OPERATION)(
    EFI_HANDLE ImageHandle,
    UINTN MapKey);

/* Pure producer-side validation; must not call firmware or allocate. */
typedef EFI_STATUS (EFIAPI *WINOS_ALT_EBS_VALIDATE_SNAPSHOT_OPERATION)(
    VOID* Context,
    const VOID* MemoryMap,
    UINTN MemoryMapSize,
    UINTN DescriptorSize,
    UINT32 DescriptorVersion);

/*
 * Deliberately exposes only the two firmware operations permitted by the
 * orchestration loop. Allocation, logging, console, and other Boot Services
 * are not reachable through this interface.
 */
typedef struct {
    WINOS_ALT_GET_MEMORY_MAP_OPERATION GetMemoryMap;
    WINOS_ALT_EXIT_BOOT_SERVICES_OPERATION ExitBootServices;
    WINOS_ALT_EBS_VALIDATE_SNAPSHOT_OPERATION ValidateSnapshot;
    VOID* ValidationContext;
} WINOS_ALT_EBS_FIRMWARE_OPERATIONS;

typedef struct {
    UINTN ExitAttempts;
    UINTN MapSnapshots;
    UINTN DescriptorSize;
    UINT32 DescriptorVersion;
    EFI_STATUS FailureStatus;
    const CHAR8* FailureStage;
    WINOS_ALT_EBS_ATTEMPT_STATE State;
} WINOS_ALT_EBS_ORCHESTRATION_RESULT;

/*
 * Runs a bounded GetMemoryMap -> exact-snapshot reservation proof ->
 * ExitBootServices sequence. The map buffer and both reservations must
 * already be allocated and owned. A stale-key retry reuses the same buffer.
 *
 * MaxExitAttempts includes the first attempt and must be nonzero.
 */
EFI_STATUS EFIAPI WinOSAltRunEbsOrchestration(
    EFI_HANDLE ImageHandle,
    const WINOS_ALT_EBS_FIRMWARE_OPERATIONS* Operations,
    WINOS_ALT_MAP_BUFFER_ALLOCATION* MapBuffer,
    const WINOS_ALT_BOOTSTRAP_ARENA* Arena,
    const WINOS_ALT_EXTERNAL_TABLE_STORE_ALLOCATION* ExternalStore,
    UINTN MaxExitAttempts,
    WINOS_ALT_EBS_ORCHESTRATION_RESULT* Result);

#endif
