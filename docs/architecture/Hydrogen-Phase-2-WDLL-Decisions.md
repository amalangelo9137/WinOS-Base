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
6. Scheduling/preemption and initialization timeout enforcement details.
7. Security boundaries: capabilities, permissions, handle validation, and cross-framework isolation.
8. Debug information format, symbol/source mapping, breakpoint semantics, and debugger protocol.
9. QEMU/OVMF management details and the distinction between architecture support and 1.0.0b implementation scope.
10. Explicit 1.0.0b acceptance criteria for each feature.

## Scope note

The QEMU and debugger decisions are cross-cutting WinOS-Editor/developer-tooling decisions discussed during Phase 2. They do not, by themselves, define the WDLL runtime ABI or prove that the full debugger must ship in Hydrogen 1.0.0b.

This file records decisions and open questions; it is not an implementation specification. New decisions should be appended with a decision number, accepted choice, and release-scope note where relevant.


### DEC-42 — WDLL public interface representation

**Accepted: B.** Frameworks expose structured interface tables containing function pointers and interface metadata. Consumers obtain interface tables through WDLL Runtime. Runtime validates interface compatibility before making a table available. A consumer does not receive direct access to the provider's private address space.

### DEC-43 — Interface table versioning

**Accepted: A.** Each interface table has an independent version. A framework may expose multiple interfaces at different versions. Compatibility is evaluated per interface rather than relying only on a framework-wide version.

### DEC-44 — Interface discovery

**Accepted: C.** Hydrogen supports both predeclared imports and dynamic interface lookup:
- Required and optional interfaces may be declared in WDLL metadata and resolved before initialization.
- Frameworks may also request interfaces dynamically through WDLL Runtime.
- A dynamically requested interface may be required or optional. If a required dynamic request cannot be satisfied, the request fails and the framework must handle that failure. An optional request may be unavailable, in which case the framework uses its fallback behaviour.
- A dynamically requested required interface does not automatically become a startup dependency unless it is also declared as one in metadata.

### DEC-45 — Interface table lifetime

**Accepted: A.** Once acquired, an interface table remains valid for the lifetime of the consumer framework. The consumer does not manually release it. Provider shutdown/unloading must not invalidate a table while an active consumer still relies on it. During consumer shutdown, Runtime coordinates dependency cleanup and invalidates the table when it is no longer usable.

### DEC-46 — Interface call execution

**Accepted: A.** Interface calls use direct execution: a call enters the provider framework's isolated execution context, with the Runtime managing the execution-context transition. Ordinary interface calls do not require a message-based request queue.

The interface's callable functions are public entry points only where their declared visibility permits access. Visibility levels are:
- **Private:** accessible only within the defining framework.
- **Restricted Public:** publicly identifiable/discoverable, but callable only by explicitly authorized consumers.
- **Public:** available to other frameworks, subject to compatibility and applicable system permissions.

"Public" does not mean unrestricted access to private memory or bypass of Runtime checks.

### DEC-47 — Concurrent interface calls

**Accepted: A.** Multiple frameworks may call the same provider concurrently. Runtime does not automatically serialize ordinary interface calls. Framework developers are responsible for thread safety and synchronization, including protection of shared mutable state. Runtime and kernel still enforce address-space isolation and safe execution-context management.

### DEC-48 — Interface call failure handling

**Accepted: C.** Runtime returns ordinary interface errors to the caller; it does not automatically restart a provider or retry a call. Framework developers handle recoverable errors. If the provider suffers an execution fault, the kernel remains responsible for isolation and cleanup, and Runtime must prevent further calls into a provider that is no longer operational. Developer-managed recovery does not mean a framework developer is responsible for recovering a crashed execution context.

### DEC-49 — Visibility enforcement

**Accepted: C, refined.** Visibility is declared by the WDLL, interpreted and enforced by WDLL Runtime, and protected by kernel-enforced execution isolation:
- The WDLL contains interface metadata, visibility declarations, and access restrictions.
- WDLL Runtime interprets the metadata, resolves interfaces, and enforces visibility.
- The kernel enforces address-space isolation, execution permissions, and resource boundaries. It does not need to understand framework contents or interpret framework-level function visibility.

Hydrogen Base's kernel therefore remains independent of framework-specific interface semantics. Function naming and discovery conventions do not replace access-control enforcement.

### DEC-50 — Restricted Public permissions

**Accepted: A.** Restricted Public functions use explicit consumer allowlists declared in WDLL metadata. WDLL Runtime checks the requesting framework against the allowlist and denies unauthorized access. An allowlist declaration is not itself proof of requester identity; Runtime must authenticate the requesting framework before evaluating the entry.

### DEC-51 — Allowlist identity

**Accepted in part; publisher identity integration deferred.** A Restricted Public allowlist identifies an authorized consumer by its unique framework identifier. Any additional publisher-identity requirement depends on a higher-level identity/trust service and is outside this Hydrogen Base decision record. The Base Runtime must not invent or independently establish publisher trust.


### DEC-56 — Non-returning initialization timeout

**Accepted: A.** WDLL Runtime applies an initialization timeout. If a framework's initialization exceeds the applicable timeout, Runtime requests termination through the generic execution-termination mechanism provided by the kernel. The kernel does not interpret WDLL initialization rules; it enforces the generic termination operation. A timeout is a wall-clock limit and does not, by itself, prove that the framework has stopped making progress.

### DEC-57 — Initialization timeout configuration

**Accepted: D.** Framework metadata may declare a preferred initialization timeout. WDLL Runtime applies system-defined minimum and maximum bounds and selects/enforces the effective timeout within those bounds. Framework metadata cannot demand an unlimited timeout or override the system's upper bound. Exact defaults, units, and policy configuration remain open.


### DEC-58 — Framework scheduling model

**Accepted: B.** Framework execution uses preemptive scheduling. The execution system may interrupt a running framework and schedule another eligible framework, so a framework cannot retain execution indefinitely merely by refusing to yield cooperatively. Frameworks may still yield voluntarily as an optimization, but correctness and system responsiveness do not depend on cooperative yielding. Scheduling policy, priorities, time-slice rules, and the exact preemption mechanism remain open.


### DEC-59 — Framework scheduling priority source

**Accepted: B.** Framework scheduling priority is declared by the framework developer in WDLL metadata. Runtime uses the declared priority when scheduling the framework. Priority levels, valid ranges, tie-breaking, and whether any system-reserved priority classes are needed remain open.


### DEC-59 — Framework scheduling priority

**Accepted: B.** Scheduling priority is developer-declared in framework metadata and should reflect the framework's type and role. Priority is not one universal value for every framework; the appropriate priority depends on what kind of framework it is. The framework-type taxonomy, permitted priority levels, and validation rules remain open.


### DEC-60 — Runtime priority changes

**Accepted: A.** A framework's scheduling priority is fixed from its metadata when loaded. The framework cannot change its own priority at runtime or request a priority change through WDLL Runtime. Any future system-level policy for changing priorities would require a separate architecture decision.


### DEC-61 — Same-priority scheduling fairness

**Accepted: A.** Runnable frameworks at the same scheduling priority receive equal scheduling time slices under the baseline policy. This provides predictable fairness without developer-defined scheduling weights. Equal time slices do not guarantee equal wall-clock completion times or equal total CPU consumption when frameworks block, yield, or become runnable at different times. The scheduler's quantum length, accounting granularity, and multicore balancing policy remain open.


### DEC-62 — Scheduling quantum policy

**Accepted: C.** WDLL Runtime uses a runtime-adaptive scheduling quantum. The effective time slice may be adjusted according to system workload and scheduling conditions rather than remaining a single fixed duration. The adaptation policy must preserve preemptive scheduling and the equal-time-slice fairness rule among runnable frameworks at the same priority, as defined by DEC-61. Exact adaptation signals, bounds, and tuning parameters remain open.


### DEC-63 — Multicore framework scheduling

**Accepted: C.** WDLL Runtime automatically load-balances runnable frameworks across available CPU cores by default. Framework metadata may optionally declare CPU-affinity constraints for a framework. Runtime must respect valid declared constraints while scheduling within the eligible core set. The exact affinity representation, validation rules, and behaviour when requested cores are unavailable remain open.


### DEC-64 — CPU-affinity enforcement mode

**Accepted: C.** Framework metadata may declare CPU affinity as either:

- **Strict affinity:** the framework may execute only on the declared eligible cores. If none of those cores is currently available, its execution waits until an eligible core becomes available.
- **Preferred affinity:** Runtime attempts to schedule the framework on the declared cores, but may use another available core when necessary to keep execution progressing.

The affinity mode and core set are fixed from metadata when the framework is loaded. Runtime validates the declaration against the system's available CPU topology. Exact metadata encoding and behaviour for invalid or unavailable core identifiers remain open.


### DEC-65 — CPU-affinity scope

**Accepted: C.** Framework metadata declares a framework-wide default CPU-affinity policy. Individual execution threads may additionally declare their own affinity constraints. A thread-level declaration is evaluated together with the framework-wide policy; it must not silently bypass a strict framework-wide restriction. Runtime validates the resulting eligible core set before scheduling. Exact combination rules for conflicting or empty constraints remain open.

### DEC-66 — Conflicting CPU-affinity constraints

**Accepted: C.** WDLL Runtime combines framework-wide and thread-level CPU-affinity constraints by intersecting their eligible core sets. If the intersection is non-empty, the thread is scheduled according to the combined constraints and the applicable affinity mode. If the intersection is empty, Runtime rejects the thread-level affinity declaration and retains the framework-wide default for that thread. The conflict does not, by itself, prevent the entire framework from initializing. Runtime should report the rejected declaration through the applicable diagnostic mechanism. Exact diagnostic codes and metadata encoding remain open.

### DEC-67 — CPU hotplug and affinity

**Accepted: A.** If a CPU core becomes unavailable, a framework using strict affinity may execute only on its remaining declared eligible cores. If no declared eligible core is available, its execution is paused until an eligible core becomes available again. A framework using preferred affinity may be migrated to another available core when its preferred cores are unavailable. Runtime must preserve the framework's declared affinity mode; strict affinity is not silently relaxed during CPU hotplug. Handling of in-flight execution, core reactivation, and topology-change notifications remains to be specified.

### DEC-68 — In-flight execution during CPU removal

**Accepted: C.** The kernel owns CPU hotplug handling and preserves execution safety through generic CPU and execution-context mechanisms. WDLL Runtime does not manage hardware CPU removal or perform low-level execution migration itself. Runtime responds to the resulting generic execution-state and topology notifications, applying the framework's existing affinity policy when deciding whether and where execution may resume. Strict affinity must remain strict; preferred affinity may use another available core. Exact notification contracts and treatment of interrupted operations remain open.

### DEC-69 — CPU reactivation and framework scheduling

**Accepted: C.** When a CPU core comes back online, WDLL Runtime automatically resumes strict-affinity frameworks that were paused because none of their declared eligible cores was available, once an eligible core is available again. Preferred-affinity frameworks that remained runnable are not unnecessarily paused or restarted; the newly available core simply becomes eligible under their preferred-affinity policy during normal scheduling. The kernel remains responsible for generic CPU reactivation and execution-state safety. Exact resume ordering and notification details remain open.

### DEC-70 — CPU affinity across framework dependencies

**Accepted: A.** Each framework enforces its own CPU-affinity policy independently, regardless of dependency relationships. A dependent and its provider may execute on different eligible cores, and a dependency relationship does not implicitly impose affinity inheritance or require compatible core sets. Runtime coordinates interface calls and execution-context transitions while respecting each framework's own affinity constraints. Exact cross-core call and scheduling mechanics remain part of the execution-context design.

### DEC-71 — Interface calls across CPU-affinity domains

**Accepted: C.** When a caller requests an interface call to a provider whose strict CPU-affinity policy excludes the caller's currently executing core, WDLL Runtime schedules the provider-side call on an eligible core and suspends the caller until the synchronous call completes and its result is returned. Runtime must not execute provider code on a core forbidden by the provider's strict affinity policy.

This can add latency compared with an in-context call, particularly for frequent small calls, because execution must be coordinated across cores and the caller waits for completion. The architecture accepts that cost to preserve strict affinity and isolation semantics. Implementations should avoid unnecessary transitions and may use batching or other ABI-compatible optimizations where appropriate, without violating the provider's affinity policy. Exact call transport, wake-up, and scheduling mechanics remain open.

### DEC-72 — Cross-core interface-call optimization and developer ergonomics

**Accepted: C, with a developer-accessibility requirement.** WDLL Runtime may use advanced optimizations where they preserve the defined interface contract, including batching, request coalescing, efficient wake-ups, reduced context-switch overhead, and asynchronous execution when an interface explicitly supports asynchronous semantics. Optimizations must respect provider and caller CPU-affinity policies, isolation boundaries, and the observable behaviour promised by the interface.

