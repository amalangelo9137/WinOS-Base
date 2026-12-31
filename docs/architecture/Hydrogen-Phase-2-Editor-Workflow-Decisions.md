# Hydrogen Phase 2 — Editor Workflow and Runtime Decisions

> Status: Accepted decisions
> Scope: Hydrogen Editor application architecture and workflow only. These decisions concern the IDE itself, its UI, shared Editor components/services, build workflow, and its QEMU integration—not the guest WinOS operating system or Hydrogen Base runtime.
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

### DEC-344 — Default diagnostic viewer view

**Accepted: A — Complete run overview.**

Opening saved run diagnostics shows a complete run overview first, with access to every diagnostic file.

### DEC-345 — Diagnostic presentation

**Accepted: C — Structured and raw views.**

The diagnostic viewer provides a structured, readable presentation while also allowing users to open the original diagnostic files.

### DEC-346 — Diagnostic filtering

**Accepted: C — Basic filters by default, advanced filters when needed.**

The viewer provides straightforward severity filtering by default and makes additional filtering dimensions available when needed.

### DEC-347 — Diagnostic source navigation

**Accepted: C — Viewer inspection and Editor navigation.**

When a diagnostic references a source location, users can inspect it in the diagnostic viewer or navigate directly to the relevant location in Editor.

### DEC-348 — Missing diagnostic files

**Accepted: C — Partial access with detailed warnings.**

The viewer opens the available diagnostics and clearly identifies each missing or unreadable file.

### DEC-349 — Diagnostic package versioning

**Accepted: A — Explicit version.**

Every diagnostic package includes an explicit format/schema version.

### DEC-350 — Newer diagnostic package versions

**Accepted: C — Read-only fallback.**

When a package was created by a newer Hydrogen version, the viewer opens recognizable information in read-only mode and avoids features that could misinterpret unsupported data.

### DEC-351 — Diagnostic package integrity checks

**Accepted: A — No checksum verification.**

Hydrogen does not add checksum or manifest verification to diagnostic packages in this baseline.

### DEC-352 — Diagnostic export contents

**Accepted: A — Preserve original diagnostics.**

Exported diagnostic packages preserve the original diagnostic information without automatic redaction.

### DEC-353 — Diagnostic sharing

**Accepted: A — Manual sharing.**

Hydrogen exports the diagnostic ZIP and leaves sharing to the user's preferred method. No built-in sharing service is required.

### DEC-354 — Live serial monitor placement

**Accepted: C — Editor panel and QEMU-integrated view.**

The live serial output monitor is available as an Editor panel and as part of the integrated QEMU workflow.

### DEC-355 — Live output filtering

**Accepted: C — All output by default, optional severity filtering.**

The monitor displays all output by default and allows optional severity filtering.

### DEC-356 — Live output sources

**Accepted: B — Show all active frameworks.**

The monitor can display output from all active frameworks. Framework identity is available in detailed views; Hydrogen does not need to prepend its own framework labels to developer output.

### DEC-357 — Live output retention

**Accepted: A — Rolling live buffer, saved with run diagnostics.**

The monitor uses a rolling buffer while a run is active and saves the captured output with the run diagnostics afterward.

### DEC-358 — Live output availability

**Accepted: A — Supported runtime streams only; QEMU in the current baseline.**

The monitor is available when a supported runtime/emulator serial stream exists. QEMU is the only supported source in the current Hydrogen baseline; no additional serial backends are introduced now.

### DEC-359 — Output timestamps

**Accepted: A — Timestamp every output entry.**

Every output entry receives a timestamp as monitor metadata.

### DEC-360 — Output presentation

**Accepted: C — Readable presentation with plain-text and structured views.**

The monitor provides a readable default presentation and supports viewing the output as plain text or in a structured layout. This does not require developers to emit special metadata.

### DEC-361 — Clearing live output

**Accepted: A — Clear the visible buffer only.**

Users can clear the visible monitor buffer without deleting saved run diagnostics.

### DEC-362 — Framework output prefixes and labels

**Accepted: C, clarified — Developer-owned text.**

Developers may type any prefixes, labels, or formatting directly into their output strings (for example, `[Framework1] init`). Hydrogen displays the emitted text without automatically adding or rewriting framework prefixes. Framework identification can remain available in detailed monitor views, separately from the developer-written message.

### DEC-363 — Output after QEMU stops

**Accepted: A — Preserve final output.**

When QEMU stops, the final captured output remains available in the run history.

### DEC-364–367 — Redundant output-format decisions

These were intentionally not retained as separate architectural decisions. Their concerns are covered by ordinary developer-authored text output and the accepted monitor behavior. Hydrogen does not need separate prefix APIs, mandatory structured-output metadata, custom severity frameworks, or automatic output conversion for this baseline.

### DEC-368 — Live output interaction

**Accepted: B — Select and copy output entries.**

The live output monitor supports selecting and copying individual entries. It remains a read-only monitor rather than an interactive runtime command console.


### DEC-369 — QEMU window behavior

**Accepted: C — Embedded by default, detachable.**

QEMU runs inside a Hydrogen Editor panel by default. Users can detach it into a separate window when that is more convenient.

### DEC-370 — QEMU run controls

**Accepted: C — Full controls.**

The integrated QEMU workflow provides start, stop, restart, pause, resume, and reset controls.

### DEC-371 — QEMU display scaling

**Accepted: C — Automatic by default, with manual options.**

The guest display automatically scales to fit the available panel by default. Users can choose manual scaling options when needed.

### DEC-372 — Concurrent QEMU instances

**Accepted: A — One instance at a time for now.**

The current Hydrogen Editor baseline runs one QEMU instance at a time. This is a current-version scope choice and does not establish a permanent restriction on future versions.

### DEC-373 — Debugging after a runtime crash

**Accepted: C — Stop by default, optional pause-on-crash mode.**

