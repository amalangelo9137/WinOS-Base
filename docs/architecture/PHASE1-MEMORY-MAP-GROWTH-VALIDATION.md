# Phase 1 — EFI-Alt Memory-Map Growth Validation

**Status: CLOSED — owner-reported Debug and Release QEMU/OVMF runtime validation passed (2026-12-21).**

## Purpose

Exercise EFI-Alt's existing pre-`ExitBootServices` memory-map buffer replacement path in a controlled QEMU run. This verifies that the producer discards the old snapshot/key, grows the owned map buffer, and obtains a fresh map/key before proceeding toward the EBS orchestration.

This is a controlled branch-injection test. It does **not** prove that every firmware implementation reports genuine `EFI_BUFFER_TOO_SMALL` conditions identically.

## Implementation

- `EFI-Alt/main.c`: `WinOSAltRefreshMemoryMap` contains a one-shot test hook guarded by `WINOS_ALT_TEST_FORCE_MEMORY_MAP_GROWTH`.
- The hook activates only after a successful `GetMemoryMap` result in the pre-EBS refresh path.
- It replaces the successful result with a synthetic `EFI_BUFFER_TOO_SMALL` condition whose required size is one descriptor larger than the current capacity.
- The existing production branch then calculates a larger plan and calls `WinOSAltGrowMapBuffer`.
- The old map key is discarded. The loop must call firmware `GetMemoryMap` again and obtain a fresh snapshot/key.
- The test emits:
  - `WINOS_ALT_TEST_MEMORY_MAP_GROWTH: INJECTED`
  - `WINOS_ALT_TEST_MEMORY_MAP_GROWTH: FRESH_MAP_CONFIRMED`
- The hook is disabled unless the explicit MSBuild property `WinOSAltForceMemoryMapGrowth=true` is supplied. Ordinary EFI-Alt builds retain firmware-driven behaviour.

The injection is in `WinOSAltRefreshMemoryMap`, before the final producer page-table hierarchy is built and before EBS is attempted. It does not inject into the post-`ExitBootServices` stale-key retry loop, which intentionally permits no allocation or buffer replacement after an EBS attempt.

## Owner validation procedure

From the repository root, build the Debug test image:

```bat
Build-AltEFI.cmd Debug GrowthTest
```

Place the packaged file at `EFI\\WinOSAlt\\BOOTX64.EFI` on the separate FAT test disk and launch it explicitly from the UEFI Shell (for example, `fs0:\\EFI\\WinOSAlt\\BOOTX64.EFI`, using the actual mapped test-disk handle). Do not boot it through the default `EFI\\BOOT` path or create a persistent Boot Manager entry. Confirm both growth markers appear in debugcon output, followed by the normal EBS-success and kernel-entry sequence, including `KM:PIXEL:AFTER`. `KM:CPU:FAULTTEST:COMPLETE` is not part of this GrowthTest's acceptance criteria; the supplied GrowthTest runs reported `KM:CPU:FAULTTEST:SKIPPED:NOT_ENABLED`.

Repeat with:

```bat
Build-AltEFI.cmd Release GrowthTest
```

The build script retains the original EFI artifact SHA-256 guard and packages the alternate image under `Build\\AltEFI\\Package\\EFI\\WinOSAlt\\BOOTX64.EFI`.

## Owner runtime results — 2026-12-21

The owner ran `Build-AltEFI.cmd Debug GrowthTest` and `Build-AltEFI.cmd Release GrowthTest`, then launched each image through the UEFI Shell under QEMU/OVMF. Both supplied logs contain the two required growth markers, in order:

- `WINOS_ALT_TEST_MEMORY_MAP_GROWTH: INJECTED`
- `WINOS_ALT_TEST_MEMORY_MAP_GROWTH: FRESH_MAP_CONFIRMED`

Both runs then reached `WINOS_ALT_TABLE_DIAG: BUILD_AND_VERIFY_SUCCEEDED`, `WINOS_ALT_EBS_SUCCESS: BOOT_SERVICES_EXITED`, and `WINOS_ALT_KERNEL_TRANSFER: BEGIN`. The kernel serial output for both reached `KM:KERNELSTART:HANDOFF:OK`, `KM:PMM:OK`, `KM:VMM:OWNERSHIP:ACTIVEAUDIT:PASS`, `KM:FB:OK`, and `KM:PIXEL:AFTER`. No growth-test failure marker was present in the supplied output.

The Debug log's arena self-map sizing converged after two retries to a 26-page bootstrap pool; the Release log converged to 25 pages. Both completed table build/verification successfully. `KM:CPU:FAULTTEST:SKIPPED:NOT_ENABLED` in these GrowthTest runs is outside this test's acceptance criteria and does not invalidate the growth-path result.

**Result:** the controlled pre-EBS growth-path gate is closed for the tested Debug and Release configurations. The test remains a controlled branch-injection validation, not proof that OVMF spontaneously generated `EFI_BUFFER_TOO_SMALL`.

## Acceptance boundary

A successful forced-growth QEMU run closes the controlled pre-EBS growth-path gate for the tested Debug/Release builds. It does not close:
- genuine firmware-generated `EFI_BUFFER_TOO_SMALL` compatibility across multiple firmware implementations;
- the distinct live `EFI_INVALID_PARAMETER` stale-key EBS retry gate;
- physical-machine validation.

Do not infer any of those results from the two growth markers alone.
