# Hydrogen Phase 2 — WDLL Architecture Decisions

> Status: Working decision record  
> Scope: Decisions made in the Phase 2 architecture discussion, including the framework lifecycle and the cross-cutting development/debugging tooling discussed alongside WDLLs.  
> Release scope: An accepted architecture direction does not automatically mean the feature is required in Hydrogen 1.0.0b. Explicit release distinctions are recorded below.

## Architecture baseline

- A WDLL driver is one isolated execution unit.
- Each framework/WDLL instance has its own address space and independently managed execution context.
- The kernel is responsible for cleaning up a failed framework.
- Frameworks are treated as frameworks, not as conventional kernel drivers.
- The baseline is one active instance of each framework system-wide. Dependents share that instance; duplicate instances are not created to satisfy separate dependents.
- Framework communication does not imply shared private memory. Communication uses defined interfaces and runtime-mediated mechanisms.

## Decisions

### DEC-23 — Dependency recovery authority

**Accepted: A.** A dependent framework may request recovery of an unavailable dependency through WDLL Runtime. Runtime routes the request through system authorization; the dependent cannot force a restart.

Recovery distinguishes a suspended/stopped framework that can be resumed from a failed framework that needs a clean restart. Dependents receive the outcome. Recovery requests must not create duplicate instances or unbounded restart loops.

### DEC-24 — Single framework instance

**Accepted.** One active instance of each framework is permitted system-wide. Multiple dependents share the same instance. A restart/recovery operation is coordinated around that instance.

### DEC-25 — Framework residency

**Accepted: B, with residency policies added.** Frameworks may become idle rather than unload immediately. The defined states are Active, Resident/Idle, and Unloaded.

The three residency policies are:
- **Temporary:** unload when unused.
- **Cached:** retain while idle, subject to system resource management.
- **Persistent:** remain loaded until explicitly stopped or system shutdown.

### DEC-26 — Residency policy authority

**Accepted: A.** The framework developer declares the residency policy in framework metadata. The policy is read at load time and is not changed by the framework at runtime.

The system retains emergency resource-reclamation authority; Persistent does not mean immortal.

### DEC-27 — Cached framework eviction

**Accepted: B.** Under memory pressure, cached idle frameworks are considered for eviction. Framework Manager requests graceful shutdown first. The framework is unloaded only after safe shutdown and resource release. Any forced termination path must separately establish that it is safe.

An invocation must not be invalidated while it is using the framework. Memory still accessible to hardware must not be reclaimed.

### DEC-28 — Dependency-aware residency

**Accepted: Yes.** A framework remains resident while at least one dependent still requires it. A dependent becoming idle or unloading must not disrupt other dependents. Eviction is eligible only when dependency references reach zero and the normal shutdown requirements are met.

### DEC-29 — Circular dependencies

**Accepted with release split.**
- **Hydrogen 1.0.0b:** detect circular dependencies and reject the affected dependency graph with a clear error.
- **Future versions:** support may be added with defined initialization, shutdown, unloading, and recovery semantics.

### DEC-30 — Framework version and ABI compatibility

**Accepted: B.** Dependencies declare compatible version ranges. Runtime checks version compatibility and whether the required ABI functionality is actually available.

Matching function names alone is insufficient. Calling convention, parameter layout, return contract, and behaviour must be compatible. If the required functionality is absent or incompatible, dependency resolution fails.

### DEC-31 — Missing required dependencies

**Accepted: A, for all versions.** A missing required dependency causes loading to be rejected. Runtime does not automatically download or install dependencies. The failure identifies the missing dependency and its required version/ABI. Installation is handled separately, after which loading can be retried.

### DEC-32 — Optional dependencies

**Accepted.** The framework developer explicitly marks each dependency as required or optional.
- Missing required dependency: loading fails.
- Missing optional dependency: the framework may continue loading.
- The framework is responsible for fallback behaviour.
- An incompatible optional dependency is treated as unavailable; it is not invoked unsafely.

### DEC-33 — Dependency loading order

**Accepted with release split.**
- **Hydrogen 1.0.0b:** sequential dependency loading, respecting dependency order.
- **Future versions:** parallel loading of independent dependencies may be introduced, with Runtime coordinating readiness and initialization.

A parent framework initializes only after its required dependencies are ready. Optional dependency failure does not block initialization when the framework supports the fallback.

### DEC-34 — Rollback after initialization failure

