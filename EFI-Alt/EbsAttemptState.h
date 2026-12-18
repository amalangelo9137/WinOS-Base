#ifndef WINOS_ALT_EBS_ATTEMPT_STATE_H
#define WINOS_ALT_EBS_ATTEMPT_STATE_H

#include <Uefi.h>

typedef enum {
    WinOSAltEbsOutcomeReady = 0,
    WinOSAltEbsOutcomeExited = 1,
    WinOSAltEbsOutcomeFailed = 2
} WINOS_ALT_EBS_OUTCOME;

typedef struct {
    WINOS_ALT_EBS_OUTCOME Outcome;
    BOOLEAN Attempted;
    BOOLEAN MapAvailable;
    BOOLEAN MapValidated;
    BOOLEAN ExitCallInFlight;
    UINTN MapKey;
    UINT64 SnapshotGeneration;
} WINOS_ALT_EBS_ATTEMPT_STATE;

VOID EFIAPI WinOSAltEbsStateInitialize(
    WINOS_ALT_EBS_ATTEMPT_STATE* State);

BOOLEAN EFIAPI WinOSAltEbsCanGetMemoryMap(
    const WINOS_ALT_EBS_ATTEMPT_STATE* State);

BOOLEAN EFIAPI WinOSAltEbsRecordMemoryMap(
    WINOS_ALT_EBS_ATTEMPT_STATE* State,
    UINTN MapKey);

BOOLEAN EFIAPI WinOSAltEbsMarkMapValidated(
    WINOS_ALT_EBS_ATTEMPT_STATE* State,
    UINTN MapKey);

BOOLEAN EFIAPI WinOSAltEbsBeginExitAttempt(
    WINOS_ALT_EBS_ATTEMPT_STATE* State,
    UINTN MapKey);

/*
 * EFI_INVALID_PARAMETER invalidates the snapshot and permits a fresh
 * GetMemoryMap/validation cycle. Other errors are terminal failures.
 */
BOOLEAN EFIAPI WinOSAltEbsCompleteExitAttempt(
    WINOS_ALT_EBS_ATTEMPT_STATE* State,
    UINTN MapKey,
    EFI_STATUS ExitStatus);

/* Fail closed after map-buffer exhaustion or final-map validation failure. */
BOOLEAN EFIAPI WinOSAltEbsFail(
    WINOS_ALT_EBS_ATTEMPT_STATE* State);

#endif