The default crash workflow stops QEMU and opens the crash diagnostics. An optional pause-on-crash debugging mode allows users to preserve the paused emulator state for inspection.


### DEC-374 — QEMU panel layout

**Accepted: C — Flexible, dockable workspace.**

The QEMU display participates in the Editor's flexible workspace: users can resize, dock, and rearrange it like Visual Studio tool windows. The layout should remain practical for touch interaction.

### DEC-375 — QEMU fullscreen

**Accepted: C — Embedded and fullscreen.**

QEMU is embedded in the Editor by default and can be switched to fullscreen, with a workflow comparable to the Unity Editor's Game view.

### DEC-376 — QEMU keyboard and pointer capture

**Accepted: C — Automatic capture with an integrated ungrab shortcut.**

Input capture should use QEMU's existing behavior and capabilities wherever possible rather than introducing a parallel custom input system. The Editor supports automatic capture when interacting with the guest display and exposes QEMU's ungrab shortcut clearly so users can release input capture.

### DEC-377 — Guest display resolution

**Accepted: B — Editor-controlled.**

The Editor controls the guest display resolution rather than leaving resolution selection entirely to the guest. The implementation should use QEMU's existing display and device capabilities where possible.

### DEC-378 — QEMU session behavior when its panel is closed

**Accepted: C — Hide the panel; stop explicitly.**

Closing or hiding the QEMU panel does not stop the running instance. The user must explicitly stop the QEMU session. Switching frameworks or workspace context must not silently terminate the session.


### DEC-379 — QEMU display toolbar

**Accepted: C — Customizable toolbar, reusing the existing Editor toolbar system.**

The QEMU display toolbar uses the standard set of useful controls by default and allows optional controls to be shown or hidden. Reuse the existing Hydrogen Editor toolbar implementation for toolbars wherever applicable; the window-management toolbar is the exception and remains separate.

### DEC-380 — Screenshot capture

**Accepted: A — QEMU-native screenshot functionality.**

Use QEMU's existing screenshot capability rather than implementing a separate screenshot-capture system in Hydrogen.

### DEC-381 — QEMU display aspect ratio

**Accepted: A — Preserve the guest aspect ratio.**

The display preserves the guest's aspect ratio. The baseline does not add a stretching mode.

### DEC-382 — QEMU display interaction

**Accepted: A — Native QEMU display interaction.**

Use QEMU's native display and input interaction as directly as possible. Do not add an Editor-side touch interaction layer without a demonstrated requirement.

### DEC-383 — QEMU session notifications

**Accepted: C — Contextual notifications with event history.**

Show useful session status changes without flooding the user with notifications. Keep the full QEMU session event history available.

### Shared implementation principle — reuse common Editor capabilities

The QEMU workflow should reuse existing Hydrogen Editor components and capabilities wherever they fit. Common functionality that is useful across multiple Editor areas should be implemented once as a shared capability and reused by its consumers. Avoid parallel implementations or duplicated systems. Prefer native QEMU functionality where it already provides the required behavior; add Hydrogen-specific integration only where necessary. This principle does not require forcing unrelated UI elements into one component (for example, the window-management toolbar remains separate).


### DEC-384 — Shared Editor functionality

**Accepted: C — Shared UI library and shared services.**

Within Hydrogen Editor, reusable UI components belong in shared UI libraries, while reusable non-UI behavior belongs in shared services. This is an internal Editor organization decision, not a general WinOS component platform.

### DEC-385 — QEMU configuration ownership

**Accepted: C — Editor interface over QEMU-native configuration.**

Hydrogen Editor provides the user-facing configuration workflow while using QEMU's native configuration mechanisms underneath wherever possible.

### DEC-386 — QEMU error presentation

**Accepted: C — Editor explanation with original QEMU output.**

The Editor presents understandable error explanations and keeps the original QEMU output accessible for detailed investigation.

### DEC-387 — QEMU configuration persistence

**Accepted: C — Global Editor defaults with per-framework overrides.**

Hydrogen Editor maintains global QEMU configuration defaults. A framework may override those defaults where a different configuration is needed.

### DEC-388 — Shared Editor component compatibility

**Accepted: C — Central updates with compatibility.**

Shared Editor components are maintained centrally and reused by their consumers. Updates should preserve compatibility with existing consumers where practical, rather than requiring every consumer to independently reimplement or immediately migrate its integration.



### DEC-389 — Editor workspace layout persistence

**Accepted: C — Persist layouts per workspace.**

Hydrogen Editor remembers the user's workspace layout separately for each project or workspace and restores the corresponding layout when that workspace is reopened.


### DEC-390 — Workspace layout switching

**Accepted: A — Restore the saved layout immediately.**

When the user switches to a workspace, Hydrogen Editor automatically restores that workspace's saved layout without asking for confirmation.


### DEC-391 — Unsaved workspace layout changes

**Accepted: C — Save layouts manually.**

Hydrogen Editor saves workspace layout changes only when the user explicitly chooses Save Layout. Switching workspaces does not silently save the changed arrangement.


### DEC-392 — Default workspace layout

**Accepted: A — One fixed default layout.**

Hydrogen Editor provides one sensible default workspace layout. Additional built-in layout presets are not part of the current scope; keep the initial Editor simple.


### DEC-393 — Workspace layout reset

**Accepted: A — One-command reset to the default layout.**

Hydrogen Editor provides a single Reset Layout command that restores the original default workspace layout. No separate per-panel reset system is added in the current scope.


### DEC-394 — Workspace layout save location

**Accepted: B — Store layouts in Hydrogen Editor application settings.**

Custom workspace layouts are stored in the Editor's application settings rather than alongside individual workspace files. The Editor associates each saved layout with its corresponding workspace.


### DEC-395 — Workspace without a saved custom layout

**Accepted: A — Use the default layout.**

When a workspace has no saved custom layout, Hydrogen Editor opens it using the original default workspace layout. It does not inherit the layout of the previously opened workspace.