The framework development model must remain approachable to developers with basic C++ knowledge. Common interface calls and ordinary framework tasks should have straightforward APIs and safe, sensible defaults; developers should not need to understand scheduler internals, cross-core transitions, batching, or low-level synchronization to write a conventional framework. Advanced controls may be exposed as optional facilities for developers who need them, with clear documentation and debugging support. The exact API design, language bindings, and division between simple and advanced interfaces remain open.

### DEC-73 — Framework development API and language interoperability

**Accepted: C, with assembly interoperability.** The WDLL Runtime exposes a stable C ABI as the foundational framework interface. A beginner-friendly C++ wrapper is provided on top, using familiar C++ patterns while preserving the underlying ABI contract.

Assembly-language frameworks and components are also permitted to interact with the Runtime through the documented ABI directly. Assembly callers must follow the target architecture's defined calling convention, parameter and return-value layout, stack alignment, register-preservation rules, and any required transition/entry contract. Runtime services should not require assembly developers to use the C++ wrapper. Architecture-specific assembly details and supported toolchain/linker formats remain to be specified. The C ABI remains the interoperability boundary; C++ convenience features do not become mandatory runtime ABI requirements.

### DEC-74 — Assembly support scope

**Accepted: C.** Assembly may be used both for individual functions or components within a C/C++ framework and for complete standalone frameworks. Both forms use the documented C ABI as the interoperability boundary. Standalone assembly frameworks must satisfy the same framework lifecycle, isolation, metadata, dependency, and Runtime contracts as frameworks written in other languages. Architecture-specific entry, calling-convention, object-format, and toolchain requirements remain to be specified.

### DEC-75 — Future language and toolchain support

**Accepted: C.** Any programming language may be used to implement a framework if its toolchain can produce code that conforms to the documented WDLL ABI and framework contracts. Optional official language bindings, libraries, and toolchain support may be provided to make framework development easier. The kernel and WDLL Runtime do not need to understand each source language; language-specific conveniences belong in bindings and development tooling above the stable ABI. Requirements for runtime-managed languages, foreign-function interfaces, exception handling, and language-specific startup/shutdown support remain open.

### DEC-76 — Managed-language runtime placement

**Accepted: C.** A framework may bring its own language runtime and associated memory-management or garbage-collection services. Optional shared language-runtime services may also be provided through frameworks, allowing compatible consumers to reuse a runtime where its ABI, version, isolation, and lifecycle contracts permit. Hydrogen Base does not provide a universal managed-language runtime as a kernel responsibility. Runtime sharing must not bypass framework isolation or create implicit compatibility assumptions. Exact runtime-provider interfaces, version compatibility, process-wide versus per-framework runtime instances, and garbage-collection coordination remain open.

## DEC-77 — Managed heap and garbage-collector isolation

**Decision: A — One isolated managed heap and one garbage-collector instance per framework.**

When a framework uses a managed language runtime, its managed objects belong to that framework's own heap, and its garbage collector manages only that heap. Frameworks may use the same runtime implementation or compatible runtime services, but this does not imply a shared managed heap.

Garbage collection is a runtime operation performed during framework execution, not a post-compilation step. Compilation may emit metadata or code that supports runtime memory management, but it does not perform the framework's ordinary runtime collection.

This preserves framework memory isolation and prevents one framework's collector from reclaiming or manipulating another framework's managed objects.

### DEC-78 — Managed garbage-collection strategy

**Accepted: A.** The managed language runtime associated with each framework chooses and implements its own garbage-collection strategy, such as stop-the-world, concurrent, or incremental collection, according to the language and runtime's capabilities. Hydrogen does not prescribe a universal GC algorithm. Hydrogen continues to enforce framework isolation and applicable resource boundaries. This decision concerns the language runtime's GC, not the WDLL Runtime's scheduling or execution responsibilities.

### DEC-79 — Managed-heap memory limits

**Accepted: C.** Managed-heap limits use a hybrid policy. A framework may declare a preferred managed-heap budget, while Hydrogen establishes system-enforced limits that bound the effective budget. The managed heap is distinct from the framework's total memory consumption: the framework-wide memory limit also covers other memory use, such as native allocations, thread stacks, runtime metadata, and mappings. The managed heap must remain within the framework-wide memory boundary. Exact metadata fields, units, defaults, and limit-adjustment rules remain open.

### DEC-80 — Allocation when the managed-heap budget is reached

**Accepted: C.** When the managed-heap budget is reached, the language runtime first attempts garbage collection. If allocation still cannot proceed, the runtime may request additional managed-heap capacity through WDLL Runtime. The request is subject to the framework's effective limits and system resource availability. This request does not authorize exceeding the framework-wide memory limit.

### DEC-81 — Managed-heap expansion policy

**Accepted: A.** WDLL Runtime may automatically grant a managed-heap expansion request when resources are available and the request remains within the applicable system-enforced and framework-wide memory limits. The managed heap must never exceed the framework's overall memory boundary. No separate approval is required for an ordinary expansion that satisfies these constraints.

### DEC-82 — Allocation at the framework-wide memory limit

**Accepted: B, then A.** When the framework reaches its framework-wide memory limit, the system first requests resource reclamation from the framework. If reclamation does not make sufficient capacity available, the new allocation is rejected. Existing valid allocations remain valid; reaching the limit does not by itself invalidate or discard them. The framework-wide memory limit must never be exceeded.

### DEC-83 — Framework resource-reclamation mechanisms

**Accepted: C.** Resource reclamation combines automatic runtime-managed reclamation with optional developer-defined reclamation callbacks. The language runtime may perform its normal memory-management work, while framework developers may register callbacks to release expendable resources such as caches or other reclaimable framework-owned resources. Callback execution remains subject to framework isolation and memory limits. Exact callback registration, resource classification, and reporting interfaces remain open.

### DEC-84 — Reclamation callback execution modes

**Accepted: C.** Reclamation callbacks may use either synchronous or asynchronous execution, depending on the reclamation request and the callback's declared contract. Synchronous callbacks support reclamation that must complete before the requesting allocation or operation can proceed. Asynchronous callbacks support reclamation work that can proceed while ordinary framework execution continues. Runtime coordinates both modes without bypassing isolation or memory limits. Exact callback API and completion semantics remain open.

### DEC-85 — Reclamation callback timeout

**Accepted: C.** Reclamation callbacks are subject to configurable timeouts. If a callback exceeds its effective timeout, Runtime cancels the callback and treats that reclamation attempt as unsuccessful. Cancellation must be implemented through a safe, defined mechanism; Runtime must not assume that arbitrary code can be interrupted at any instruction without consequences. The framework remains subject to its existing memory limits after an unsuccessful reclamation attempt.

### DEC-86 — Reclamation callback timeout configuration

**Accepted: A.** Framework metadata may declare a preferred reclamation callback timeout. Hydrogen applies system-enforced minimum and maximum bounds, and Runtime determines the effective timeout within those bounds. A framework cannot disable timeout enforcement or select a value outside the permitted system range. Exact units, defaults, and bound values remain open.

### DEC-87 — Ordering multiple reclamation callbacks

**Accepted: C.** Framework developers may assign priorities to registered reclamation callbacks. Runtime executes callbacks in priority order and may stop once sufficient memory has been reclaimed. This provides a predictable way to release less essential resources before more valuable ones. Exact priority representation, tie-breaking, and behaviour when a callback fails or times out remain open.

### DEC-88 — Handling individual reclamation callback failures

**Accepted: C.** If a reclamation callback fails, Runtime records the failure and continues with the remaining callbacks in priority order. After the eligible callbacks have been attempted, Runtime reports the overall reclamation result, including whether sufficient memory was recovered. A single callback failure does not automatically fail the entire reclamation operation or framework.

### DEC-89 — Repeated reclamation callback failures

**Accepted: B.** Runtime tracks repeated failures for each reclamation callback. After a configurable failure threshold is reached, the callback is temporarily suspended to avoid repeatedly spending resources on a callback that is not succeeding. Other callbacks remain available. The suspended callback may become eligible for retry after a cooldown period. Exact thresholds and cooldown policy remain open.

### DEC-90 — Reclamation callback reactivation

**Accepted: C.** Runtime automatically makes a temporarily suspended callback eligible for reactivation after its cooldown period. The framework may also request earlier reactivation. Runtime checks callback eligibility before reactivation, and failure tracking continues after the callback resumes. Exact eligibility checks and reactivation API remain open.

### DEC-91 — Reclamation callback fault isolation

**Accepted: C.** Ordinary callback errors are isolated and reported; they do not by themselves terminate the framework, and other eligible callbacks may continue. An unrecoverable execution fault is handled through the existing framework fault-containment mechanism and may result in framework termination and cleanup. Runtime distinguishes ordinary callback-reported failure from an execution fault.

### DEC-92 — Reclamation callback execution context

**Accepted: C.** Framework developers may choose whether reclamation callbacks execute using normal framework threads or an optional dedicated reclamation execution context managed through Runtime. Runtime provides safe defaults and enforces framework isolation, execution safety, and applicable resource limits. Exact context creation, scheduling, and metadata/API representation remain open.

### DEC-93 — General framework configuration principle

**Accepted: A.** Framework developers have maximum practical control over framework configuration and implementation behaviour, subject to mandatory Hydrogen safety, isolation, execution, and resource boundaries. Hydrogen should expose flexible configuration and APIs rather than dictate implementation details unnecessarily. Runtime provides safe defaults, while mandatory system-enforced boundaries cannot be overridden by framework configuration. The exact set of configurable properties and their interfaces remains defined by subsequent architecture decisions.



### DEC-94 — Framework configuration declaration and access

**Accepted: C — Metadata + Runtime API.** Framework configuration is declared through WDLL metadata and accessed through the WDLL Runtime API. Metadata defines the framework's configuration before loading; the Runtime API provides the framework with access to its configuration during its lifecycle. The API does not create a separate developer-defined configuration system.

### DEC-95 — Configuration mutability

**Accepted: A — Fully immutable configuration.** Once configuration is established before framework loading, its values cannot be modified at runtime. This applies to metadata-defined configuration and values exposed through the Runtime API. The API provides access to configuration but does not provide a mechanism to mutate it.

### DEC-96 — Configuration API access

**Accepted: C — Initialization and execution access.** Frameworks may read their configuration during initialization and throughout normal execution. Configuration remains read-only at all times.

### DEC-97 — Configuration inheritance

**Accepted: A — No inheritance.** Each framework manages its own configuration independently. Parent frameworks do not implicitly pass or impose configuration values on their dependencies. Any necessary exchange of configuration-related information must use explicitly defined framework interfaces rather than implicit configuration inheritance.

### DEC-98 — Configuration validation

**Accepted: A — Load-time configuration validation.** Declared configuration is validated before framework initialization. Invalid configuration prevents the framework from loading. Runtime API calls retain their ordinary argument and contract validation; no separate, continuously running configuration-validation mechanism is required.


### DEC-99 — Framework lifecycle state visibility

**Accepted: D — Build-dependent visibility.** Release builds expose minimal lifecycle visibility, limited to essential operational information such as whether a framework is operational or has failed. Debug builds expose the full lifecycle state and transition details for inspection. Both build types use the same underlying lifecycle model. Additional Debug visibility does not grant additional lifecycle control or permissions.

### DEC-100 — Runtime diagnostic information

**Accepted: B — Build-dependent diagnostics.** Debug builds provide detailed diagnostic information, including relevant failure context, lifecycle state, and execution details. Release builds provide concise error information sufficient to identify the failure and its status. Both build types retain the same underlying error-handling contracts; diagnostic verbosity does not change execution semantics.

### DEC-101 — Debug information availability

**Accepted: B — External debug-symbol files.** Debug information is stored separately from the WDLL binary in external symbol files. WinOS Editor and the debugging infrastructure may load the matching symbol file when needed. Debug symbols do not need to be embedded in the WDLL binary or shipped alongside Release artifacts.

### DEC-102 — Debug-symbol matching

**Accepted: C — Cryptographic hash matching.** The final, unmodified WDLL binary is identified using a SHA-256 hash. The corresponding external debug-symbol file stores that hash. Before using the symbols, the debugger verifies the hash of the target WDLL against the stored value and rejects mismatches. This identifies the exact binary associated with the symbols; it does not establish publisher identity or trust.

### DEC-103 — Debug-symbol storage locations

**Accepted: C — Both supported.** External debug-symbol files may be stored beside their WDLL binary or in a centralized debug-symbol directory managed by WinOS Editor. The Editor supports both layouts and locates the matching symbol file using the binary's SHA-256 identity. The storage location does not change the symbol-matching requirement.

