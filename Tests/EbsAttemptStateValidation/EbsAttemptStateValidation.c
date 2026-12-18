#include <Uefi.h>
#include <stdio.h>
#include <string.h>

#include "EbsAttemptState.h"

static UINTN gFailures;

#define CHECK(Name, Expr) do { \
    if (Expr) printf("PASS: %s\n", Name); \
    else { printf("FAIL: %s\n", Name); ++gFailures; } \
} while (0)

int main(void)
{
    WINOS_ALT_EBS_ATTEMPT_STATE state;
    UINT64 first_generation;

    memset(&state, 0xCC, sizeof(state));
    WinOSAltEbsStateInitialize(&state);
    CHECK("initial state is ready and latch clear",
        state.Outcome == WinOSAltEbsOutcomeReady &&
        !state.Attempted && !state.MapAvailable &&
        !state.MapValidated && !state.ExitCallInFlight);
    CHECK("initial state permits first map acquisition",
        WinOSAltEbsCanGetMemoryMap(&state));
    CHECK("cannot attempt exit without a map",
        !WinOSAltEbsBeginExitAttempt(&state, 10));

    CHECK("records initial map snapshot",
        WinOSAltEbsRecordMemoryMap(&state, 10));
    first_generation = state.SnapshotGeneration;
    CHECK("recorded snapshot requires validation",
        state.MapAvailable && !state.MapValidated);
    CHECK("wrong map key cannot validate snapshot",
        !WinOSAltEbsMarkMapValidated(&state, 11));
    CHECK("matching map key validates snapshot",
        WinOSAltEbsMarkMapValidated(&state, 10));
    CHECK("pre-attempt snapshot can be refreshed after map-changing work",
        WinOSAltEbsRecordMemoryMap(&state, 12));
    CHECK("snapshot generation advances on replacement",
        state.SnapshotGeneration == first_generation + 1 &&
        !state.MapValidated);

    CHECK("new snapshot must be validated before exit",
        !WinOSAltEbsBeginExitAttempt(&state, 12));
    CHECK("new snapshot validates",
        WinOSAltEbsMarkMapValidated(&state, 12));
    CHECK("first exit attempt sets irreversible latch",
        WinOSAltEbsBeginExitAttempt(&state, 12) && state.Attempted);
    CHECK("cannot acquire map while exit call is in flight",
        !WinOSAltEbsCanGetMemoryMap(&state));
    CHECK("cannot begin duplicate concurrent exit attempt",
        !WinOSAltEbsBeginExitAttempt(&state, 12));
    CHECK("cannot replace snapshot while exit call is in flight",
        !WinOSAltEbsRecordMemoryMap(&state, 13));

    CHECK("stale map-key result is accepted as retryable",
        WinOSAltEbsCompleteExitAttempt(
            &state, 12, EFI_INVALID_PARAMETER));
    CHECK("stale result preserves latch and invalidates old snapshot",
        state.Attempted && !state.MapAvailable &&
        !state.MapValidated && !state.ExitCallInFlight);
    CHECK("only fresh map acquisition is now eligible",
        WinOSAltEbsCanGetMemoryMap(&state));
    CHECK("old snapshot cannot be reused",
        !WinOSAltEbsBeginExitAttempt(&state, 12));
    CHECK("fresh retry snapshot is recorded",
        WinOSAltEbsRecordMemoryMap(&state, 20));
    CHECK("fresh snapshot requires fresh validation",
        state.MapAvailable && !state.MapValidated);
    CHECK("old key cannot validate refreshed snapshot",
        !WinOSAltEbsMarkMapValidated(&state, 12));
    CHECK("new map validates",
        WinOSAltEbsMarkMapValidated(&state, 20));
    CHECK("retry begins with refreshed validated key",
        WinOSAltEbsBeginExitAttempt(&state, 20));
    CHECK("success transitions to terminal exited state",
        WinOSAltEbsCompleteExitAttempt(&state, 20, EFI_SUCCESS) &&
        state.Outcome == WinOSAltEbsOutcomeExited && state.Attempted);
    CHECK("exited state permits no more firmware-map work",
        !WinOSAltEbsCanGetMemoryMap(&state));
    CHECK("exited state cannot be failed or restarted",
        !WinOSAltEbsFail(&state) &&
        !WinOSAltEbsBeginExitAttempt(&state, 20));

    WinOSAltEbsStateInitialize(&state);
    CHECK("second scenario records and validates map",
        WinOSAltEbsRecordMemoryMap(&state, 30) &&
        WinOSAltEbsMarkMapValidated(&state, 30));
    CHECK("second scenario begins EBS attempt",
        WinOSAltEbsBeginExitAttempt(&state, 30));
    CHECK("non-retryable EBS error is terminal",
        WinOSAltEbsCompleteExitAttempt(
            &state, 30, EFI_DEVICE_ERROR) &&
        state.Outcome == WinOSAltEbsOutcomeFailed &&
        state.Attempted);
    CHECK("failed state blocks map acquisition and retry",
        !WinOSAltEbsCanGetMemoryMap(&state) &&
        !WinOSAltEbsBeginExitAttempt(&state, 30));

    WinOSAltEbsStateInitialize(&state);
    CHECK("validation-failure path can record a snapshot",
        WinOSAltEbsRecordMemoryMap(&state, 40));
    CHECK("validation failure closes state before first EBS call",
        WinOSAltEbsFail(&state) &&
        state.Outcome == WinOSAltEbsOutcomeFailed &&
        !state.Attempted);
    CHECK("failed pre-EBS state cannot acquire another map",
        !WinOSAltEbsCanGetMemoryMap(&state));

    WinOSAltEbsStateInitialize(&state);
    CHECK("undersized-buffer path can enter fail-closed state",
        WinOSAltEbsFail(&state) &&
        state.Outcome == WinOSAltEbsOutcomeFailed);
    CHECK("failed state cannot set latch or retry",
        !WinOSAltEbsBeginExitAttempt(&state, 0) &&
        !WinOSAltEbsCanGetMemoryMap(&state));

    printf("EbsAttemptStateValidation: %s (%llu failures)\n",
        gFailures == 0 ? "PASS" : "FAIL",
        (unsigned long long)gFailures);
    return gFailures == 0 ? 0 : 1;
}