### DEC-396 — Number of saved custom layouts per workspace

**Accepted: A — One custom layout per workspace for now.**

Each workspace has at most one saved custom layout. Saving a new arrangement replaces that workspace's previous custom layout. Multiple named layouts are outside the current scope.


### DEC-397 — Custom layout saving interaction

**Accepted: A — Button/menu only.**

Users save a custom workspace layout through the Save Layout command in the Editor UI. No dedicated keyboard shortcut is added for this command.


### DEC-398 — Unsaved workspace layout changes

**Accepted: B — Prompt to save or discard.**

When the user changes a workspace layout after its last explicit save, Hydrogen Editor prompts the user to save or discard those changes before switching workspaces or closing the Editor.

### DEC-399 — Discarding unsaved layout changes

**Accepted: A — Discard immediately.**

When the user chooses Discard, Hydrogen Editor immediately restores the last explicitly saved layout. If the workspace has no saved custom layout, it restores the original default layout.

### DEC-400 — Scope of the unsaved-layout prompt

**Accepted: B — Prompt before any action that replaces the current layout.**

The unsaved-layout prompt applies before workspace switching, closing Hydrogen Editor, or any other action that would replace the current layout, including Reset Layout.

### DEC-401 — Saving after Reset Layout

**Accepted: B — Reset removes the saved custom layout.**

Reset Layout restores the original default arrangement and removes the workspace's saved custom layout. The default arrangement is not saved as a custom layout.

### DEC-402 — Reset confirmation

**Accepted: B — No extra confirmation when there are no unsaved changes.**

When there are no unsaved layout changes, Reset Layout proceeds immediately. When unsaved changes exist, the existing save/discard prompt protects them; no additional reset confirmation is required.


### DEC-403 — Hydrogen Editor project model

**Accepted: C — Hybrid project model.**

Hydrogen Editor has one primary project open at a time. Additional projects can be loaded as dependencies or supporting projects. The primary project owns the active build and execution workflow; supporting projects retain their own identity and configuration and do not automatically become primary projects.

### DEC-404 — Project dependency architecture

**Accepted: C — Explicit references with automatic dependency management.**

Developers explicitly add project references. Hydrogen Editor tracks the dependency graph, checks compatibility, detects circular or missing dependencies, and determines the required build order. Dependency resolution should remain predictable and should not silently substitute incompatible projects.

### DEC-405 — Framework organization within projects

**Accepted: A — Frameworks are independently identifiable project build targets.**

A project can contain multiple frameworks. Frameworks retain their own identity, configuration, and build-target boundaries. Project resources may be shared where appropriate without duplicating files.

### DEC-406 — Dependency validation and build preparation

**Accepted: C — Validate dependencies before building and rebuild only when needed.**

Before a build, Hydrogen Editor checks dependency availability and compatibility and resolves the build order. It should avoid rebuilding unchanged dependencies when it can reliably determine that they remain valid. Missing or incompatible dependencies produce actionable errors rather than silent substitutions.

### DEC-407 — Project and dependency navigation

**Accepted: C — Unified project navigation with clear project identity.**

The Project Explorer presents the primary project and its supporting dependencies. Users can navigate and open source files across project boundaries without changing the primary project. Build diagnostics can navigate to source locations in dependencies as well as in the primary project.


### DEC-408 — Build orchestration

**Accepted: A — Central build coordinator.**

Hydrogen Editor uses one central build coordinator to manage build operations across the primary project, its dependencies, and framework targets. It coordinates ordering and status while delegating actual compilation and linking to the appropriate toolchains.

### DEC-409 — Build pipeline stages

**Accepted: C — Structured pipeline with target-appropriate stages.**

The build pipeline follows the applicable sequence of dependency resolution, validation, compilation, linking, packaging, and output verification. Not every target must use every stage; stages are applied when relevant to that target and its toolchain.

### DEC-410 — Compiler and linker integration

**Accepted: C — Native toolchain integration.**

Hydrogen Editor integrates supported compiler, linker, and packaging tools rather than implementing replacements. Different framework targets may use different supported toolchains, with toolchain selection and invocation managed by the build system.

### DEC-411 — Incremental build behavior

**Accepted: C — Safe incremental builds.**

Hydrogen Editor rebuilds affected targets when tracked inputs or dependencies change. It reuses existing outputs only when it can reliably establish that they remain valid; otherwise it performs a full rebuild rather than risking stale artifacts.

### DEC-412 — Build configurations

**Accepted: A — Debug and Release baseline.**

The initial build workflow provides Debug and Release configurations. Framework-specific build settings are supported while retaining sensible project-level defaults. Additional configuration types are outside the current baseline.


### DEC-413 — Debugger architecture

**Accepted: C — Shared debugger core with framework/toolchain adapters.**

Hydrogen Editor provides a shared debugging service and common debugging UI. Framework- and toolchain-specific adapters expose the capabilities available from their respective debugging environments. Debugging remains independent of any one compiler implementation.

### DEC-414 — Breakpoints and execution control

**Accepted: C — Standard source-level controls.**

Where supported, the debugger provides source-line breakpoints with enable, disable, and remove operations, plus continue, pause, step into, step over, and step out. Breakpoint state is visible in the Editor gutter. Unsupported controls are clearly identified rather than presented as functional.

### DEC-415 — Variable and expression inspection

**Accepted: C — Capability-aware variable and expression inspection.**

The debugger supports local and global variable inspection, expandable structures, and watch expressions where the relevant debug information and adapter support them. Low-level memory or address inspection is exposed only when supported. Unavailable information is clearly distinguished from an empty value.

### DEC-416 — Call-stack inspection

**Accepted: A — Integrated call-stack view.**

The debugger displays the available call stack and current execution location. Selecting a frame updates the inspection context and navigates to its source location when source information is available.