### DEC-104 — Debug-symbol generation

**Accepted: C — Compiler + post-build processing.** The compiler generates the debug information required for source-level debugging. A post-build tool extracts and packages that information into an external symbol file. WinOS Editor automates the workflow. The symbol file is matched to the final WDLL binary using the SHA-256 identity defined in DEC-102.

### DEC-105 — Debug-build optimization

**Accepted: C — Configurable optimization levels.** Debug builds support configurable optimization levels, with a debugging-friendly default. Developers may select higher optimization levels when they need to investigate performance or reproduce optimization-sensitive behaviour. The selected level does not change the mandatory runtime safety guarantees.

### DEC-106 — Runtime checks in Debug builds

**Accepted: C — Hybrid runtime checks.** Mandatory safety and isolation checks remain enabled and cannot be disabled. Additional diagnostic runtime checks are configurable by the developer. Disabling optional diagnostics must not weaken Hydrogen's mandatory safety guarantees.

### DEC-107 — Runtime checks in Release builds

**Accepted: A — Mandatory safety checks only.** Release builds retain all mandatory safety and isolation checks. Diagnostic runtime checks are disabled. Developers cannot override or disable mandatory checks.

### DEC-108 — Runtime logging

**Accepted: B — Standard runtime logging API.** Hydrogen provides a standard logging interface for frameworks, including severity levels, structured log messages, and configurable output. This establishes a common logging contract across frameworks and gives WinOS Editor a consistent foundation for collecting and presenting runtime logs. The concrete API shape and output backends remain implementation details to be specified.

### DEC-109 — Global logging configuration

**Accepted: A — System-wide logging configuration.** Hydrogen controls logging configuration globally. Frameworks use the standard logging API and do not define independent logging configuration overrides.

### DEC-110 — Log retention

**Accepted: C — Configurable retention policy.** Hydrogen provides a configurable system-wide log-retention policy. Log retention and cleanup behaviour are determined by that policy rather than being fixed to temporary or permanent storage.

### DEC-111 — Log output destinations

**Accepted: B — System-managed storage and live diagnostic stream.** The standard logging API supports system-managed log storage and a live diagnostic stream for tools such as WinOS Editor. Storage retention follows DEC-110. Developer-defined output backends are not part of this decision.

### DEC-112 — Log message structure

**Accepted: C — Extended structured log entries.** Each log entry includes standard fields for severity, message, timestamp, framework identifier, and execution/thread context. Developers may also attach optional custom structured fields for framework-specific diagnostic information.

### DEC-113 — Logging execution mode

**Accepted: Configurable synchronous/asynchronous execution.** System configuration selects whether logging operates synchronously or asynchronously. The execution mode is configurable rather than fixed globally to one behaviour. Exact configuration representation and asynchronous queue limits remain to be specified.

### DEC-114 — Settings Database foundation

**Accepted: A — Generic settings registration infrastructure in Hydrogen Base.** Hydrogen Base provides a generic Settings Database foundation and registration mechanism. Components register settings with metadata such as identifier, data type, default value, permitted values or range, and description. Base provides generic retrieval, validation, and runtime-update mechanisms. Mainstream WinOS is responsible for its Settings application and any automatic UI generation; Hydrogen Base does not implement desktop-specific settings or a Settings UI.

### DEC-115 — Settings persistence ownership

**Accepted: C — Persistence is controlled outside Hydrogen Base by mainstream WinOS.** Hydrogen Base provides the settings infrastructure and runtime APIs but does not own settings files or persist settings to disk. The mainstream WinOS Settings application discovers settings, presents them to the user, and saves user changes to disk itself.

### DEC-116 — Runtime setting-change notification

**Accepted: A — Immediate notification.** When a setting is successfully updated through the Settings API, the affected component receives an immediate notification so it can apply the change at runtime. Components do not need to poll the Settings Database periodically.

### DEC-117 — Runtime setting update failure and rollback

**Accepted: Conditional rollback with explicit failure reporting.** If a component cannot apply a setting update, it reports failure and the Settings Database rolls the value back to its previous value. If the Settings Database itself cannot access or complete the update, it reports `APPLY_FAILED` and rolls back the attempted change. Rollback should restore the previous stored value and, where possible, the component's previous effective state. Exact transactional and recovery mechanics remain to be specified.

### DEC-118 — Settings notification scope

**Accepted: A, with explicit component-to-component communication.** A component receives notifications only for settings registered to it; Hydrogen does not broadcast unrelated setting changes system-wide. If one component genuinely needs to know about another component's setting change, the component that owns or receives that change explicitly informs the interested component through their defined communication mechanism. No automatic cross-component settings dependency or broadcast mechanism is required.

### DEC-119 — Runtime-bound settings registration

**Accepted: A — Settings are registered for the lifetime of the owning framework.** A framework's settings become active in the Settings Database when that framework loads and are removed from the active registry when it unloads. Persisted values remain the responsibility of mainstream WinOS, outside Hydrogen Base. When a framework loads, mainstream WinOS makes its saved settings available through the Settings Database; the framework itself retrieves and applies the settings relevant to its behaviour.

### DEC-120 — Defaults when no saved setting exists

**Accepted: A — Use the registered default.** If no saved value exists for a registered setting, the framework uses the default value declared when registering that setting. A missing saved value does not prevent framework initialization.

### DEC-121 — Availability of saved settings during framework loading

**Accepted: A — Make saved settings available before initialization.** When a framework loads, its registered settings and applicable saved values are made available before its initialization entry point runs. The framework itself retrieves and applies its relevant values during its initialization.

### DEC-122 — Failure to apply a saved setting during initialization

**Accepted: B — Continue initialization using defaults for settings that could not be applied.** If the framework cannot apply a saved setting during initialization, it continues initialization using the registered default for that setting. Failure to apply an individual saved setting does not, by itself, fail the framework's initialization.

### DEC-123 — Handling a saved value that cannot be applied

**Accepted: B — Replace the unusable saved value with the registered default.** If a framework cannot apply a saved value, that saved value is replaced with the setting's registered default. Mainstream WinOS remains responsible for persisting the resulting value outside Hydrogen Base.

### DEC-124 — Validation of saved setting values

**Accepted: A — Reject invalid saved values and use the registered default.** The Settings Database validates saved values against the setting's registered data type and permitted values or range. If a saved value is invalid, it is rejected and the registered default is used rather than failing framework initialization.

### DEC-125 — Saved-value compatibility after a setting type change

**Accepted: C, with A as the fallback when migration is unavailable.** Framework-managed migration may be implemented for settings whose registered type or representation changes. If migration is not implemented or cannot handle the saved value, the incompatible value is rejected and replaced with the newly registered default.

### DEC-126 — Unknown saved setting identifiers

**Accepted: A — Ignore unknown saved settings at runtime.** If the saved database contains a setting identifier that no currently loaded framework registers, Hydrogen Base ignores it for the active runtime. It does not delete or modify the persisted entry; persistent-data cleanup remains the responsibility of mainstream WinOS.

### DEC-127 — Framework-qualified setting identifiers

**Accepted: Framework-qualified identifiers.** Setting identifiers are namespaced by their owning framework, for example `frameworka.setting` and `frameworkb.setting`. This prevents collisions between settings registered by different frameworks. Settings categorization in mainstream WinOS is separate from identifier ownership and naming.

### DEC-128 — Settings category metadata

**Accepted: A — Framework-provided category metadata.** A framework may provide category metadata when registering a setting. Mainstream WinOS may use that metadata to organize and present settings in its Settings application, while retaining responsibility for the UI and final presentation. Categories are presentation metadata and do not form part of the setting's unique identifier.

### DEC-129 — Runtime updates to registered settings

**Accepted: B — Frameworks may update their own registered settings at runtime.** A framework may update a setting it owns through the Settings Database API, provided the setting is currently registered and the new value satisfies its registered data type, permitted values, and range constraints. The owning framework is notified and must successfully apply the update. If application fails, the previous value is restored in accordance with DEC-117. Frameworks cannot update settings owned by other frameworks.

### DEC-130 — Runtime changes to setting validation rules

**Accepted: B — Frameworks may change their own setting validation rules at runtime.** A framework may update the validation constraints declared for its registered settings. Hydrogen validates the new rules and ensures the current setting value remains valid. Framework-declared constraints, such as a numeric range or permitted-value list, are authoritative for validation and can also be consumed by higher-level tooling to present appropriate controls. These constraints apply to the registered setting and its updates; they do not automatically constrain unrelated ordinary variables inside the framework.

### DEC-131 — Current value excluded by changed validation rules

**Accepted: B — Clamp the current value to the nearest valid value.** If a framework changes a setting's validation rules and the current value falls outside the new permitted range, Hydrogen clamps the current value to the nearest valid value under the new constraints.

### DEC-132 — Applying a value changed by validation-rule updates

**Accepted: A — Treat the rule change and resulting value change as one transactional update.** If changing validation rules requires clamping the current value, Hydrogen notifies the owning framework and requires it to apply the new value. If application fails, Hydrogen rolls back both the validation-rule change and the value change, preserving the previous effective and registered state in accordance with the transactional behaviour established by DEC-117.

### DEC-133 — Notification of runtime validation-rule changes

**Accepted: A — Automatically notify registered metadata consumers.** When a setting's validation constraints change, Hydrogen notifies registered metadata consumers so they can refresh their view of the setting's current constraints. This allows higher-level tooling, such as the mainstream WinOS Settings UI, to update controls that depend on those constraints. This notification does not transfer UI or persistence responsibility to Hydrogen Base.

### DEC-134 — Supported setting data types

**Accepted: Any variable type.** Hydrogen's Settings Database supports any data type a framework can register, including primitive and custom structured types. The framework provides the necessary type information and validation rules. Hydrogen handles registration, retrieval, updates, and validation without restricting settings to a predefined list of types.

### DEC-135 — Serialization of custom setting types

**Accepted: A — Framework-provided serialization and deserialization.** For custom setting types, the owning framework provides the functions needed to serialize and deserialize its values. Hydrogen does not impose a universal serialization implementation for every custom type.

### DEC-136 — Access to custom-type serialization functions

**Accepted: B — Expose the functions through the Hydrogen Settings API.** Hydrogen exposes the owning framework's serialization and deserialization functions through its Settings API. The higher-level persistence system invokes them through that API; persistence itself remains outside Hydrogen Base.

### DEC-137 — Serialized custom-setting representation

**Accepted: A — Opaque byte sequence.** Hydrogen treats serialized custom-setting data as an opaque byte sequence. Hydrogen handles the data and its size without interpreting its contents or imposing a standardized serialization format. The owning framework defines and understands the format.

### DEC-138 — Serialization failure while saving a setting

**Accepted: Retry once, then report failure and roll back.** If a framework-provided serialization function fails during a save operation, the caller retries the operation once. If the retry also fails, the caller is informed and the attempted save is undone: the previously persisted value is preserved. Partial or invalid serialized data must not replace the previous value.

### DEC-139 — Validation of custom setting types

**Accepted: A — Framework-provided validation function.** For custom setting types, the owning framework provides a validation function through the Hydrogen Settings API. Hydrogen invokes that function when a custom setting value is registered or updated. Hydrogen manages the validation process, while the framework defines what constitutes a valid value for its custom type.

### DEC-140 — Custom setting validation failure

**Accepted: A — Reject the update and preserve the previous value.** If a framework-provided custom validation function rejects a value, Hydrogen rejects the attempted update, preserves the previous valid value, and reports the validation failure to the caller. It does not silently replace the value with the registered default.

### DEC-141 — Custom validation execution context

**Accepted: A — Owning framework's isolated execution context.** A custom setting validation function executes inside the isolated execution context of the framework that provides it. WDLL Runtime manages the execution-context transition, and the function remains subject to the framework's applicable execution and resource limits.

### DEC-142 — Custom validation timeout

**Accepted: A — Bounded timeout.** Custom validation functions execute under a bounded timeout. If the timeout expires, Hydrogen rejects the attempted setting update and reports a timeout failure. Timeout enforcement uses the shared timeout-management foundation established by DEC-143.

### DEC-143 — Central timeout-management service

**Accepted: A — Central Runtime timeout management with operation-specific policies.** Hydrogen Runtime provides a shared timeout-management service rather than implementing unrelated timeout mechanisms for each operation. Individual operations define their applicable timeout requirements and expiration behaviour. The shared service manages timeout tracking and expiration, while operation-specific policies determine the appropriate response. Generic execution termination remains a kernel-provided mechanism where required.

### DEC-144 — Timeout duration configuration

**Accepted: A — Operation-preferred timeout with Runtime bounds.** Each operation may declare its preferred timeout duration. Hydrogen Runtime applies system-defined minimum and maximum bounds and determines the effective timeout. An operation cannot bypass those bounds.

