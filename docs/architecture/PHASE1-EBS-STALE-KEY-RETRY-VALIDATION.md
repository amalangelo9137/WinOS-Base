# Phase 1 — Live ExitBootServices stale-key retry test

**Purpose:** exercise the real OVMF ExitBootServices implementation's rejection path and the EFI-Alt orchestration retry using a fresh map/key and the same frozen map buffer.

## Build

From the repository root:

```bat
Build-AltEFI.cmd Debug EbsRetryTest
```

For Release:

```bat
Build-AltEFI.cmd Release EbsRetryTest
```

The mode is opt-in through WinOSAltForceEbsStaleKey=true. Normal EFI-Alt builds do not compile the test wrappers.

## Injection and expected behaviour

The test wrapper calls the real firmware GetMemoryMap, then flips the high bit of the first returned map key exactly once. EFI-Alt validates and attempts ExitBootServices with that deliberately invalid key. The wrapper forwards the call to the real firmware service; OVMF must reject it with EFI_INVALID_PARAMETER.

The orchestration then calls the real GetMemoryMap again into the same already-frozen buffer. The wrapper leaves this second, genuine firmware key unchanged. EFI-Alt repeats all snapshot validation and calls the real ExitBootServices again. A successful boot demonstrates that the firmware rejection was observed and the fresh-key retry completed.

Expected debugcon markers on successful completion:

- WINOS_ALT_TEST_EBS_STALE_KEY: REAL_FIRMWARE_REJECTED
- WINOS_ALT_TEST_EBS_STALE_KEY: FRESH_KEY_RETRY_SUCCEEDED

The second marker is emitted only when the first real firmware call returned EFI_INVALID_PARAMETER, and the orchestration reports exactly two map snapshots and two EBS attempts before successful exit.

## Important scope

This is a controlled invalid-key injection, not a claim that OVMF spontaneously mutated the map between the map read and EBS. It proves the real firmware rejection response and the production retry path's use of a fresh genuine key. It does not add any firmware call, allocation, logging, or console operation between the final map acquisition and each EBS call. The existing no-allocation/no-logging callback and frozen-buffer rules remain unchanged.

This mode is test-only. Do not use its EFI image as a normal boot artifact. Run it through the existing UEFI Shell alternate path and retain the complete debugcon/serial log.

## Owner runtime result — 2026-12-21

**PASSED in both Debug and Release**, as confirmed by the owner. Both runs emitted `WINOS_ALT_TEST_EBS_STALE_KEY: REAL_FIRMWARE_REJECTED` followed by `WINOS_ALT_TEST_EBS_STALE_KEY: FRESH_KEY_RETRY_SUCCEEDED`. The markers establish that real OVMF rejected the deliberately corrupted first key and the orchestration then succeeded using a fresh genuine key after reacquiring the map into the same frozen buffer. This is controlled invalid-key injection, not a claim of spontaneous firmware map mutation. The owner confirmation is recorded; retain complete raw logs in the final acceptance evidence package.