### DEC-417 — Debugging modes

**Accepted: C — Normal and advanced debugging modes, capability-dependent.**

Hydrogen Editor provides normal source-level debugging and an advanced low-level debugging mode for capabilities such as generated-code or execution-state inspection where supported. Optimized-build debugging is available when the toolchain and generated debug information support it. The Editor does not promise capabilities that the active target cannot provide.


### DEC-418 — Framework creation workflow

**Accepted: C — Template-based creation with sensible defaults.**

Hydrogen Editor provides framework templates for common starting points. Creating a framework should establish a usable project structure and sensible defaults without requiring extensive manual setup. Developers remain free to modify the generated structure and configuration.

### DEC-419 — Framework project structure

**Accepted: C — Consistent, clearly organized framework structure.**

Frameworks use a recognizable structure for source files, resources, configuration, metadata, and build outputs. The Editor should make these areas easy to navigate while allowing framework-specific requirements where necessary.

### DEC-420 — Framework identity and compatibility metadata

**Accepted: C — Stable identity with explicit compatibility metadata.**

Each framework has a stable identity and explicit metadata for its name, version, and supported target/API compatibility. The Editor uses this information for project navigation, dependency resolution, validation, and diagnostics; display names are not used as the sole identity.

### DEC-421 — Framework lifecycle workflow

**Accepted: C — Unified lifecycle workflow with independent framework state.**

Hydrogen Editor presents a consistent workflow for creating, initializing, building, loading, running, stopping, unloading, and removing frameworks, applying only the operations relevant to the framework and runtime. Multiple frameworks can be managed in one project while retaining independent lifecycle and diagnostic state. A failure in one framework must not incorrectly mark unrelated frameworks as failed.

### DEC-422 — Framework-specific development assistance and validation

**Accepted: C — Framework-aware assistance and testing.**

The Editor provides framework-specific IntelliSense, documentation, and validation where metadata and toolchain support are available. Framework tests can be run independently, with results integrated into the common diagnostics workflow. Live replacement or hot reload is supported only when the runtime and framework can safely provide it; otherwise the Editor clearly indicates that a restart or reload is required. Version and API compatibility are checked before execution where the required information is available.


### DEC-423 — Editor visual identity and application shell

**Accepted: Preserve the current overall Editor look and visual identity.**

Hydrogen Editor's application shell and future UI work should preserve the Editor's current overall appearance and established visual language. New capabilities should fit into the existing design rather than triggering an unnecessary visual redesign. The shell continues to provide the central window, navigation, menus, toolbars, and status bar.

### DEC-424 — Workspace and document interaction

**Accepted: C — Integrated dockable workspace and multi-document editing.**

The Editor supports dockable and resizable panels alongside multiple open documents, tabs, and split views. Workspace layouts follow the accepted per-workspace persistence behavior. Document handling includes unsaved-change tracking and appropriate recovery behavior.

### DEC-425 — Shared command and context system

**Accepted: C — One shared, context-aware command infrastructure.**

Menus, toolbars, context menus, and keyboard shortcuts invoke the same underlying commands rather than maintaining duplicate implementations. Command availability and behavior can respond to the active project, document, framework, and debugging state.

### DEC-426 — Focus, input, notifications, and accessibility

**Accepted: C — Consistent touch-first interaction and shared feedback.**

Focus management must behave predictably across pointer, touch, physical keyboard, and on-screen keyboard use. The Editor provides readable typography, scalable UI, practical touch targets, and keyboard navigation. Notifications use a consistent system for builds, framework operations, errors, and background tasks without unnecessary interruption.

### DEC-427 — Editor theme architecture

**Accepted: C — Dark, Light, and Windows theme modes.**

Hydrogen Editor provides three built-in theme modes: Dark, Light, and Windows. Dark and Light use the Editor's own coordinated color definitions. Windows mode derives its colors directly from the active Windows theme/system color palette, including the applicable accent and system colors, rather than approximating them with a separately hardcoded palette. Theme changes preserve the Editor's established visual identity and are applied consistently through centralized theme resources. The selected theme is persisted in Editor preferences.


### DEC-428 — Editor settings architecture

**Accepted: C — Centralized settings with clear scopes.**

Hydrogen Editor uses a centralized settings system with application-wide and project-specific settings scopes. Settings are owned and accessed through the appropriate shared Editor services rather than being independently implemented by individual UI areas.

### DEC-429 — Editor state persistence

**Accepted: C — Persistent local storage for durable Editor state.**

Hydrogen Editor stores durable application and project state locally, including user settings, workspace layouts, recent projects, and applicable Editor state. Transient runtime state is not treated as durable configuration.

### DEC-430 — Session recovery

**Accepted: C — Restore the previous working session where possible.**

After reopening, Hydrogen Editor can restore the previous session, including the active project, open documents, cursor positions, and workspace context where the underlying files and project remain available. Missing or unavailable resources are reported without preventing the rest of the session from opening.

### DEC-431 — Unsaved document protection

**Accepted: C — Automatic recovery protection without changing explicit save behavior.**

Hydrogen Editor protects unsaved source edits through recovery data or equivalent autosave mechanisms. Recovery protection does not silently replace the user's explicit save workflow or treat recovered content as though it had been deliberately saved to the original file.

### DEC-432 — Configuration integrity, migration, and persistence performance

**Accepted: C — Validate, recover, migrate, and keep persistence responsive.**

Editor settings and persisted state are validated when loaded. Corrupted or incompatible configuration is handled with safe recovery and clear feedback rather than preventing the Editor from starting wherever recovery is possible. Configuration format changes are migrated across Editor updates where supported. Loading and saving larger projects or settings must avoid unnecessarily blocking the UI.


### DEC-433 — Background operation execution

**Accepted: C — Run substantial work outside the UI thread.**