**Accepted: A.** If a framework fails to initialize because a dependency failed, Runtime rolls back dependencies loaded exclusively for that attempt, provided they are no longer needed.

Shared dependencies remain resident while other dependents require them. Cleanup must account for outstanding invocations, mappings, capabilities, and hardware activity before reclaiming resources.

### DEC-35 — Framework initialization order

**Accepted: A.** A framework's own entry point executes only after all required dependencies have successfully initialized. If a required dependency fails, the parent framework's entry point is not called.

### DEC-36 — Initialization return and non-returning code

**Direction recorded; watchdog policy remains open.** Initialization is expected to return a defined `WINOS_STATUS` indicating success or failure. A framework must not report success before initialization is complete.

A framework can nevertheless hang or enter an infinite loop. The discussion did not establish a complete watchdog/preemption policy. Do not claim that the system can guarantee an arbitrary entry point will return. This needs a separate scheduling/execution-control decision; it must not be silently solved by assuming parallel loading.

### DEC-37 — Initialization retry

**Accepted: A.** No automatic retries. This also applies when the failed framework is a required dependency.

If a required dependency fails, the dependent's initialization does not begin. After authorized manual recovery of the dependency, affected dependents can be retried in dependency order. Healthy, unaffected frameworks should not be restarted. Shared dependencies continue to use the single existing instance.

### DEC-38 — Debugging support

**Accepted direction.** WinOS development tooling should support source-level, per-line debugging for frameworks, not only report a general failure. The debugging direction includes:
- source-level breakpoints;
- step over, step into, and step out;
- per-line execution tracking;
- variable inspection where debug information permits;
- call-stack inspection;
- register and memory inspection;
- exception/crash location reporting; and
- identifying the WDLL and isolated execution context being debugged.

Debug builds should retain the required debug information. Release builds should not accidentally include Debug-only diagnostics or synthetic test behaviour. Exact implementation and release scope remain to be specified.

### DEC-39 — QEMU integration in WinOS-Editor

**Accepted: A, bundled integration.** WinOS-Editor manages a QEMU installation and provides VM configuration, while allowing developers to select an existing QEMU installation.

The intended Editor capabilities include QEMU installation/update management, VM profiles, launch/stop/restart, serial output, debugger integration, and build-and-run workflows. OVMF/firmware is managed separately and retains its own licensing requirements.

QEMU remains an independently licensed component. Distribution must comply with QEMU's applicable licenses and notices; this decision does not change WinOS-Base's license.

### DEC-40 — Debugger backend

**Accepted: A.** WinOS-Editor is to provide its own integrated debugging backend and user interface rather than relying on GDB as its primary debugger.

The implementation still needs a concrete design for target control, debug data, and transport. The Editor must not assume every operation can be implemented by simply reading QEMU guest memory.

### DEC-41 — Debugging transport

**Accepted: A.** Use a dedicated debugging communication channel between WinOS-Editor and the running WinOS instance. This is intended to support both QEMU and, eventually, physical hardware.

The protocol, authentication/authorization, message format, target-side implementation, and 1.0.0b scope have not yet been specified.

## Open items to resume

The following are not settled by the decisions above and should be handled before treating the WDLL architecture as complete:

1. WDLL public ABI and framework interface contract: entry points, exports, calling convention, status codes, versioning, and compatibility guarantees.
2. Framework metadata schema: dependency declarations, version ranges, ABI requirements, workload profile, residency policy, and validation rules.
3. Framework invocation and communication semantics: calls, asynchronous work, handles, ownership, cancellation, and error propagation.
4. Initialization, shutdown, suspend/resume, crash, and recovery state machines.
5. Dependency graph validation, reference accounting, and rollback details.
6. Scheduling/preemption and the unresolved non-returning initialization problem.
7. Security boundaries: capabilities, permissions, handle validation, and cross-framework isolation.
8. Debug information format, symbol/source mapping, breakpoint semantics, and debugger protocol.
9. QEMU/OVMF management details and the distinction between architecture support and 1.0.0b implementation scope.
10. Explicit 1.0.0b acceptance criteria for each feature.

## Scope note

The QEMU and debugger decisions are cross-cutting WinOS-Editor/developer-tooling decisions discussed during Phase 2. They do not, by themselves, define the WDLL runtime ABI or prove that the full debugger must ship in Hydrogen 1.0.0b.

This file records decisions and open questions; it is not an implementation specification. New decisions should be appended with a decision number, accepted choice, and release-scope note where relevant.