### DEC-145 — Timeout deadline monitoring

**Accepted: A — Shared deadline-monitoring mechanism.** Hydrogen Runtime uses one shared deadline-monitoring mechanism for registered operations. Individual operations do not need to implement their own timeout-monitoring loops.

### DEC-146 — Processing simultaneous expired deadlines

**Accepted: A — Earliest deadline first.** When multiple registered deadlines have expired, the timeout service processes them in deadline order, with the earliest deadline first.

### DEC-147 — Timeout expiration-handler execution

**Accepted: B — Queue handlers for Runtime scheduler execution.** When a deadline expires, the timeout service queues the operation's registered expiration handler for execution by the Runtime scheduler. The deadline-monitoring mechanism does not execute the handler directly, so a slow handler cannot block deadline monitoring.

### DEC-148 — Expiration-handler failure

**Accepted: A — Record failure and defer to operation-specific policy.** If an expiration handler fails, Runtime records the failure and leaves subsequent handling to the operation's own failure policy. The central timeout service does not automatically retry the handler or terminate the owning framework.

### DEC-149 — Cancellation of completed-operation timeouts

**Accepted: A — Automatically cancel and remove the deadline.** When an operation completes successfully before its registered deadline, Runtime automatically cancels and removes that deadline. Completed operations do not remain registered for timeout processing.

### DEC-150 — Cancellation of queued expiration handlers

**Accepted: A — Cancel the queued handler when the operation completes.** If an operation completes successfully after its deadline expires but before its queued expiration handler executes, Runtime cancels the queued handler. Expiration handling is no longer needed for an operation that has already completed.

### DEC-151 — Race between operation completion and timeout handling

**Accepted: A — Runtime synchronizes the competing outcomes.** Runtime synchronizes operation completion and timeout handling so that exactly one outcome wins. The losing path is ignored; framework developers do not need to implement this race handling themselves.

### DEC-152 — Operation completion after timeout wins

**Accepted: A — Reject subsequent normal completion.** Once timeout handling wins, Runtime marks the operation as timed out and prevents subsequent normal completion attempts from being accepted.

### DEC-153 — Cleanup of timed-out operation resources

**Accepted: A — Runtime performs standard operation cleanup.** When an operation times out, Runtime performs standard cleanup of resources registered to that operation. Operation-specific failure handling remains governed by the operation's own failure policy.
### DEC-154 — Deferred cleanup of resources still in use

**Accepted: A — Defer reclamation until safe.** If a timed-out operation owns a resource that is still in use, Runtime defers releasing it, continues tracking it, and reclaims it once it is safe to do so. Timeout does not justify unsafe release.

### DEC-155 — Determining when deferred resources are safe to release

**Accepted: C — Runtime tracking with framework release signals.** Runtime tracks resource usage and ownership. Frameworks may provide explicit release signals where necessary, while Runtime retains final responsibility for determining whether reclamation is safe.

### DEC-156 — Missing framework release signal

**Accepted: C — Bounded waiting followed by Runtime safety checks.** If a framework does not provide an expected release signal, Runtime applies a bounded waiting period. After that period, Runtime uses its own resource-usage and safety checks to determine whether reclamation is possible. The waiting period does not authorize unsafe release.

### DEC-157 — Reclamation remains unsafe after the waiting period

**Accepted: A — Keep cleanup pending.** If reclamation is still unsafe after the waiting period, Runtime keeps the resource allocated, marks cleanup as pending, and retries when resource usage changes. It does not force-release an actively used resource or terminate the owning framework merely because cleanup is pending.

### DEC-158 — Retrying pending resource cleanup

**Accepted: A — Event-driven automatic retry.** Runtime automatically retries pending cleanup when relevant resource-usage or ownership changes indicate that reclamation may now be safe. Framework release notifications may trigger these retries; frameworks are not required to issue separate cleanup requests.



### DEC-159 — Priority among pending cleanup operations

**Accepted: B — Prioritize the greatest expected memory recovery.** When multiple cleanup operations are pending and resources become reclaimable gradually, Runtime prioritizes the operation expected to release the most memory. Reclamation safety always takes precedence; Runtime must not release resources that are still in use.

### DEC-160 — Tie-breaking for equal memory recovery

**Accepted: A — Oldest request first.** When pending cleanup operations are expected to release the same amount of memory, Runtime processes the older request first.

### DEC-161 — Repeated cleanup failures

**Accepted: A — Continue event-driven retries.** Runtime continues retrying pending cleanup whenever relevant resource-usage or ownership changes indicate that reclamation may now be safe. There is no fixed retry-attempt limit. A future extension may introduce progressively longer delays if repeated retries create unnecessary overhead.

### DEC-162 — Pending cleanup across system restart

**Accepted: A — Runtime-only tracking.** Pending cleanup records are not persisted across system restarts. Restart clears the Runtime's pending cleanup tracking; resources are handled through normal initialization in the new runtime session.

### DEC-163 — Cleanup record after successful reclamation

**Accepted: A — Remove the record immediately.** Once reclamation succeeds, Runtime removes the pending cleanup record from active tracking. Diagnostic logging may retain a record of the successful cleanup; the active cleanup queue does not serve as diagnostic history.



### DEC-164 — Default ownership of Runtime-managed resources

**Accepted: A — Framework-instance ownership.** A Runtime-managed resource allocated by a framework belongs to the framework instance that requested it. Ownership lasts until explicit release or framework cleanup; it is not tied to the lifetime of an individual thread or operation.

### DEC-165 — Cross-framework resource access

**Accepted: C — Access through framework interfaces.** Resources remain owned by their framework. Other frameworks access resource-backed functionality through explicitly exposed WDLL interfaces. Hydrogen does not introduce a direct cross-framework resource-sharing mechanism.

### DEC-166 — Revoking access to an exposed interface

**Accepted: A — Immediate revocation with safe in-flight completion.** A framework may revoke access to an exposed interface at any time. Runtime immediately prevents new calls while allowing calls already in progress to finish safely. Resources are not reclaimed while still in use.

### DEC-167 — Active calls after interface revocation

**Accepted: A — Use the existing operation timeout policy.** If an active call does not finish after access is revoked, the existing operation timeout policy handles it. Revocation does not introduce a separate timeout mechanism.

### DEC-168 — Interface discovery after revocation

**Accepted: A — Remove from discovery and retain internal tracking.** Runtime immediately removes a revoked interface from discovery, preventing new consumers from finding or acquiring it. Internal tracking remains until existing calls finish, after which the remaining tracking can be removed.



### DEC-169 — Framework unload with active consumers

**Accepted: B — Revoke interfaces, drain active calls, then unload.** When a framework is requested to unload, Runtime immediately revokes its exposed interfaces and rejects new calls. Calls already in progress are allowed to finish safely. Once all active calls finish, Runtime proceeds with framework cleanup and unload.

### DEC-170 — Active call does not finish during framework unload

**Accepted: A — Apply the existing operation timeout policy.** If an active call does not finish during framework unload, the existing operation timeout policy handles it. Once timeout handling completes and cleanup is safe, Runtime continues unloading the framework. No separate unload timeout is introduced.

### DEC-171 — Multiple active consumers during framework unload

**Accepted: A — Drain all active calls before teardown.** Runtime waits until every active call has finished or timed out before beginning framework teardown. No partial teardown occurs while calls may still be executing.

### DEC-172 — New calls during framework unload

**Accepted: A — Reject all new calls immediately.** Once framework unload begins, Runtime rejects all new interface calls. Existing calls may finish or time out under the established policy; no new work enters the framework during shutdown.

### DEC-173 — Cross-framework calls when multiple frameworks are unloading

**Accepted: A — Independent unload waiting.** Each framework independently waits for its own active calls to finish or time out before unloading. Hydrogen 1.0 does not introduce a global unload coordinator or forced cancellation of cross-framework calls.



### DEC-174 — Optional framework shutdown callback

**Accepted: C — Optional shutdown entry point.** A framework may provide a dedicated shutdown entry point. Runtime invokes it after active calls have finished and before final resource reclamation. Frameworks without a shutdown entry point skip this step; Runtime still performs final cleanup.

### DEC-175 — Shutdown callback timeout

**Accepted: A — Use centralized timeout management.** The shutdown callback uses Hydrogen's existing centralized timeout-management service. Framework metadata may declare a preferred timeout, subject to Runtime-enforced system minimum and maximum bounds.

### DEC-176 — Shutdown callback failure

**Accepted: A — Record failure and continue cleanup.** If the shutdown callback fails, Runtime records the failure in diagnostics and continues the unload process. Runtime performs normal cleanup while preserving the established resource-safety and reclamation rules.

### DEC-177 — Interface access during shutdown callback

**Accepted: A — Revoke all interfaces before shutdown.** All framework interfaces are revoked before the shutdown callback begins. The callback cannot make normal interface calls or receive new consumers; it performs designated cleanup work within its own execution context.

### DEC-178 — Resource allocation during shutdown callback

**Accepted: A — Prohibit new Runtime-managed allocations.** A shutdown callback cannot allocate new Runtime-managed resources. It may release resources it already owns, but cannot increase its resource footprint during shutdown.



### DEC-179 — Shutdown callback execution context

**Accepted: A — Existing framework execution context.** The shutdown callback executes inside the framework's existing isolated execution context, using the same address space and framework resource limits. Runtime manages the execution transition; no separate shutdown environment is introduced.

### DEC-180 — Thread creation during shutdown

**Accepted: A — No new threads.** A shutdown callback cannot create new threads. It executes using the framework's existing execution context without introducing additional threads.

### DEC-181 — Asynchronous shutdown work

**Accepted: A — Synchronous completion.** Shutdown callbacks must complete synchronously. They cannot leave asynchronous or background work running after callback completion. Existing timeout management applies.

### DEC-182 — Settings updates during shutdown

**Accepted: B — Allow updates to the owning framework's settings.** A shutdown callback may update its own registered settings before unloading, subject to the existing Settings Database validation and update rules. It cannot modify another framework's settings.

### DEC-183 — Diagnostic logging during shutdown

**Accepted: A — Standard logging API remains available.** Shutdown callbacks may write diagnostic logs using Hydrogen's standard logging API, including cleanup progress, warnings, errors, and other useful shutdown information.



### DEC-184 — Hardware-facing resources during shutdown

**Accepted: A — Release existing resources through authorized mechanisms.** A shutdown callback may release or clean up hardware-facing resources already owned by its framework, using existing authorized mechanisms. It cannot acquire new hardware access or bypass normal authorization. Runtime retains responsibility for final resource reclamation.

### DEC-185 — Hardware cleanup failure during shutdown

**Accepted: A — Record failure and continue Runtime cleanup.** If hardware cleanup fails, Runtime records the failure in diagnostics and continues framework unloading. Runtime handles remaining cleanup through its normal resource-management mechanisms and does not force-release resources still in use.

### DEC-186 — Explicit shutdown cleanup result

**Accepted: C — Status plus optional diagnostics.** A shutdown callback returns a `WINOS_STATUS` indicating success or failure and may provide optional detailed diagnostic information. Runtime uses the status for lifecycle handling and diagnostics for troubleshooting.

### DEC-187 — Partial shutdown success

**Accepted: B — Binary status with detailed diagnostics.** Shutdown status remains success or failure. Diagnostics describe individual cleanup failures; no separate partial-success status is introduced.

### DEC-188 — Runtime detects unreleased resources after callback success

**Accepted: A — Runtime always performs final cleanup.** Runtime performs final cleanup regardless of the shutdown callback's reported success. Callback success does not guarantee that every resource was released. Runtime independently checks resource ownership and usage, then handles unreleased resources through the established reclamation process.

### DEC-189 — Overall unload result after shutdown callback failure

**Accepted: A — Report successful unload when cleanup completes.** If the shutdown callback reports failure but Runtime successfully completes cleanup and unloads the framework, the overall unload operation reports success. The callback failure remains available in diagnostics; it does not turn a successfully completed unload into an operation failure.

### DEC-190 — Separate shutdown callback and unload results

**Accepted: A — Expose both results independently.** Runtime exposes the overall unload result separately from the shutdown callback's result. The unload result indicates whether the framework was successfully unloaded; the callback result indicates whether the callback completed successfully. Additional failure details remain available through diagnostics.

### DEC-191 — Shutdown callback execution duration

**Accepted: A — Record execution duration.** Runtime records the shutdown callback's execution duration in diagnostics for both successful and failed callbacks. Timeout information remains separately available through the existing timeout-management system.

### DEC-192 — Diagnostics for slow or timed-out shutdown callbacks