Builds, project indexing, dependency analysis, and file operations execute through background operation services so they do not unnecessarily block the Editor UI. Shared operation infrastructure is reused rather than duplicated by individual subsystems.

### DEC-434 — UI thread and responsiveness

**Accepted: A — Keep UI updates on the appropriate UI thread.**

Background operations report results and progress through safe UI-thread dispatch mechanisms. Long-running work must not directly block or manipulate UI elements from worker contexts.

### DEC-435 — Background operation cancellation

**Accepted: C — Support safe cancellation where possible.**

Long-running background operations expose cancellation when the underlying operation can stop safely. Operations that cannot be interrupted safely communicate that limitation and complete or reach a safe cancellation point without corrupting outputs or persisted state.

### DEC-436 — Editor resource management

**Accepted: C — Shared resource ownership and cleanup.**

Hydrogen Editor manages memory, caches, temporary files, and external processes through clear ownership and cleanup rules. Avoid unnecessary duplicate caches and ensure completed, cancelled, or failed operations release resources they no longer need.

### DEC-437 — Project indexing and caching

**Accepted: C — Incremental indexing with shared, correctly invalidated caches.**

Project indexing supports incremental updates for IntelliSense, navigation, and search. Reusable information is cached through shared services, and cache entries are invalidated or refreshed when their source inputs change. The Editor must not rely on stale cached data when validity cannot be established.


### DEC-438 — Toolchain discovery

**Accepted: C — Discover installed supported toolchains and report their versions.**

Hydrogen Editor detects supported toolchains available in the development environment and identifies their versions. Discovery results are made available to build and framework configuration workflows without assuming that every supported toolchain is installed.

### DEC-439 — Toolchain selection and configuration

**Accepted: C — Automatic selection with manual configuration.**

Hydrogen Editor can select a suitable detected toolchain automatically and allows developers to configure a specific toolchain when needed. Toolchain configuration is explicit and visible rather than silently changing between builds.

### DEC-440 — Multiple toolchain support

**Accepted: C — Toolchains can be selected per framework or target.**

Different frameworks and build targets may use different supported toolchains and versions. The build system resolves the applicable toolchain for each target while preserving the project's explicit configuration.

### DEC-441 — External process management

**Accepted: C — Shared external process service.**

Hydrogen Editor uses a shared service to launch, monitor, cancel where safe, and clean up external tools such as compilers, linkers, debuggers, and QEMU. The service captures standard output, standard error, exit status, and relevant process information for diagnostics. It supplies the configured working directory, arguments, and environment without duplicating process-management logic across subsystems.

### DEC-442 — Toolchain compatibility, failures, and execution safety

**Accepted: C — Validate compatibility and make external execution explicit.**

Hydrogen Editor checks toolchain availability and supported-version compatibility before use where possible. Missing executables, permission failures, process crashes, and unsuccessful exit codes produce actionable diagnostics. Project metadata must not silently cause arbitrary commands to execute; external process execution is governed by explicit, understandable configuration. New toolchain integrations should fit the shared integration model without requiring a rewrite of the build system.


### DEC-443 — Project trust model

**Accepted: C — Clear trust state for opened projects.**

Hydrogen Editor distinguishes projects that have been trusted from projects opened for the first time or otherwise not yet trusted. Trust state is presented clearly and is used to govern potentially executable project actions. Merely opening or inspecting project files does not automatically authorize their execution.

### DEC-444 — External execution approval

**Accepted: C — Explicit approval for potentially executable project actions.**

Potentially executable actions originating from project content or metadata are made visible and require appropriate user approval before execution. Approval should be remembered for the relevant trusted project and action where safe, avoiding repeated prompts for the same unchanged, harmless operation while not granting blanket permission to unrelated actions.

### DEC-445 — Toolchain and dependency execution identity

**Accepted: C — Identify the actual executable and version.**

Before executing external tools, Hydrogen Editor uses the configured executable identity and available version information to establish what will run. Dependencies do not silently introduce or execute their own tools or scripts. Any change to the executable or relevant execution configuration is treated as a meaningful trust change.

### DEC-446 — Project file and debugger access boundaries

**Accepted: C — Keep access within explicit project and process boundaries.**

Project file operations follow their intended project boundaries and clearly report operations that require access beyond them. Debugger and external-process access are explicit and limited to the configured target and capabilities; the Editor does not silently broaden access.

### DEC-447 — Credential handling and security notifications

**Accepted: C — Keep credentials out of ordinary project configuration and report security failures clearly.**

Sensitive credentials are not stored in ordinary project configuration files. Security-related failures are reported with actionable explanations through the existing diagnostic and notification systems, without repetitive or unnecessary prompts.


### DEC-448 — Unified Editor diagnostics

**Accepted: C — One shared diagnostic infrastructure.**

Hydrogen Editor uses a shared diagnostics system for compiler errors, framework failures, debugger issues, project problems, and other subsystem-reported issues. Subsystems publish diagnostics through the common infrastructure rather than implementing separate error lists and reporting systems.

### DEC-449 — Diagnostic source navigation

**Accepted: C — Navigate to the exact source location when available.**

Selecting a diagnostic opens its associated file and location when valid source-location information is available. Diagnostics without source locations remain accessible and explain the available context rather than presenting a misleading navigation target.

### DEC-450 — Diagnostic severity and ownership

**Accepted: C — Standard severity with clear origin identity.**

Diagnostics use consistent severity levels: error, warning, information, and message. Each diagnostic identifies its originating project, framework, toolchain, process, or subsystem where that information is available.

### DEC-451 — Diagnostic deduplication and filtering

**Accepted: C — Deduplicate repeated issues and provide practical filters.**

The diagnostics system avoids presenting repeated reports of the same underlying issue as unrelated entries where their identity can be established. Users can filter diagnostics by severity, project, framework, and source without losing access to the original reports.

### DEC-452 — Diagnostic history and original tool output

**Accepted: C — Preserve build/run context and original output.**

