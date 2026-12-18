#include "EbsAttemptState.h"

VOID EFIAPI WinOSAltEbsStateInitialize(
    WINOS_ALT_EBS_ATTEMPT_STATE* State)
{
    if (State == NULL)
        return;

    State->Outcome = WinOSAltEbsOutcomeReady;
    State->Attempted = FALSE;
    State->MapAvailable = FALSE;
    State->MapValidated = FALSE;
    State->ExitCallInFlight = FALSE;
    State->MapKey = 0;
    State->SnapshotGeneration = 0;
}

static BOOLEAN WinOSAltEbsStateIsUsable(
    const WINOS_ALT_EBS_ATTEMPT_STATE* State)
{
    return State != NULL &&
        State->Outcome == WinOSAltEbsOutcomeReady &&
        (!State->ExitCallInFlight || State->MapAvailable);
}

BOOLEAN EFIAPI WinOSAltEbsCanGetMemoryMap(
    const WINOS_ALT_EBS_ATTEMPT_STATE* State)
{
    if (!WinOSAltEbsStateIsUsable(State) || State->ExitCallInFlight)
        return FALSE;

    /* After the irreversible latch, refresh only an invalidated snapshot. */
    if (State->Attempted && State->MapAvailable)
        return FALSE;

    return TRUE;
}

BOOLEAN EFIAPI WinOSAltEbsRecordMemoryMap(
    WINOS_ALT_EBS_ATTEMPT_STATE* State,
    UINTN MapKey)
{
    if (State == NULL ||
        State->Outcome != WinOSAltEbsOutcomeReady ||
        State->ExitCallInFlight ||
        (State->Attempted && State->MapAvailable) ||
        State->SnapshotGeneration == ~0ULL)
        return FALSE;

    State->MapKey = MapKey;
    State->MapAvailable = TRUE;
    State->MapValidated = FALSE;
    ++State->SnapshotGeneration;
    return TRUE;
}

BOOLEAN EFIAPI WinOSAltEbsMarkMapValidated(
    WINOS_ALT_EBS_ATTEMPT_STATE* State,
    UINTN MapKey)
{
    if (State == NULL ||
        State->Outcome != WinOSAltEbsOutcomeReady ||
        State->ExitCallInFlight ||
        !State->MapAvailable ||
        State->MapKey != MapKey)
        return FALSE;

    State->MapValidated = TRUE;
    return TRUE;
}

BOOLEAN EFIAPI WinOSAltEbsBeginExitAttempt(
    WINOS_ALT_EBS_ATTEMPT_STATE* State,
    UINTN MapKey)
{
    if (State == NULL ||
        State->Outcome != WinOSAltEbsOutcomeReady ||
        State->ExitCallInFlight ||
        !State->MapAvailable ||
        !State->MapValidated ||
        State->MapKey != MapKey)
        return FALSE;

    /* Monotonic: this field is never cleared by any transition. */
    State->Attempted = TRUE;
    State->ExitCallInFlight = TRUE;
    return TRUE;
}

BOOLEAN EFIAPI WinOSAltEbsCompleteExitAttempt(
    WINOS_ALT_EBS_ATTEMPT_STATE* State,
    UINTN MapKey,
    EFI_STATUS ExitStatus)
{
    if (State == NULL ||
        State->Outcome != WinOSAltEbsOutcomeReady ||
        !State->Attempted ||
        !State->ExitCallInFlight ||
        !State->MapAvailable ||
        !State->MapValidated ||
        State->MapKey != MapKey)
        return FALSE;

    State->ExitCallInFlight = FALSE;
    State->MapAvailable = FALSE;
    State->MapValidated = FALSE;
    State->MapKey = 0;

    if (ExitStatus == EFI_SUCCESS) {
        State->Outcome = WinOSAltEbsOutcomeExited;
        return TRUE;
    }

    if (ExitStatus == EFI_INVALID_PARAMETER) {
        /* Stale map key: only a fresh map and fresh validation can retry. */
        return TRUE;
    }

    State->Outcome = WinOSAltEbsOutcomeFailed;
    return TRUE;
}

BOOLEAN EFIAPI WinOSAltEbsFail(
    WINOS_ALT_EBS_ATTEMPT_STATE* State)
{
    if (State == NULL ||
        State->Outcome != WinOSAltEbsOutcomeReady ||
        State->ExitCallInFlight)
        return FALSE;

    State->Outcome = WinOSAltEbsOutcomeFailed;
    State->MapAvailable = FALSE;
    State->MapValidated = FALSE;
    State->MapKey = 0;
    return TRUE;
}