**Accepted: A — Record timeout status and available execution diagnostics.** Runtime records whether the callback timed out, its execution duration, and available diagnostic context explaining the failure or delay. This does not introduce a separate performance-monitoring subsystem.

### DEC-193 — Shutdown diagnostics after framework unload

**Accepted: A — Preserve system-managed diagnostic records.** Shutdown diagnostics remain accessible after the framework is unloaded. Runtime preserves them in system-managed diagnostic records so that shutdown history remains available for later troubleshooting.

### DEC-194 — Retention of shutdown diagnostics

**Accepted: A — Follow the system-wide diagnostic log retention policy.** Shutdown diagnostics follow Hydrogen's existing system-wide configurable diagnostic log retention policy (DEC-110). No separate shutdown-specific retention configuration is introduced.

### DEC-195 — Framework identity in shutdown diagnostics

**Accepted: A — Include framework ID and instance identity.** Shutdown diagnostics identify both the framework and the specific framework instance that produced them. This distinguishes separate loads of the same framework, including after earlier instances have been unloaded.

### DEC-196 — Execution context in shutdown diagnostics

**Accepted: A — Include execution/thread context.** Shutdown diagnostics identify the responsible execution context, in addition to framework ID and instance identity. This applies to successful and failed callbacks.

### DEC-197 — Shutdown callback entry point identity

**Accepted: A — Record the executed entry point.** Shutdown diagnostics identify the shutdown callback entry point that executed, alongside the framework, instance and execution-context information.

### DEC-198 — Unique shutdown-operation diagnostic ID

**Accepted: B — Use existing diagnostic context.** Runtime does not assign a separate unique ID to each shutdown operation. Existing framework ID, instance identity, execution context and callback identity provide sufficient correlation without additional identifiers or bookkeeping.

### DEC-199 — Diagnostic storage unavailable during shutdown

**Accepted: A — Diagnostics are best-effort.** If Runtime cannot preserve shutdown diagnostics because diagnostic storage is unavailable, framework unloading and cleanup continue. Diagnostic persistence must not block cleanup or compromise resource safety.

### DEC-200 — Reporting diagnostic-storage failures

**Accepted: A — Report through another available diagnostic channel.** Runtime reports diagnostic-storage failures through any alternative diagnostic channel that remains available. If no alternative channel is available, unloading still proceeds; the storage failure does not block cleanup.

### DEC-201 — Retrying diagnostic storage

**Accepted: A — Retry when storage becomes available.** Runtime retries storing pending diagnostic records when storage becomes available again. Retries run without blocking normal execution or cleanup. Successfully stored records follow the existing diagnostic retention policy.

### DEC-202 — Memory limit for pending diagnostic records

**Accepted: A — System-configured memory limit.** Runtime applies a system-configured memory limit to diagnostic records waiting for storage, preventing unbounded memory consumption during storage outages. Background retries remain non-blocking.

### DEC-203 — Buffer behaviour at the memory limit

**Accepted: B — Preserve older records and discard new incoming records.** When the diagnostic buffer reaches its memory limit, Runtime discards new incoming records while preserving older pending records. The maximum buffer memory is configurable through Hydrogen's Settings Database and may be changed at runtime subject to the existing Settings Database validation and update rules.

### DEC-204 — Reducing the diagnostic buffer limit below current usage

**Accepted: B — Preserve existing records and stop accepting new ones.** If the diagnostic buffer's configured memory limit is reduced below its current usage, Runtime preserves existing pending records and stops accepting new records until usage falls below the new limit. It does not immediately discard existing diagnostic evidence. Runtime warns the user through another available output channel, not through the diagnostic log itself.

### DEC-205 — Diagnostic flush order after storage recovery

**Accepted: A — Flush pending records chronologically.** When diagnostic storage becomes available again, Runtime automatically flushes pending records in chronological order, oldest first. Existing memory limits remain enforced, and flushing does not block normal framework execution.

### DEC-206 — Storage failure during a diagnostic flush

**Accepted: A — Stop flushing and preserve unstored records.** If storage fails again during a flush, Runtime stops flushing immediately. All records not yet successfully stored remain pending; Runtime does not skip ahead to newer records. Automatic flushing resumes when storage becomes available again.

### DEC-207 — Tracking failed diagnostic flush attempts

**Accepted: A — Track retry count and last failure details in all builds.** Runtime tracks failed diagnostic flush attempts in both Debug and Release, including retry count and last failure details. Basic tracking is always enabled; verbose diagnostic detail follows existing Debug/Release diagnostic-verbosity rules.

### DEC-208 — Resetting the diagnostic flush retry counter

**Accepted: A — Reset after all pending records are successfully stored.** Runtime resets the retry counter when the pending diagnostic records have been successfully flushed. The counter therefore represents the current unresolved storage problem rather than lifetime historical failures.

### DEC-209 — Diagnostic buffer allocation strategy

**Accepted: A — Preallocate the configured maximum at startup.** Runtime reserves the configured maximum diagnostic-buffer memory during startup. This provides predictable capacity and avoids allocation delays when diagnostic records arrive. The maximum is controlled through the Settings Database. The tradeoff is that reserved memory remains unavailable for other uses even when the buffer is mostly empty.

### DEC-210 — Fallback when startup buffer reservation fails

**Accepted: B — Fall back to dynamic allocation.** If Runtime cannot reserve the full configured diagnostic-buffer capacity at startup, it falls back to allocating buffer memory dynamically as records arrive. Dynamic allocation remains subject to the configured maximum. Diagnostic buffering stays enabled, and Hydrogen startup continues. If dynamic allocation also fails, incoming records are discarded according to the established full-buffer policy.

### DEC-211 — Returning to preallocated mode after fallback

**Accepted: B — Remain in dynamic mode until restart.** Once Runtime falls back to dynamic allocation because startup reservation failed, it remains in dynamic mode for the rest of that system run. It does not repeatedly attempt to reserve the full buffer during runtime.

### DEC-212 — Dynamic buffer growth when memory becomes available

**Accepted: A — Keep the configured maximum as a hard limit.** Additional available memory does not cause Runtime to increase the diagnostic buffer's configured maximum. Runtime allocates dynamically only as records arrive and only within the configured limit.

### DEC-213 — Dynamic buffer behaviour at its maximum

**Accepted: A — Preserve existing records and discard incoming records.** When the dynamically allocated diagnostic buffer reaches its configured maximum, Runtime preserves existing pending records and discards new incoming records until space becomes available. It does not overwrite older records or disable diagnostic buffering entirely.

### DEC-214 — Tracking discarded diagnostic records

**Accepted: A — Maintain a dropped-record counter.** Runtime maintains a counter for diagnostic records discarded because the pending diagnostic buffer reached its configured memory limit. The counter is exposed through diagnostics so developers can identify diagnostic-history loss.

### DEC-215 — Persisting the dropped-record counter

**Accepted: B — Persist alongside the next successful diagnostic flush.** Runtime persists the pending dropped-record counter alongside the next successful diagnostic-record flush. It does not perform a separate disk write for every discarded record. If storage is unavailable, the pending count remains in memory until persistence succeeds.

### DEC-216 — Resetting the dropped-record counter after persistence

**Accepted: A — Reset after successful persistence.** Runtime resets the pending dropped-record counter only after its value has been successfully persisted. Failed persistence does not reset the counter, preventing loss of unreported counts.

### DEC-217 — Separate lifetime dropped-record total

**Accepted: B — No separate lifetime total.** Runtime maintains only the pending dropped-record counter. It does not introduce a second lifetime-total counter.

### DEC-218 — Pending dropped-record counter during shutdown

**Accepted: A — Best-effort shutdown persistence.** During shutdown, Runtime makes a best-effort attempt to persist the pending dropped-record counter. Shutdown and cleanup must not block waiting for diagnostic persistence. If storage remains unavailable, the counter may be lost when the system stops.

### DEC-219 — Maximum individual diagnostic-record size

**Accepted: B — No separate per-record maximum.** Diagnostic records have no separate system-configured individual size limit. Their allocation remains subject to the total configured diagnostic-buffer memory limit.

### DEC-220 — Partial preservation of diagnostic records

**Accepted: B — Full record or discard.** Runtime either buffers a diagnostic record in full or discards it. It does not preserve a partial record or mark a record as truncated when allocation cannot accommodate the complete record.

### DEC-221 — Warning when diagnostic records are discarded

**Accepted: A — Warn through another available output channel.** When diagnostic records are discarded because the buffer is full, Runtime emits a warning through another available diagnostic output channel. Warning delivery is rate-limited to avoid creating a second diagnostic flood.

### DEC-222 — Rate limiting dropped-record warnings

**Accepted: B — One warning per continuous buffer-full episode.** Runtime emits one warning when a buffer-full episode begins. It does not repeat the warning while records continue to be discarded. Once buffer capacity becomes available and the episode ends, a later buffer-full episode may emit a new warning.

### DEC-223 — Alternative warning channel unavailable

**Accepted: B — Drop the warning.** If no alternative diagnostic output channel is available, Runtime drops the warning. The dropped-record counter remains the mechanism for tracking discarded diagnostic records; Runtime does not add a separate warning-retry queue.

### DEC-224 — Exposure of the dropped-record counter

**Accepted: B — Runtime diagnostics API only.** Runtime exposes the dropped-record counter exclusively through the Runtime diagnostics API. It is not registered as a Settings Database setting because it is diagnostic state, not a user-configurable setting.

### DEC-225 — Diagnostic storage permanently unavailable during a system session

**Accepted: A — Retain pending records in memory and continue operation.** If diagnostic storage is permanently unavailable during the current system session, Runtime keeps pending diagnostic records in memory, subject to the configured buffer limit, and continues normal operation. Diagnostic storage remains best-effort and is not a dependency for Runtime operation.

### DEC-226 — Distinguishing temporary and permanent storage failures

**Accepted: A — Expose the failure state through existing diagnostics.** Runtime distinguishes temporary diagnostic-storage failures from permanent failures and exposes that state through its existing diagnostics. This does not require a separate subsystem.

### DEC-227 — Resource accounting scope

**Accepted: A — Per-framework-instance accounting.** Hydrogen independently tracks resource usage for each framework instance and enforces its applicable per-framework resource limits. This decision does not require a separate system-wide accounting layer.

### DEC-228 — Resources included in framework accounting

**Accepted: C — All Runtime-managed resources.** Framework resource accounting covers all Runtime-managed resources, using resource-appropriate accounting measurements rather than limiting accounting to memory, CPU execution time or thread count.

### DEC-229 — Authority for defining framework resource limits

**Accepted: C — Developer-defined limits with mandatory Hydrogen safety boundaries.** Framework developers define their framework's resource limits. Hydrogen enforces mandatory safety and isolation boundaries, without imposing unnecessary centrally defined resource policies.

### DEC-230 — Runtime modification of framework resource limits

**Accepted: B — Limits are fixed at framework load.** Resource limits are established when a framework instance loads and remain fixed for that instance's lifetime. Updated limits can take effect on a subsequent load.

### DEC-231 — Resource request exceeding a framework limit

**Accepted: A — Reject and return a resource-limit status.** Runtime rejects a resource request that would exceed the framework's applicable limit and returns a resource-limit status. Availability of additional system resources does not override the framework's configured limit.

### DEC-232 — Detail returned for rejected resource requests

**Accepted: A — Return as much relevant detail as possible.** Runtime provides verbose, relevant information for a rejected resource request, including the resource type, requested amount, current usage, configured framework limit, remaining permitted capacity, amount exceeding the limit, accounting unit, framework and instance identity, requesting execution/thread context, request status, failure reason, applicable allocation constraints, and whether reclamation could potentially make the request succeed. Information is limited to what is applicable and authorized for the requesting framework; diagnostics do not expose another framework's private data or unrestricted system internals.

### DEC-233 — Automatic reclamation after a resource-limit rejection

**Accepted: C — Configurable per framework.** Whether Runtime automatically attempts reclamation before rejecting a resource request is configurable per framework. This reuses the existing framework reclamation architecture and preserves developer control.

### DEC-234 — Automatic reclamation configuration location

**Accepted: A — Framework metadata, fixed at load.**

Each framework declares its automatic reclamation policy in its metadata. Runtime reads and validates that configuration during framework loading. The policy remains fixed for the lifetime of the loaded instance; changing it requires a subsequent load. Existing reclamation mechanisms execute the configured policy.

### DEC-235 — Insufficient reclamation result

**Accepted: A — Reject the original resource request and return detailed diagnostics.**

If automatic reclamation cannot free enough resources to satisfy the original request, Hydrogen rejects that request and reports the failure through the established resource diagnostics. The framework remains running; insufficient reclamation does not itself terminate the framework or cause an unbounded retry loop.

### DEC-236 — Reclamation after a previous unsuccessful attempt