Diagnostics remain associated with their relevant build or runtime history. Interpreted diagnostics are presented alongside access to the original compiler, QEMU, debugger, or other external tool output, preserving the underlying evidence for investigation.


### DEC-453 — Internal Editor API boundaries

**Accepted: C — Clear internal interfaces between subsystems.**

Hydrogen Editor defines clear internal interfaces between major subsystems so they can cooperate without depending on one another's implementation details. Shared interfaces are maintained centrally and remain focused on actual Editor requirements.

### DEC-454 — Shared service registration and reuse

**Accepted: C — Central registration and reuse of shared services.**

Reusable non-UI services are registered and managed through a central Editor service mechanism. Consumers use the shared service rather than creating duplicate instances or parallel implementations of common functionality.

### DEC-455 — Editor service lifecycle

**Accepted: C — Managed initialization and shutdown.**

Editor services follow a predictable lifecycle with defined initialization, availability, and shutdown behavior. Dependencies are initialized in a valid order, and shutdown releases owned resources without leaving dependent services in an invalid state.

### DEC-456 — Future Editor extension points

**Accepted: C — Internal extension points only where justified.**

Hydrogen Editor provides internal extension points where they support genuine future Editor capabilities. The current architecture does not introduce a public third-party plugin ecosystem or a general-purpose application framework.

### DEC-457 — Shared API compatibility and subsystem failure isolation

**Accepted: C — Preserve practical compatibility and isolate optional failures.**

Changes to shared internal interfaces should preserve compatibility with existing consumers where practical and avoid unnecessary coordinated rewrites. A failure in an optional or independently recoverable subsystem should not take down the entire Editor; the failure is reported through common diagnostics and affected functionality is isolated.

### DEC-458 — Hydrogen Base and Editor distribution

**Accepted — Unified distribution.**

Hydrogen Editor is bundled with Hydrogen Base and is distributed as part of the same product. The architecture does not introduce a standalone Editor distribution, separate Editor installer, or independent Editor product lifecycle. Editor components remain internally organized so they can be maintained cleanly without creating a second installation model.

### DEC-459 — Base and Editor version compatibility

**Accepted — Coordinated version compatibility with clear internal boundaries.**

Hydrogen Base and its bundled Editor are versioned and tested as a compatible product combination. Their internal component boundaries remain explicit so Base and Editor implementations can evolve without requiring an unnecessary rewrite of the other side. Compatibility is checked as part of the unified product's supported version configuration.

### DEC-460 — Updating the bundled installation

**Accepted — Update the unified installation while preserving user state.**

Updates apply to the bundled Hydrogen Base and Editor installation as one coordinated product update. Updating must preserve Editor preferences, workspace layouts, project data, and other user-owned state; application updates must not reset or overwrite those files as a side effect.

### DEC-461 — Component integrity and repair

**Accepted — Verify required components and support non-destructive repair.**

The installation can identify missing, damaged, or incompatible required Base and Editor components. It provides a repair path that restores the required product components while preserving user settings, projects, and other user-owned data. Integrity handling should report actionable problems without adding unnecessary background prompts or notifications.

### DEC-462 — Uninstallation and offline operation

**Accepted — Unified removal with user-data protection and offline capability.**

Hydrogen Base and its bundled Editor are removed through the unified product uninstallation workflow. Uninstallation must distinguish installed application components from user-owned projects and personal Editor data, protecting the latter from accidental deletion. The Editor and its essential development workflows must remain usable offline; network access must not be a prerequisite for ordinary local editing and development.



### DEC-463 — Centralized run-session ownership

**Accepted — One shared session manager.**

Hydrogen Editor uses one centralized run-session manager to own and coordinate target execution sessions. Build, Run, Debug, Pause, Resume, and Stop workflows interact with sessions through this manager rather than independently creating or controlling emulator processes. This provides one consistent lifecycle and ownership model across Editor subsystems.

### DEC-464 — Per-target session context and lifecycle

**Accepted — Independent target session contexts with explicit states.**

Each active target session maintains its own context, including the selected target, build configuration, and relevant execution information. Session lifecycle is represented through explicit states: Idle, Starting, Running, Paused, Stopping, Stopped, and Failed. State transitions are validated and surfaced consistently so the UI and dependent services do not infer session status from process existence alone.

### DEC-465 — Delegate emulator capabilities to QEMU

**Accepted — Reuse QEMU's existing capabilities.**

For QEMU-backed targets, Hydrogen Editor delegates emulator operations to QEMU's supported interfaces and capabilities, including machine configuration, reset, pause, resume, input handling, and shutdown where supported. The Editor coordinates these operations and presents an integrated workflow; it does not reimplement emulator functionality that QEMU already provides.

### DEC-466 — Session output and diagnostics integration

**Accepted — Integrate session events with shared diagnostics.**

Run-session output, emulator messages, debugger events, and execution failures are connected to the existing Editor diagnostics infrastructure. Session-related diagnostics retain their target and session context and provide access to original tool output where available. Normal output remains available without being promoted into unnecessary warnings or notifications.

### DEC-467 — Session ownership, trust, and cleanup

**Accepted — Explicit execution with reliable resource cleanup.**

Starting a target remains an explicit user action and follows the established project trust and external-execution approval model. The session manager tracks the processes and resources it owns, supports safe stop and cleanup, and cleans up owned sessions when their project or the Editor closes. A session failure is isolated where possible and must not unnecessarily disrupt unrelated Editor sessions or functionality.


### DEC-468 — Context-aware session toolbar

**Accepted — Shared Run, Debug, and Stop controls.**

Hydrogen Editor provides a shared session toolbar whose available actions adapt to the selected target and its current session state. Run, Debug, and Stop use the centralized session manager and the same underlying target context. Controls are enabled only when the requested operation is valid; the toolbar does not expose duplicate or contradictory commands.

### DEC-469 — Compact session status

