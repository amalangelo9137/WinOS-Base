# Hydrogen Phase 2 — Editor Workflow and Runtime Decisions

> Status: Accepted decisions
> Scope: Cross-cutting WinOS-Editor build, emulator, runtime, diagnostics, and run-history workflow decisions made during Hydrogen Phase 2.
> Note: This supplemental record preserves the recovered decisions below. DEC-315–321 are not included because their exact accepted wording was not available during this update; they are intentionally not reconstructed or guessed.

## Parallel reclamation clarification

**Clarification to DEC-309:** Parallel reclamation is a desired capability for performance, not a rejected architectural direction. The current baseline deliberately omits parallel execution to keep the implementation simpler. Sequential execution is the current implementation choice; parallel execution remains a future capability. This is a deferral for simplicity, not a claim that parallelism is unnecessary or technically unsuitable.

## Decisions

### DEC-314 — Priority of a merged operation

**Accepted: A — Keep the highest priority.**

When compatible reclamation requests with different priorities are merged, the merged operation uses the highest priority among its participating requests.

### DEC-322 — Unavailable resource handling

**Accepted: Fail fast with a clear error.**

When a required resource or capability is unavailable, Hydrogen reports clearly that the operation cannot proceed instead of waiting indefinitely or repeatedly attempting an unavailable operation.

### DEC-323 — Callback crash handling

**Accepted: Clean up and do not automatically retry.**

If a callback crashes or misbehaves, Hydrogen performs the established cleanup and moves on. It does not automatically retry the callback.

### DEC-324 — Build failure navigation

**Accepted: Navigate directly to actionable build diagnostics.**

When a build fails, the Editor switches to the Build panel and presents the Warnings and Errors view, including clear diagnostic locations such as file, line, and column where available.

### DEC-325 — Touch-first editor and keyboard behavior

**Accepted: Prioritize a Visual Studio-like touch workflow.**

The Editor must remain practical to use without a physical keyboard. Touch input and the on-screen keyboard must behave predictably, avoid unexpected dismissal or focus changes, and support normal editing workflows.

### DEC-326 — IntelliSense interaction

**Accepted: Visual Studio-like, helpful by default.**

IntelliSense should provide useful suggestions automatically, present a sensible initial selection, and allow suggestions to be selected conveniently through touch or keyboard input.

### DEC-327 — Build-and-run workflow

**Accepted:**

- Clicking Build immediately opens the Build panel.
- If the build fails, the Editor switches to Warnings and Errors.
- If the build succeeds and automatic execution is enabled, the Editor runs the build in its integrated QEMU instance.
- If automatic execution is disabled, the successful build remains available without launching QEMU.

### DEC-328 — QEMU launch failure after a successful build

**Accepted: Keep build and emulator statuses separate.**

A successful build remains successful even if QEMU fails to launch. The Editor reports the emulator-launch failure separately and does not mark the build itself as failed.

### DEC-329 — Guest runtime failure

**Accepted: Keep runtime status separate from build and emulator status.**

A guest OS crash or runtime failure is reported as a runtime failure. It does not retroactively change a successful build result or a successful QEMU launch result.

### DEC-330 — QEMU behavior after a guest crash

**Accepted: Stop the affected QEMU instance; do not automatically restart.**

When the guest OS crashes during runtime, the Editor automatically stops the affected QEMU instance and reports the runtime failure. It does not automatically restart the instance.

### DEC-331 — Diagnostics after a runtime crash

**Accepted: Preserve the run's output and diagnostic logs.**

After a runtime crash, the Editor keeps the relevant emulator output and diagnostic logs available for investigation. They remain available until the user clears them or the applicable history-management behavior removes them.

### DEC-332 — Separate run histories

**Accepted: Keep separate histories for individual runs.**

Each run has its own history and logs. Starting a new run does not overwrite the diagnostics from previous runs.

### DEC-333 — Run-history persistence

**Accepted: Persist histories locally per framework.**

Run histories survive closing and reopening Hydrogen Editor. Each framework has its own locally persisted run history.

### DEC-334 — Run-history retention

**Accepted: A — Keep histories until manually deleted.**

Hydrogen does not automatically expire run histories. They remain available until the user deletes them.

### DEC-335 — Information stored per run

**Accepted: C — Store comprehensive run information.**

Each run record includes logs, timestamp, build configuration and result, runtime information, and available crash diagnostics.

### DEC-336 — Successful-run log retention

**Accepted: C — Configurable.**

Users can configure whether logs from successful runs are preserved. Failed-run diagnostics remain available according to the run-history rules.

### DEC-337 — Diagnostic export

**Accepted: C — Support both export forms.**

Users can export readable text logs and complete diagnostic packages.

### DEC-338 — Run-history deletion controls

**Accepted: C — Provide all three levels of deletion.**

Users can delete an individual run, clear one framework's history, or clear all run histories globally.

### DEC-339 — Complete diagnostic package format

**Accepted: A — ZIP archive.**

A complete diagnostic package is exported as a ZIP archive containing its separate diagnostic files.

### DEC-340 — Automatic diagnostic capture

**Accepted: A — Capture automatically.**

Hydrogen automatically captures available diagnostic information when a guest crashes. Capture settings remain configurable.

### DEC-341 — Run identification

**Accepted: C — Readable run numbers backed by unique IDs.**

Each run has a human-readable sequential run number and a unique identifier for unambiguous internal identification.

### DEC-342 — Run-history search

**Accepted: C — Global and framework-specific search.**

Users can search across all framework histories or restrict the search to a selected framework.

### DEC-343 — Diagnostic viewing

**Accepted: A — Integrated diagnostic viewer.**

Saved diagnostics open in a dedicated viewer inside Hydrogen Editor.