**Accepted: A — Each later resource request may independently trigger reclamation.**

A failed reclamation attempt does not permanently disable automatic reclamation for the framework. A later, separate resource request may trigger a new attempt under the framework's configured policy. Existing per-callback failure thresholds and cooldown behavior continue to apply.

### DEC-237 — Partial reclamation

**Accepted: C — Continue through eligible callbacks until the request is satisfiable or reclamation is exhausted.**

When reclamation frees some, but not enough, resources for the original request, Hydrogen retains the successfully reclaimed resources and continues with eligible callbacks. Reclamation stops when the request can be satisfied, all eligible callbacks have been attempted, or an existing timeout or safety boundary stops the operation. Successfully reclaimed resources are not rolled back merely because the original request ultimately fails.

### DEC-238 — Reclamation exceeding the requested amount

**Accepted: A — Keep all successfully reclaimed resources available.**

If reclamation releases more resources than the original request requires, the excess remains available to the system. Hydrogen does not attempt to restore the excess to previous owners; reclamation is a release operation, not a temporary loan.

### DEC-239 — Callback reclamation amount reporting

**Accepted: C — Callback reports, Runtime independently validates.**

Reclamation callbacks report the amount of resources they reclaimed. Runtime independently validates reported amounts against its own resource accounting; callback-reported values are not authoritative.

### DEC-240 — Mismatch between callback report and Runtime accounting

**Accepted: A — Runtime accounting wins; record the discrepancy and continue.**

When a callback's reported amount differs from Runtime's accounting, Runtime uses its own measured value, records the discrepancy in diagnostics, and continues reclamation normally. A mismatch alone does not automatically penalize or terminate the framework.

### DEC-241 — Resource-type reporting by callbacks

**Accepted: C — Report only resource types managed by that callback.**

Each callback reports reclamation amounts only for the resource types it actually manages. Runtime validates each reported amount against its own accounting. Callbacks are not required to report unrelated resource types.

### DEC-242 — Successful callback that reclaims zero resources

**Accepted: A — Treat it as successful and continue if needed.**

A callback that completes successfully but reclaims zero resources is still considered successful. It does not incur a failure penalty or automatic suspension. Runtime may continue to the next eligible callback when additional reclamation is required.

### DEC-243 — Explicit no-resources-available callback result

**Accepted: B — No separate result; successful zero is sufficient.**

The callback API does not define a separate `NO_RESOURCES_AVAILABLE` result. A successful callback reporting zero reclaimed resources communicates the outcome without an additional status.

### DEC-244 — Reclamation callback execution order

**Accepted: A — Developer-defined priority, highest first.**

When multiple reclamation callbacks are eligible, Runtime executes them according to developer-defined priority, highest priority first. This reuses the existing callback-priority mechanism.

### DEC-245 — Ordering callbacks with equal priority

**Accepted: A — Registration order for 1.0; parallel execution as a future extension.**

Callbacks with equal priority execute sequentially in registration order in Hydrogen 1.0. Parallel execution may be introduced in a future extension as an optional capability; it is not required for the 1.0 implementation.

### DEC-246 — Runtime changes to callback priority

**Accepted: A — Priorities fixed at framework load.**

A callback's priority remains fixed for the lifetime of the loaded framework instance. Changing priorities requires reloading the framework.

### DEC-247 — Runtime callback removal

**Accepted: B — Allow removal when the callback is not executing.**

Developers may remove a registered reclamation callback at runtime if it is not currently executing. Removal prevents future execution; an active callback is allowed to complete normally and is not forcibly interrupted.

### DEC-248 — Runtime callback registration

**Accepted: B — Allow registration while running.**

Developers may register new reclamation callbacks while the framework is running. Newly registered callbacks become eligible for subsequent reclamation scheduling; existing registrations and any currently executing callback remain unaffected.

### DEC-249 — Reclamation callback count limit

**Accepted: C — No dedicated callback-count limit.**

Hydrogen does not impose a separate explicit callback-count limit per framework. Existing framework resource limits and mandatory Runtime safety boundaries apply.

### DEC-250 — Callback registration failure

**Accepted: A — Reject registration and preserve existing callbacks.**

If Runtime cannot complete callback registration, it rejects the new registration, returns a detailed error, and leaves all existing registrations untouched. Registration failure does not itself terminate the framework.

### DEC-251 — Atomic callback registration

**Accepted: A — All-or-nothing registration.**

Callback registration is atomic from the API's perspective. If any required registration step fails, the entire attempt is rolled back and no partially registered callback remains. Existing registrations are unaffected.

### DEC-252 — Concurrent callback registration

**Accepted: A — Runtime synchronizes concurrent registration internally.**

Multiple threads may register callbacks concurrently. Runtime synchronizes access to registration state and guarantees consistent, atomic registration without requiring developers to implement their own synchronization.

### DEC-253 — Simultaneous registration and removal

**Accepted: A — Runtime serializes the operations.**

When registration and removal operations target the same callback concurrently, Runtime serializes them in a well-defined order. The operation that takes effect first determines the state observed by the next operation. Registration state remains consistent.

### DEC-254 — Reclamation callback API design

**Accepted: A — Simple function registration with sensible defaults; advanced configuration optional.**

The basic reclamation callback API uses straightforward function registration and sensible defaults. Advanced configuration is available when needed, but is not required for ordinary use.

### DEC-255 — Callback registration API forms

**Accepted: C — Simple registration and optional configuration overload.**

Developers may register a callback directly with a function, using defaults, or use an optional configuration form to customize supported settings such as priority and timeout. The simple form remains the default path.

### DEC-256 — Default callback priority

**Accepted: A — Equal default priority for all callbacks.**

All callbacks receive the same default priority. Registration order resolves ties. Developers may specify a different priority through the advanced API; priorities remain fixed for the loaded framework instance.

### DEC-257 — Default callback timeout

**Accepted: A — Hydrogen system-configured default timeout.**

When no timeout is specified, the callback uses Hydrogen's system-configured default, subject to the existing system minimum and maximum timeout boundaries. Developers do not need to configure timeouts for ordinary callback registration.

### DEC-258 — Default callback execution context

**Accepted: A — Hydrogen selects a safe execution context automatically.**

When the developer does not specify an execution context, Hydrogen automatically selects a safe supported context. Advanced control may be exposed where appropriate, while framework isolation and resource limits remain enforced.

### DEC-259 — Reclamation callback return value

**Accepted: B — Return `WINOS_STATUS`.**

A basic reclamation callback returns `WINOS_STATUS` to indicate whether it completed successfully or encountered an error. Runtime independently measures reclaimed resources through its own accounting; developers do not need to report reclaimed amounts manually.

### DEC-260 — Optional callback diagnostic details

**Accepted: A — Allow optional additional diagnostic information on failure.**

Callbacks may provide additional diagnostic information when they fail. Basic callbacks only need to return `WINOS_STATUS`; supplying extra details is optional.

### DEC-261 — Supplying callback diagnostic details

**Accepted: B — Use the existing diagnostics API.**

Callbacks submit optional diagnostic details through Hydrogen's existing diagnostics API rather than adding diagnostic output parameters to the callback signature.

### DEC-262 — Informational diagnostics from successful callbacks

**Accepted: A — Allow informational diagnostics on success.**

Callbacks may submit informational diagnostics even when they complete successfully, including useful status or non-critical warning information. The existing diagnostics API handles these messages.

### DEC-263 — Callback diagnostic severity

**Accepted: A — Reuse existing Hydrogen severity levels.**

Callback diagnostics use Hydrogen's existing severity levels. No separate callback-specific severity system is introduced.

### DEC-264 — Reclamation callback cancellation

**Accepted: B — Cooperative cancellation.** A developer can request cancellation while a reclamation callback is executing. The callback checks for cancellation and decides when it is safe to stop; Runtime manages cancellation state and timeout enforcement. Forced termination is not used.

### DEC-265 — Cancellation check API

**Accepted: A — Simple cancellation-check function.** Callbacks use a simple function such as `IsCancellationRequested()` to check whether cancellation has been requested. Runtime manages the underlying state; no cancellation token is required in the callback signature.

### DEC-266 — Handling callback cancellation

**Accepted: A — Treat cancellation as callback completion and continue.** Runtime records the callback as cancelled and proceeds to the next eligible reclamation callback. Cancelling one callback does not cancel the entire reclamation operation.

### DEC-267 — Cancellation diagnostics

**Accepted: C — Standard cancellation diagnostics with optional reason.** Runtime records cancellation status, callback identity, and execution context. Developers may optionally provide a cancellation reason through the existing diagnostics API.

### DEC-268 — Cancellation timeout

**Accepted: A — Use the existing callback timeout.** A cancellation request does not start a separate timer. If the callback ignores cancellation and exceeds its existing timeout, Runtime marks it timed out and applies the established timeout and cleanup rules.

### DEC-269 — Diagnostics during cancellation

**Accepted: A — Keep normal diagnostics available.** The callback retains access to the normal diagnostics API until it exits, including while finishing cleanup after cancellation is requested.

### DEC-270 — Reclamation work after cancellation

**Accepted: A — Do not start new reclamation work.** After cancellation is requested, the callback must not begin additional reclamation work. A currently executing safe cleanup step may finish, after which the callback should exit cooperatively.

### DEC-271 — Cancellation checkpoints

**Accepted: A — Developer-controlled checks.** The callback checks `IsCancellationRequested()` before starting each new cleanup step. Runtime maintains the cancellation state; the developer chooses appropriate checkpoints.

### DEC-272 — Callback ignores cancellation

**Accepted: A — Rely on the existing callback timeout.** No additional warning, suspension, or cancellation-specific enforcement mechanism is introduced. The existing callback timeout remains the enforcement boundary.

### DEC-273 — Cancellation result status

**Accepted: A — Distinct cancellation status.** A callback that exits cooperatively after cancellation returns `WINOS_STATUS_CANCELLED`, allowing Runtime to distinguish cancellation from ordinary success. Cancellation is not treated as callback failure, and other eligible callbacks may continue.

### DEC-274 — Cancellation and partial reclamation

**Accepted: A — Keep already-reclaimed resources.** Resources reclaimed before cancellation remain reclaimed. Cancellation prevents further reclamation work; completed cleanup is not rolled back, and Runtime accounting reflects the actual result.

### DEC-275 — Cancellation and callback priority

**Accepted: A — Preserve existing priority order.** If a higher-priority callback is cancelled, Runtime continues with the next eligible callback in the established priority order. Cancellation does not trigger priority recalculation or change equal-priority registration order.

### DEC-276 — Cancellation and reclamation sufficiency

**Accepted: A — Stop when the original request is satisfied.** If enough resources have already been reclaimed, Runtime stops the reclamation operation. Otherwise, it continues with eligible callbacks in priority order.

### DEC-277 — Cancellation scope

**Accepted: A — Current callback execution only.** A cancellation request affects only the currently executing callback. Other callbacks in the reclamation operation remain unaffected and may still execute.

### DEC-278 — Repeated cancellation requests

**Accepted: A — Repeated requests are harmless.** Once cancellation is requested for a callback execution, its cancellation state remains requested. Further requests do not change the state and are harmless.

### DEC-279 — Cancellation before callback execution

**Accepted: A — Skip the callback.** If cancellation is already requested before a callback begins, Runtime skips that callback, records the cancellation, and proceeds to the next eligible callback.

### DEC-280 — Cancellation state isolation

**Accepted: A — Separate state per callback execution.** Each callback execution has independent cancellation state. A cancellation request from an earlier execution cannot affect a later execution.

### DEC-281 — Cancellation after callback completion

**Accepted: A — Ignore late cancellation requests.** Once callback completion has been finalized, a later cancellation request does not change the result or create a separate cancellation event.

### DEC-282 — Who can initiate reclamation?

**Accepted: C — Runtime initiation and framework-requested initiation, with configurable permissions.** Runtime can initiate reclamation when needed. Frameworks may also request Runtime-coordinated execution of their registered reclamation callbacks, subject to developer-configurable permissions. Frameworks can still perform their own cleanup directly.

### DEC-283 — Reclamation callback resource access

**Accepted: A — Own resources only.** Runtime enforces resource ownership. A framework's reclamation callback may release resources owned by its own framework instance, but cannot reclaim another framework's resources. Framework cooperation continues through the established interface mechanism.

### DEC-284 — Reclamation request execution

**Accepted: C — Support both normal and targeted callback invocation.**

A framework reclamation request may invoke the normal reclamation process or target a specific registered callback. Both paths must use the established callback execution safeguards, including authorization, isolation, timeout, cancellation, diagnostics, and resource accounting. Targeted invocation does not bypass those safeguards.

### DEC-285 — Permission for framework-requested reclamation

**Accepted: B — Permission declared in framework metadata.**