**Accepted — Show the active target and its current state.**

The Editor presents a compact status indicator for the selected or active target session, including its current lifecycle state. The indicator provides a clear route to the relevant session without requiring a permanently expanded panel or adding unnecessary status notifications.

### DEC-470 — Integrated QEMU workspace view

**Accepted — QEMU view participates in the normal dock layout.**

The QEMU display is integrated into the Editor workspace and follows the existing dockable, resizable, and maximizable panel behavior. It remains part of the Editor's established visual identity and workspace layout system rather than introducing a separate window-management model.

### DEC-471 — Session output and diagnostics access

**Accepted — Reuse existing output and diagnostics panels.**

Session output and diagnostics are presented through the Editor's existing output and diagnostics infrastructure, with the relevant session and target context retained. The session UI does not introduce a parallel console or error-reporting system when existing panels can serve the same purpose.

### DEC-472 — Multiple-session discovery and focus behavior

**Accepted — Discoverable sessions without toolbar clutter or focus stealing.**

When multiple sessions exist, the Editor provides a compact way to discover and select them without placing every session directly on the main toolbar. Starting a session does not automatically steal focus from the developer's current workspace; the developer remains in control of when to open or focus the QEMU view.


### DEC-473 — Guest input forwarding

**Accepted — Forward input to the guest when its display is focused.**

When the integrated QEMU display has input focus, Hydrogen Editor forwards supported keyboard, mouse, and touch input to the guest. Input is not intercepted by unrelated Editor controls while the guest owns focus. Returning focus to the Editor restores normal Editor interaction.

### DEC-474 — Native QEMU input capture

**Accepted — Reuse QEMU's native input capture behavior.**

The integrated display uses QEMU's existing input capture and release behavior wherever supported. Hydrogen Editor does not introduce a competing capture mechanism or duplicate QEMU functionality. Capture state is made clear to the developer through the integrated view.

### DEC-475 — Input release shortcut

**Accepted — Preserve QEMU's existing release shortcut.**

The established QEMU shortcut for releasing captured input is retained in the integrated experience. The Editor does not invent a replacement shortcut or silently remap the native behavior. The shortcut is discoverable from the relevant input-capture UI.

### DEC-476 — Focus transitions between guest and Editor

**Accepted — Predictable focus ownership.**

Focusing the guest display routes input to the guest, while clicking or otherwise moving focus to an Editor control returns input handling to the Editor. Focus transitions must not leave keyboard or pointer input trapped in an unexpected state. The Editor avoids stealing focus when sessions start.

### DEC-477 — Touch interaction and guest display scaling

**Accepted — Support touch interaction and scale the view without silently changing guest resolution.**

The integrated QEMU view supports touch interaction through the available QEMU input capabilities. Its displayed image adapts to the panel's available space while preserving the guest's configured resolution by default. Changing the guest's actual display resolution remains an explicit guest or developer-controlled operation.


### DEC-478 — QEMU as a first-class Editor subsystem

**Accepted — Integrate QEMU throughout the Editor workflow.**

QEMU is treated as a first-class subsystem of Hydrogen Editor rather than as an unrelated external application launched by a button. Its configuration, execution lifecycle, display, input, status, and diagnostics are integrated into the Editor's existing workspace and shared services. This is an integration decision; it does not require replacing or rewriting QEMU.

### DEC-479 — QEMU execution-engine boundary

**Accepted — Retain QEMU as a separately maintained execution engine.**

QEMU remains the underlying emulation and virtualization engine, maintained and versioned according to its own project and compatibility requirements. Hydrogen Editor integrates and manages it as part of the bundled Hydrogen development experience, but does not attempt to compile the entire QEMU engine into the WPF Editor or fork its implementation merely to achieve UI integration.

### DEC-480 — Native QEMU control interface

**Accepted — Use QEMU's supported control interfaces.**

Hydrogen Editor communicates with QEMU through its supported control mechanisms, including QMP where appropriate, to coordinate machine state and supported operations. The Editor should use native QEMU capabilities instead of implementing a parallel emulator-control layer. Unsupported operations are reported clearly rather than simulated by the Editor.

### DEC-481 — Integrated guest-display hosting

**Accepted — Host the guest display inside the Editor through a suitable supported display integration interface.**

The guest display is presented within the Editor's dockable workspace by using a suitable QEMU-supported display integration mechanism. The implementation should preserve QEMU's native rendering and input capabilities as directly as practical, while adapting presentation to the Editor panel. The specific display transport or hosting technology is an implementation choice to be validated against the supported QEMU and Windows versions; this decision does not prematurely mandate an unverified mechanism.

### DEC-482 — Unified QEMU user-facing workflow

**Accepted — No separate QEMU application window in the normal workflow.**

For the normal development workflow, users configure, start, interact with, and manage QEMU from Hydrogen Editor. The Editor owns the user-facing workflow and does not require developers to operate a separate QEMU application window or manually manage emulator processes. Existing detachable-view behavior remains available where already supported, but it does not replace the integrated default.


### DEC-483 — Bundled QEMU availability

**Accepted — Include a supported QEMU build with Hydrogen.**

Hydrogen's unified installation includes a supported QEMU build so the integrated emulator workflow is available without requiring users to locate and install QEMU separately. The bundled build is treated as an owned product component and is covered by the existing installation integrity, repair, and update model.

### DEC-484 — QEMU version and capability validation

**Accepted — Validate the available QEMU build before use.**

Hydrogen Editor identifies the QEMU executable and version it is about to use and checks that it is compatible with the Editor's supported integration requirements. Where version strings alone are insufficient, the Editor validates the required capabilities through supported mechanisms. Missing or incompatible capabilities produce actionable diagnostics before an affected workflow is started.

### DEC-485 — QEMU configuration and executable separation

**Accepted — Keep user configuration separate from bundled executable files.**