Framework metadata declares whether the framework may initiate reclamation requests. The permission is disabled by default. Hydrogen Runtime enforces the declaration; system-wide policy and user-facing permission management remain outside Hydrogen Base.

### DEC-286 — Concurrent reclamation requests

**Accepted: C — Merge compatible requests; otherwise handle them separately.**

When a request arrives while reclamation is already running, Runtime merges it with the active request when their requirements are compatible, avoiding duplicate work. Requests with distinct requirements remain separate and are handled independently. Runtime must preserve each request's completion status and reporting.

### DEC-287 — Reclamation request result

**Accepted: C — Simple status by default, optional detailed result.**

The default result is a straightforward `WINOS_STATUS`. Developers may opt into a detailed result containing useful information such as completion state, reclaimed resource amounts, callback outcomes, and whether the request's requirements were satisfied. This keeps the common API approachable without removing advanced visibility.

### DEC-288 — Cancelling a framework reclamation request

**Accepted: A — Cooperative cancellation.**

A framework may cancel its own pending or active reclamation request. If cancellation occurs during callback execution, the existing cooperative callback-cancellation mechanism applies. Cancellation does not undo resources already reclaimed, and it does not bypass Runtime's normal cleanup and safety rules.

### DEC-289 — Targeted callback identification

**Accepted: C — Support both registration handles and callback names.** Each callback can be targeted using its unique registration handle or registered name.

### DEC-290 — Registration handle lifetime

**Accepted: A — Current framework instance only.** Registration handles remain valid only for the lifetime of their framework instance. Reloading creates new handles.

### DEC-291 — Missing targeted callback

**Accepted: A — Reject the targeted request.** If the requested callback is missing or unavailable, Runtime returns a specific status and does not execute other callbacks.

### DEC-292 — Targeted callback safety rules

**Accepted: A — Reuse all existing rules.** Targeted callbacks use the same timeout, cancellation, execution-context and resource-limit rules as normal reclamation.

### DEC-293 — Insufficient reclamation by targeted callback

**Accepted: A — Stop after the targeted callback.** Runtime reports the callback result and whether the reclamation target was satisfied. It does not automatically continue with normal reclamation.

### DEC-294 — Callback name uniqueness

**Accepted: A — Names must be unique per framework instance.** Runtime rejects registration when another callback in the same framework instance already uses that name.

### DEC-295 — Registration handle reuse

**Accepted: A — Never reuse handles during the same instance.** Each new registration receives a fresh handle, even after an earlier callback is removed.

### DEC-296 — Targeting an executing callback

**Accepted: A — Reject the second request.** If the requested callback is already executing, Runtime returns a busy status and leaves the existing execution unaffected.

**Note:** The user flagged that this behavior had already been covered. Treat this decision as redundant confirmation, not as a new independent architectural requirement; avoid asking the same question again.

### DEC-297 — Concurrent targeted reclamation requests

**Accepted: B — Queue requests sequentially.** Valid targeted requests are accepted and executed one at a time.

### DEC-298 — Targeted reclamation during framework shutdown

**Accepted: B — Allow requests until interfaces are revoked.** Targeted reclamation requests may be accepted during early shutdown, but not after interface revocation begins.

### DEC-299 — Shutdown and accepted reclamation requests

**Accepted: A — Finish accepted requests before the shutdown callback.**

When shutdown begins, Runtime allows reclamation requests already accepted to finish before invoking the shutdown callback. New requests are rejected once unloading begins. Existing operation and callback timeouts continue to apply.

### DEC-300 — Reclamation request deadline start

**Accepted: A — Start the deadline when Runtime accepts the request.**

The request's timeout includes both time spent waiting in a queue and time spent executing callbacks. Queueing does not grant a fresh execution-time budget.

### DEC-301 — Cancellation of merged reclamation requests

**Accepted: A — Cancel only the individual request.**

Cancelling one request in a merged operation does not cancel other participating requests. If every participating request is cancelled, Runtime cooperatively cancels the active callback using the existing cancellation mechanism.

### DEC-302 — Compatibility for merging reclamation requests

**Accepted: C — Merge when the same callback execution can contribute to satisfying both requests.**

Runtime may merge requests when one callback execution can contribute toward satisfying each request. It tracks each request's requirements and completion independently; satisfying one request does not automatically satisfy the others.

### DEC-303 — Completion of merged reclamation requests

**Accepted: B — Continue until all participating requests are satisfied.**

After a merged callback execution, Runtime continues eligible reclamation callbacks in the established priority order while at least one participating request remains unsatisfied. It stops when all participating requests are satisfied, eligible callbacks are exhausted, or an existing timeout or safety boundary is reached.

### DEC-304 — Resources reclaimed before a request joins

**Accepted: B — Count previously reclaimed resources that remain available.**

When a request joins an active reclamation operation, Runtime may count resources already reclaimed by that operation if those resources are still available. Resources that have since been consumed by allocations do not count toward the joining request's requirement.

### DEC-305 — Request deadline expires during a merged operation

**Accepted: A — Remove only the expired request.**

When an individual request's deadline expires, Runtime times out that request without cancelling the shared operation for other participating requests. The operation continues while at least one valid request remains active and existing execution rules permit it.

### DEC-306 — All requests leave during callback execution

**Accepted: A — Request cooperative cancellation.**

If every participating request is cancelled or otherwise no longer active while a callback is executing, Runtime requests cooperative cancellation through the existing callback-cancellation mechanism. The callback may finish its currently executing safe cleanup step before exiting.

### DEC-307 — Results from a merged operation

**Accepted: A — Provide an independent result for every request.**

Each caller receives its own status and, when requested, its own detailed result. Shared execution information remains available through the existing diagnostics mechanisms.

### DEC-308 — Availability of reclaimed resources

**Accepted: B — Return reclaimed resources to the normal shared resource pool.**

Resources released during reclamation become generally available under Hydrogen's normal resource-allocation rules. Reclamation does not reserve resources for the requests that triggered it, and callbacks do not decide allocation ownership.

### DEC-309 — Concurrent independent reclamation operations

**Accepted: A — Run independently and concurrently.**

Runtime may execute incompatible reclamation operations concurrently, subject to framework isolation, execution-context safety, and existing resource limits.

### DEC-310 — Concurrent callbacks within one framework

**Accepted: B — Allow concurrent callbacks.**

Runtime may execute different reclamation callbacks from the same framework instance concurrently, using separate safe execution contexts and enforcing the established isolation and resource-safety rules.

### DEC-311 — Scheduling order for separate pending operations

**Accepted: B — Highest-priority request first.**

Pending reclamation requests may declare a priority, and Runtime schedules higher-priority requests before lower-priority requests. Equal-priority requests use FIFO order.

### DEC-312 — Merging compatible queued requests

**Accepted: B — Allow compatible merging with queued requests.**

A new request may join a compatible reclamation operation that is waiting in the queue, not only one that is already executing. Runtime preserves each request's independent requirements, deadline, cancellation state, and result.

### DEC-313 — Preventing starvation

**Accepted: B — Allow urgent requests to take priority.**

Runtime may schedule urgent reclamation requests ahead of older lower-priority requests. Existing request deadlines remain in force; no separate starvation-prevention mechanism is introduced.

## DEC-314 — Scheduler priority levels

**Decision:** A — Use 8 scheduler priority levels.

**Rationale:** Eight levels provide useful differentiation without making priority selection unnecessarily complex for framework authors.

**Status:** Accepted.

## DEC-315 — Framework priority classification

**Decision:** C — Use named priority categories by default, with optional advanced numeric priorities.

**Rationale:** Named categories keep the ordinary API approachable; numeric priorities remain available for advanced framework authors. Runtime validates numeric values against the system-defined range.

**Status:** Accepted.

## DEC-316 — Starvation prevention

**Decision:** B — Use priority aging.

**Rationale:** Runnable frameworks that wait for service should gradually gain scheduling consideration, preventing lower-priority work from being indefinitely starved by sustained higher-priority activity.

**Status:** Accepted.

## DEC-317 — Scheduling quantum bounds

**Decision:** A — Scheduling quantum bounds are entirely system-defined for Hydrogen 1.0.0b.

**Rationale:** Runtime and the scheduler retain control over quantum policy. Framework metadata does not tune quantum bounds in this baseline.

**Status:** Accepted.

## DEC-318 — CPU affinity representation

**Decision:** C — Expose abstract affinity policies in the ordinary framework API; Runtime resolves them to processors.

**Rationale:** Framework authors should not need to manage logical processor numbering or processor-group details for normal use. Runtime owns processor resolution and enforcement.

**Status:** Accepted.

## DEC-319 — Named priority categories

**Decision:** A — Expose four broad named categories: Background, Normal, Interactive, and Critical.

**Rationale:** Four clear categories provide an approachable default vocabulary while the scheduler retains eight internal priority levels.

**Status:** Accepted.

## DEC-320 — Advanced numeric priority validation

**Decision:** B — Reject framework metadata when an advanced numeric priority is outside the valid range.

**Rationale:** Invalid values should be reported explicitly rather than silently changing the framework's scheduling intent.

**Status:** Accepted.

## DEC-321 — Priority aging behavior

**Decision:** A — Apply a system-defined aging boost after a fixed waiting interval, repeating until the framework receives CPU time.

**Rationale:** This gives waiting work a predictable starvation-prevention path while keeping the timing policy under system control.

**Status:** Accepted.

## DEC-322 — Adaptive scheduling quantum

**Decision:** A — Adapt quantum using system-observed workload and responsiveness, within system-defined minimum and maximum bounds.

**Rationale:** Runtime can tune scheduling behavior without requiring framework authors to provide workload hints or manage timing parameters.

**Status:** Accepted.

## DEC-323 — Abstract CPU affinity policies

**Decision:** B — Expose Default, Performance-oriented, Efficiency-oriented, and Strict placement policies.

**Rationale:** These policies communicate developer intent without exposing processor numbering. Runtime resolves each policy to eligible processors and enforces the previously accepted affinity rules.

**Status:** Accepted.

## DEC-324 — Strict affinity when eligible processors go offline

**Decision:** A — Preserve pending work and resume automatically when an eligible processor returns.

**Rationale:** Temporary processor unavailability should not discard framework work. Runtime retains pending work while the framework is paused under the previously accepted strict-affinity rule.

**Status:** Accepted.

## DEC-325 — CPU topology notifications

**Decision:** B — Provide an optional lifecycle notification callback for CPU availability changes.

**Rationale:** Frameworks that need to react can opt in, while ordinary frameworks remain insulated from processor-topology details. Runtime continues to own CPU hotplug.

**Status:** Accepted.

## DEC-326 — Cross-core framework calls

**Decision:** A — Runtime transparently dispatches cross-core calls to an eligible processor for the provider.

**Rationale:** Framework authors use the normal call interface; Runtime preserves provider affinity and isolation while handling dispatch.

**Status:** Accepted.

## DEC-327 — Cross-core call execution context

**Decision:** A — Execute the provider call in a normal provider-owned execution context, independent of the caller.

**Rationale:** Provider isolation and execution ownership remain intact across processor boundaries.

**Status:** Accepted.

## DEC-328 — Cross-core call timeout

**Decision:** A — Use the provider's declared operation timeout, bounded by Runtime limits.

**Rationale:** Timeout policy follows the provider operation's contract while Runtime retains global safety bounds.

**Status:** Accepted.

## DEC-329 — Shared language-runtime framework ownership

**Decision:** A — Runtime Manager owns one shared runtime instance per compatible runtime version.

**Rationale:** Shared runtime lifecycle is centrally managed, avoiding ownership ambiguity between consumer frameworks.

**Status:** Accepted.

## DEC-330 — Runtime version compatibility

**Decision:** A — A framework declares a compatible runtime version range; Runtime selects an installed compatible provider.

**Rationale:** Version ranges preserve compatibility flexibility while keeping provider selection under Runtime control.

**Status:** Accepted.

## DEC-331 — Managed heap limits

**Decision:** A — Runtime assigns a system-defined managed-heap budget based on available resources and framework class.

**Rationale:** Runtime retains control over memory safety and resource allocation without requiring framework authors to tune budgets.

**Status:** Accepted.

## DEC-332 — Garbage collection under memory pressure

**Decision:** A — Trigger garbage collection, then report allocation failure if the budget remains exhausted.

**Rationale:** The runtime first attempts normal reclamation but does not silently exceed the assigned heap budget.

**Status:** Accepted.

## DEC-333 — Memory reclamation callback contract

**Decision:** A — Return a structured result containing reclaimed amount, status, and optional diagnostic information.

**Rationale:** Structured results let Runtime distinguish successful reclamation, partial results, and failures while retaining useful diagnostics.