QEMU executable files and other product-owned runtime components remain separate from user-owned QEMU configuration, machine settings, and framework-specific overrides. Updating, repairing, or replacing the bundled QEMU component must not overwrite user configuration as a side effect.

### DEC-486 — Alternative QEMU executable selection

**Accepted — Allow an explicit alternative QEMU installation.**

Developers may explicitly configure an alternative compatible QEMU installation for development, testing, or troubleshooting. The Editor makes the selected executable and detected version visible, validates its compatibility, and applies the existing project trust and external-execution rules. The bundled supported build remains the default; the Editor does not silently switch installations.

### DEC-487 — QEMU component failure handling

**Accepted — Report component failures through existing diagnostics and repair workflows.**

If the bundled QEMU component is missing, damaged, inaccessible, or incompatible, Hydrogen Editor reports the specific problem through its shared diagnostics infrastructure and directs the user to the existing product repair or configuration workflow where appropriate. A QEMU component failure must not prevent unrelated Editor functionality, such as editing source files or inspecting projects, from remaining available.


### DEC-488 — Initial QEMU display integration prototype

**Accepted — Prototype VNC as the first low-complexity embedded display candidate.**

Hydrogen Editor initially evaluates QEMU's VNC display backend for hosting the guest display inside the WPF workspace. This is a prototype direction, not a permanent commitment to VNC as the final transport. The purpose is to establish a working embedded display with minimal custom rendering infrastructure before adopting a more complex integration.

### DEC-489 — Reuse an existing WPF-compatible VNC viewer

**Accepted — Prefer an existing maintained viewer implementation over a custom VNC stack.**

The prototype should evaluate an existing .NET/WPF-compatible VNC viewer or control and reuse it where its maintenance status, licensing, compatibility, and required capabilities are suitable. Hydrogen should not implement a VNC protocol stack or framebuffer decoder from scratch merely to host QEMU's display. Any selected dependency must be reviewed and included in the unified Hydrogen dependency and distribution model.

### DEC-490 — Preserve the QEMU control boundary

**Accepted — Keep display transport separate from QEMU machine control.**

The VNC connection is responsible for guest display presentation and supported guest input forwarding. QEMU machine lifecycle and control operations continue through the established QEMU process/session manager and supported control interface, including QMP where appropriate. The display viewer must not become a second owner of the emulator process or session lifecycle.

### DEC-491 — Defer custom GPU-sharing integration

**Accepted — Do not introduce D3D11 shared-texture or D-Bus rendering infrastructure unless testing demonstrates a need.**

The initial implementation avoids custom shared-texture presentation, keyed-mutex synchronization, and a dedicated native rendering host. These more complex mechanisms may be reconsidered only if measured display latency, frame rate, CPU usage, input responsiveness, or other concrete requirements show that the simpler approach is insufficient.

### DEC-492 — Validate the embedded-display prototype before finalizing the transport

**Accepted — Test the complete Editor interaction before treating VNC as the production solution.**

The prototype must be evaluated in the supported Windows and bundled-QEMU environment for display correctness, resizing and aspect-ratio preservation, keyboard and pointer input, touch behavior where supported, QEMU's input-release shortcut, focus transitions, session shutdown/reconnection, and practical performance. Dependency licensing and redistribution requirements must also be checked. Any blocking limitation is recorded before the final display transport is selected; the Editor's established session-management and diagnostics architecture remains unchanged.


### DEC-493 — Shared VNC display component

**Accepted — Implement the VNC viewer as a reusable shared Editor UI component.**

The VNC viewer is implemented as a reusable WPF-compatible display component within Hydrogen Editor's shared UI architecture. The QEMU panel hosts and configures this component but does not contain its protocol, framebuffer, or input implementation. This keeps display presentation reusable and prevents QEMU-specific UI from duplicating common display behavior.

### DEC-494 — Initial VNC viewer dependency candidate

**Accepted — Evaluate Lemutec RemoteViewing WPF as the initial implementation candidate.**

The prototype evaluates the existing Lemutec RemoteViewing WPF control as its initial VNC viewer implementation, subject to validation of its current maintenance status, API suitability, licensing, redistribution terms, and compatibility with Hydrogen's supported .NET/Windows targets. The package is not treated as an irreversible dependency until the prototype review is complete. Hydrogen does not implement a VNC protocol stack or framebuffer decoder from scratch unless the candidate proves unsuitable and no appropriate maintained alternative is available.

### DEC-495 — VNC endpoint discovery

**Accepted — Discover the active endpoint through QMP rather than hardcoding a port.**

The Editor obtains the active QEMU VNC endpoint through QEMU's supported management interface, using the available query capability such as `query-vnc`. The implementation must handle unavailable, disabled, or not-yet-ready VNC endpoints as explicit connection states. It must not assume a fixed port or expose the VNC listener externally when a loopback-only connection is sufficient.

### DEC-496 — Display connection and session ownership

**Accepted — Separate display connection lifecycle from QEMU session ownership.**

A shared display connection service manages viewer connection, disconnection, and display-specific state. The centralized run-session manager remains the sole owner of the QEMU process and machine lifecycle. The VNC viewer and connection service must not independently start, stop, restart, or otherwise take ownership of QEMU. Display connection failures are reported separately from build and emulator process status, and must not incorrectly mark a successfully running QEMU session as failed.

### DEC-497 — Input capability and viewer validation

**Accepted — Validate actual input support and display behavior before final dependency adoption.**

The VNC viewer prototype is tested for keyboard and pointer forwarding, input focus and release behavior, resizing, aspect-ratio preservation, scaling, fullscreen hosting, connection recovery, resource cleanup, and responsiveness under representative guest workloads. Touch behavior is supported only to the extent provided by the selected viewer and QEMU's VNC implementation; Hydrogen must not claim native multitouch support without verified end-to-end capability. Any limitations or required workarounds are documented before the viewer dependency and transport are finalized.