**Status:** Accepted.

## DEC-334 — Managed heap accounting

**Decision:** A — Runtime tracks committed and currently used heap memory separately.

**Rationale:** Separate accounting distinguishes reserved/committed capacity from active usage and supports reliable budget enforcement.

**Status:** Accepted.

## DEC-335 — Memory budget exhaustion

**Decision:** A — Return a recoverable allocation error after collection fails to free sufficient space; the framework decides how to handle it.

**Rationale:** Allocation failure is surfaced without imposing an automatic restart or termination policy on every framework.

**Status:** Accepted.

## DEC-336 — Reclamation callback execution

**Decision:** A — Execute the callback in the owning framework's isolated execution context, under Runtime-controlled scheduling.

**Rationale:** The callback remains within its framework's isolation boundary while Runtime controls execution and resource safety.

**Status:** Accepted.

## DEC-337 — Reclamation callback completion

**Decision:** A — Require a valid structured callback result and independently verify reclaimed resources in Runtime.

**Rationale:** Runtime must not rely solely on a framework's claim that resources were reclaimed.

**Status:** Accepted.

## DEC-338 — Reclamation callback failure

**Decision:** A — Fail the individual reclamation request, preserve framework isolation, and defer further action to Runtime's existing failure policy.

**Rationale:** A failed reclamation operation should not automatically imply framework termination; the established failure policy remains authoritative.

**Status:** Accepted.

## DEC-339 — Debugger protocol transport

**Decision:** A — Define a transport-independent debugger protocol, with separate transports for local and QEMU sessions.

**Rationale:** The protocol contract remains stable while transport implementations can vary by execution environment.

**Status:** Accepted.

## DEC-340 — Protocol message framing

**Decision:** A — Use length-prefixed binary messages with a versioned header.

**Rationale:** Explicit message lengths support variable-sized messages and reliable framing across stream transports. Payload schemas remain separately defined and need not all use opaque binary structures.

**Status:** Accepted.

## DEC-341 — Protocol version negotiation

**Decision:** A — Negotiate compatible protocol versions during connection and clearly reject incompatible versions.

**Rationale:** Explicit negotiation makes compatibility behavior predictable and avoids silently assuming that peers understand the same protocol.

**Status:** Accepted.

## DEC-342 — Debugger request identifiers

**Decision:** A — Assign every request a unique session-scoped ID and reference it in the response.

**Rationale:** Request identifiers allow responses to be correlated reliably, including when operations complete asynchronously.

**Status:** Accepted.

## DEC-343 — Debugger error reporting

**Decision:** A — Use standardized error codes with optional human-readable diagnostic details.

**Rationale:** Stable codes support programmatic handling while diagnostic details help developers understand failures.

**Status:** Accepted.


## DEC-344 — Execution context identification
**Decision: A — Runtime-generated session-scoped IDs.**

The debugger identifies individual framework execution contexts using unique IDs generated by Runtime and scoped to the debugging session. Raw memory addresses are not used as public identifiers.

## DEC-345 — Asynchronous debugger operations
**Decision: A — Immediate acknowledgement and asynchronous completion.**

Long-running operations return an immediate acknowledgement. Completion is delivered asynchronously using the original request ID.

## DEC-346 — Debugger request cancellation
**Decision: A — Explicit cancellation for cancellable operations.**

Cancellation is an explicit request referencing the original request ID. Only operations defined as cancellable may be cancelled.

## DEC-347 — Unexpected debugger disconnection
**Decision: A — Safe detach; framework execution continues.**

An unexpected Editor/debugger disconnect safely detaches the debugging session. Framework execution continues unless an explicit debug policy specifies otherwise.

## DEC-348 — Debugger authorization
**Decision: A — Runtime-controlled, scoped capabilities.**

Debugging permissions are granted by Runtime per session and scoped to the frameworks and operations permitted for that session.


## DEC-349 — Source-level debugging information
**Decision: A — Optional standardized compiler-generated debug information.**

WDLL builds may provide standardized debug information generated by the compiler and associated with the WDLL. Source-level debugging is available when suitable debug information is present.

## DEC-350 — Breakpoint persistence
**Decision: A — Editor retains and rebinds source-level breakpoints.**

The Editor retains source-level breakpoints across framework unload/reload and rebinds them when matching debug information becomes available.

## DEC-351 — Variable inspection
**Decision: A — Debug-information-dependent variable inspection.**

The debugger inspects variables where compiler-generated debug information permits it. Values that cannot be reliably inspected are reported as unavailable rather than guessed.

## DEC-352 — Register and memory inspection
**Decision: A — Explicitly authorized, range-validated inspection.**

Register and memory inspection requires explicit authorization. Requested memory address ranges are validated before inspection.

## DEC-353 — Debugger stepping behavior
**Decision: A — Source-level stepping operations.**

The debugger supports Step Into, Step Over and Step Out where debug information and execution state permit.

## DEC-354 — Hardware resource allocation ownership

**Decision: B — Individual frameworks manage their own hardware resource allocations.**

Each framework is responsible for managing the hardware resources allocated to it. This does not remove Runtime's role in enforcing the framework's isolation and the system's resource-safety rules.

## DEC-355 — Hardware resource lease lifetime

**Decision: B — Leases remain valid until framework shutdown.**

A hardware resource lease remains valid for the lifetime of the owning framework instance and is ended as part of framework shutdown. Frameworks do not need to renew leases on a timer.

## DEC-356 — Device removal and active leases

**Decision: A — Runtime notifies the framework and invalidates affected leases.**

When a device becomes unavailable, Runtime notifies the affected framework, safely invalidates leases for that device, and reports that the resource is no longer available. Frameworks must handle the resulting unavailability.

## DEC-357 — Hardware resource revocation

**Decision: A — Cooperative revocation followed by privileged forced revocation when necessary.**

Runtime first requests cooperative release of the affected hardware resources. If the framework does not release them when required, the system may use the more-privileged forced-revocation path, subject to the established safety and isolation rules.

## DEC-358 — Selection between compatible hardware implementations

**Decision: A — Resolve using explicit compatibility and priority metadata; ambiguous choices are presented through mainstream WinOS.**

Hydrogen exposes the compatibility and implementation information needed to identify eligible implementations. Where an unambiguous implementation cannot be selected automatically, the user-facing **Implementation Selector** is presented by mainstream WinOS, not by Hydrogen Base. Hydrogen provides the underlying information and mechanisms; it does not own this higher-level UI.

## DEC-359 — Hardware resource discovery

**Decision: A — Standard Runtime discovery API.**

Runtime provides a standard discovery API through which frameworks can query available hardware resources. Frameworks request the resource information relevant to their needs rather than requiring a complete hardware inventory at initialization.

## DEC-360 — Conflicting hardware resource requests

**Decision: B + C — First valid request wins by default; mainstream WinOS may provide user-facing conflict resolution.**

When an exclusive hardware resource is requested by multiple frameworks, the first valid request is granted by default and later conflicting requests are reported as unavailable. Mainstream WinOS may provide a user-facing mechanism for resolving such conflicts. Hydrogen Base does not own that UI; it provides the underlying resource availability and access information.

## DEC-361 — Sharing hardware resources

**Decision: A — Runtime permits sharing when the hardware supports it.**

Runtime allows concurrent framework access when the hardware resource explicitly supports safe sharing. Resources that do not support concurrent access remain subject to exclusive allocation.

## DEC-362 — Hardware operation validation

**Decision: A — Validate every operation against the active lease and permissions.**

Runtime validates each hardware-resource operation against the framework's active lease and applicable permissions. Acquiring a lease does not bypass validation for later operations.

## DEC-363 — Hardware ownership after framework crash

**Decision: A — Kernel cleanup invalidates ownership; Runtime coordinates safe recovery.**

When a framework crashes, kernel cleanup invalidates its execution and resource ownership. Runtime coordinates safe recovery of the affected hardware resources, respecting device and resource safety requirements before making them available again.

## DEC-364 — Separation from proprietary mainstream WinOS

**Decision: No dedicated Hydrogen-to-WinOS connector or integration layer.**

Hydrogen must not implement a connector, bridge, dedicated communication protocol, or other special integration mechanism whose purpose is to couple Hydrogen Base to proprietary mainstream WinOS. Hydrogen remains independently usable and does not contain WinOS-specific awareness or dependencies. Mainstream WinOS may consume Hydrogen's ordinary documented interfaces as a higher-level product, but any proprietary integration logic belongs entirely within mainstream WinOS and must not become a responsibility or special feature of Hydrogen.

## DEC-365 — Resource reinitialization after recovery

**Decision: A — Make recovered resources available for fresh discovery and acquisition.**

After a hardware resource becomes available again following recovery, Runtime exposes it through normal resource discovery and acquisition. Frameworks do not automatically regain old leases.

## DEC-366 — Device state ownership

**Decision: B — The framework currently owning the device maintains its device state.**

The owning framework is responsible for maintaining the device state relevant to its operation. This follows the framework-owned driver model rather than introducing an additional Runtime-owned device-state layer.

## DEC-367 — Hardware resource initialization

**Decision: B — The framework handles hardware-resource initialization.**

The framework responsible for the device performs its initialization. Hydrogen does not insert Runtime or kernel initialization orchestration between a framework and the device-specific work it owns.

## DEC-368 — Resource cleanup after normal release

**Decision: B — The framework performs cleanup before notifying Runtime.**

The framework performs the cleanup required for its resource before notifying Runtime that it is releasing the resource. Runtime then processes the release and makes the resource available according to the established lease and safety rules. This preserves framework responsibility without bypassing resource ownership enforcement.

## DEC-369 — Hardware resource state persistence

**Decision: A — Active ownership and leases do not survive system restart.**

Hardware resource ownership and leases are recreated after boot. No active ownership state is restored across a restart.

## DEC-370 — Device operation errors

**Decision: Return device operation errors directly to the owning framework.**

The framework decides how to handle an error returned by a device operation.

## DEC-371 — Repeated hardware failures

**Decision: Framework-owned failure handling.**

The framework remains responsible for handling repeated device failures. Hydrogen does not impose an arbitrary failure-count termination policy.

## DEC-372 — Device operation timeouts

**Decision: Return a timeout error to the framework.**

When a hardware operation exceeds its allowed timeout, the framework receives a timeout error. Hydrogen does not automatically retry the operation.

## DEC-373 — Device communication loss

**Decision: Framework-owned communication recovery.**

The framework handles recovery from lost device communication and reports relevant device availability changes.

## DEC-374 — Hardware error representation

**Decision: Standardized error codes with optional diagnostic information.**

Hardware errors use standardized error codes. Additional diagnostic information may be provided when available.

## DEC-375 — Device initialization failure

**Decision: Framework-owned initialization failure handling.**

The framework handles its own device initialization failures. Hydrogen does not automatically retry initialization or terminate the framework solely because initialization failed.

## DEC-376 — Device-specific shutdown

**Decision: The owning framework handles device-specific shutdown.**

The framework that owns a device is responsible for its device-specific shutdown. Hydrogen enforces the existing lifecycle and isolation rules without taking over device-specific shutdown behavior.

## DEC-377 — Multiple devices per framework

**Decision: A framework may manage multiple hardware devices.**

A single framework may manage multiple hardware devices. No artificial one-device-per-framework restriction is imposed.

## DEC-378 — Device-specific configuration

**Decision: Device-specific configuration belongs to the owning framework.**

The owning framework manages its device-specific configuration. Hydrogen does not introduce a separate universal device-configuration layer.

## DEC-379 — Hardware responsibility boundary

**Decision: Device-specific behavior belongs to frameworks.**

Hydrogen provides generic execution, isolation, and resource mechanisms. Device-specific behavior, initialization, configuration, and recovery remain framework responsibilities.

## DEC-380 — Device initialization order

**Decision: Framework-controlled device initialization order.**

A framework chooses the order in which it initializes its devices. Hydrogen does not impose a device initialization sequence.

## DEC-381 — Partial device initialization failure

**Decision: A framework may continue operating when an individual device fails to initialize.**

If one device fails to initialize, the framework may continue operating with its successfully initialized devices. The framework handles the failed device independently.

## DEC-382 — Device availability

**Decision: Framework-owned device readiness and availability reporting.**

Frameworks determine whether their managed devices are ready for their intended operations and report relevant availability changes.

## DEC-383 — Device reinitialization

**Decision: Framework-controlled device reinitialization.**

Frameworks decide when and how to reinitialize their devices after failure or recovery. Hydrogen does not automatically reinitialize devices on their behalf.

## DEC-384 — Framework shutdown with multiple devices

**Decision: Framework-owned shutdown and cleanup of managed devices.**

A framework handles shutdown and cleanup of all its managed devices as part of completing its shutdown lifecycle.
