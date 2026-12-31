# Hydrogen Phase 2 — Architecture Closure

**Status:** Complete architecture proposal — independent review required  
**Scope:** Hydrogen Base Phase 2, including WDLL/runtime architecture and the bundled Hydrogen Editor workflow  
**Implementation status:** Architecture only; this document does not authorize implementation  
**Baseline target:** x86-64, `x86_64-unknown-none-elf`, System V AMD64 ABI  
**Release distinction:** Architecture-wide contracts are separated from the Hydrogen 1.0.0b implementation baseline below.

This document closes the foundational design work left open by WDLL Specification 2.23 and reconciles it with the accepted Phase 2 WDLL and Editor decision records. It is intended to be reviewed independently before implementation.

It does not replace accepted decisions with a new design. Where it makes a choice to close a previously open contract, the choice is identified as a Phase 2 closure rule. If a closure rule conflicts with an earlier accepted decision, the earlier decision must be preserved and this document corrected before approval.

---

## 1. Architecture authority and product boundaries

### 1.1 Product boundaries

- **Hydrogen Base** is the foundational kernel, boot infrastructure, SDK, WDLL runtime infrastructure, and bundled Hydrogen Editor.
- **Hydrogen Editor** is part of the Hydrogen Base product and distribution. It is not a separate standalone product, installer, update channel, or independently versioned dependency bundle.
- **WinOS** is the higher-level operating system product built on Hydrogen Base. WinOS-specific application execution and user-facing system experiences do not become Hydrogen Base responsibilities merely because the Base enables them.
- **WDEXE is not part of the Hydrogen Base Phase 2 implementation.** It is reserved for the higher-level WinOS architecture. Hydrogen drivers and system frameworks are loaded through the Driver Manager and WDLL Runtime; they do not require WDEXE files.
- **QEMU is the separately maintained emulator engine** integrated and managed by Hydrogen Editor. It is not part of the guest OS or the WDLL runtime.

### 1.2 Kernel and framework boundary

Hydrogen contains **no device-specific kernel drivers**.

The kernel may provide generic mechanisms required by device drivers, including:
- address-space and memory-management primitives;
- interrupt routing and generic interrupt dispatch;
- bus and device enumeration primitives;
- resource mapping and arbitration;
- DMA buffer and device-access mediation;
- execution-context, scheduling, and fault-containment mechanisms.

Device-specific behavior belongs in isolated WDLL driver frameworks. The kernel must not contain device-specific probe, control, protocol, or policy implementations.

### 1.3 Responsibility split

| Component | Owns |
|---|---|
| Kernel substrate | Address spaces, memory mapping/protection, generic execution contexts, preemption, fault isolation, termination primitives, interrupt dispatch, resource primitives |
| WDLL Runtime / Framework Manager | WDLL validation, module identity, dependency graph, interface discovery, visibility, framework lifecycle, residency, resource accounting, framework scheduling policy |
| Driver Manager | Device-driver discovery, metadata matching, resource leases, driver start/stop, device-failure coordination |
| Framework WDLL | Its implementation, declared interfaces, framework-owned objects/resources, driver-specific behavior where applicable |
| SDK/toolchain | Canonical ABI declarations, C ABI, C++ convenience layer, metadata generation, layout verification |
| Hydrogen Editor | Project model, compile/link/package orchestration, diagnostics, debugging UI/protocol client, QEMU workflow and run history |
| Higher-level WinOS | Publisher trust/signing policy, user-facing Settings/application experiences, WDEXE invocation model and other higher-level product services |

The WDLL Runtime is a trusted generic system subsystem, not a device driver. Its management policy must remain separated from device-specific driver code. The initial implementation may place the privileged Runtime Manager within the kernel's trusted system layer; that placement must not turn driver implementations or framework policy into device-specific kernel code.

---

## 2. Module and class identity

### 2.1 Stable framework identity

Every WDLL declares a stable 128-bit framework identifier (`framework_id`). The identifier is the machine identity; the display name and publisher label are descriptive metadata and are not identity.

- The identifier is generated when the framework is created and remains stable across implementation releases.
- A framework must not reuse another framework's identifier.
- The Runtime maintains one active instance per `framework_id`, consistent with the accepted single-instance decision.
- A new implementation version does not create a new identity.
- A genuinely separate framework must use a different identifier.
- The identifier does not establish publisher trust or grant permissions.

### 2.2 Canonical class identity

A class identity is the tuple:

`(framework_id, fully_qualified_class_name)`

The fully qualified class name uses case-sensitive ASCII components separated by `::`.

Canonical component grammar:
- first character: `A-Z`, `a-z`, or `_`;
- remaining characters: `A-Z`, `a-z`, `0-9`, or `_`;
- empty components, leading/trailing separators, and alternate separator spellings are invalid;
- the complete encoded name is UTF-8 ASCII and limited to 1024 bytes.

This deliberately defines a portable subset for exported identities. Framework source may use broader language features internally, but an exported class identity must have one canonical representation.

Different WDLLs may use the same namespace or fully qualified class name because the framework identifier is part of the complete identity. Within one framework, duplicate fully qualified class identities are invalid.

### 2.3 Side-by-side versions and resolution

Hydrogen 1.0.0b does not load side-by-side active instances of the same framework identifier.

- The dependency resolver selects one installed implementation satisfying all required dependency and interface constraints.
- If two dependents require incompatible implementations of the same framework identifier, resolution fails with a dependency conflict. Runtime does not silently load duplicate instances.
- Version ranges are used to describe acceptable implementation releases, but version labels alone do not prove ABI compatibility.
- Runtime verifies the actual required interface identifiers, signatures, layouts, and capabilities before making a provider available.
- Replacing an installed implementation requires the existing instance to be safely stopped and unloaded before the replacement is activated.

---

## 3. Canonical WDLL ABI

### 3.1 Baseline ABI

The current target profile is `x86_64-unknown-none-elf` using:
- ELF64, little-endian;
- System V AMD64 calling convention;
- C-compatible cross-WDLL entry points;
- fixed-width integer and canonical primitive representations;
- opaque handles for implementation-owned objects;
- explicit pointer direction, nullability, alignment, byte length, and lifetime;
- fixed-width `WINOS_STATUS` return from every cross-WDLL function.

C++ is supported as an implementation language. A beginner-friendly C++ SDK wrapper sits above the C ABI. C++ exceptions, compiler-specific class layouts, vtables, RTTI representations, standard-library objects, and implicit C++ name mangling must not cross a WDLL boundary. Assembly may call the C ABI directly when it obeys the target ABI.

### 3.2 Canonical types and layout

The existing primitive rules remain normative:
- signed/unsigned fixed-width integers;
- 8-bit boolean: only `0` and `1` are valid;
- IEEE 754 binary32 and binary64;
- target-defined byte order (little-endian for the current target);
- explicit unsigned bitfield storage units of 8, 16, 32, or 64 bits;
- UTF-8 strings represented by pointer plus byte length;
- structures passed by pointer, never by value;
- no variadic cross-WDLL functions.

**Maximum supported alignment is 16 bytes** in the initial ABI profile. Supported explicit alignment values are powers of two from 1 through 16. A type or field requiring greater alignment is not supported in the initial profile and must be rejected by the SDK/build tools rather than silently weakened. Future profiles may raise this limit without changing the current profile.

Extensible structures retain the mandatory 32-bit `struct_size` first field and append-only extension rules already specified in WDLL Specification §7.3. All field offsets, padding, and total size are explicit and verified by tooling.

### 3.3 Parameter direction and output behavior

Every parameter declares `in`, `out`, or `inout`. Existing rules remain:
- callers initialize `inout`;
- pure `out` incoming contents are ignored;
- optional `out` storage is nullable by default;
- required `out` storage is non-null and must be written before success;
- `out` and `inout` contents are undefined on failure unless that specific status explicitly guarantees an output;
- output buffers always have explicit byte capacities and must never be partially written on insufficient capacity;
- null-plus-zero size queries are permitted only when explicitly declared by the interface.

### 3.4 Pointer lifetime and ownership

For the 1.0.0b ABI:
- ordinary pointers are borrowed only for the duration of the call;
- a callee must not retain a borrowed pointer after return;
- raw pointer retention and general cross-module ownership transfer are not supported;
- persistent data must be copied into provider-owned storage or represented by an opaque handle;
- opaque handles are owned and destroyed by the WDLL that creates them;
- handles are valid only for the documented object lifetime and must be validated by the owning interface;
- callback code and callback user data follow their explicit registration lifetime contract and cannot be released until cancellation has prevented new calls and in-flight calls have completed.

A later ABI profile may add registered/pinned retained buffers or explicit ownership-transfer primitives. Such extensions must not weaken the baseline borrowed-pointer rule.

### 3.5 Status codes

`WINOS_STATUS` is an unsigned 32-bit value. `0` is success; nonzero values are non-success results.

- Platform-defined statuses occupy `0x00000001` through `0x3FFFFFFF`.
- Module-defined statuses occupy `0x40000000` through `0x7FFFFFFF`. Their meaning is scoped to the provider framework that returned them; diagnostics therefore record both the status value and originating `framework_id`.
- `0x80000000` through `0xFFFFFFFF` are reserved for future platform use and must not be assigned by modules.
- Unknown nonzero statuses are treated as failure by default. A caller may preserve and report an unknown value but must not assume success.
- The platform registry must assign stable names and meanings to common statuses, including invalid argument, unsupported operation, unavailable interface, incompatible ABI, access denied, resource exhaustion, resource limit, timeout, busy, cancelled, buffer too small, dependency failure, and execution failure.

Module-specific status values do not create a global numeric namespace. Their framework identity is part of their interpretation.

### 3.6 Interface tables

Cross-WDLL APIs are exposed through Runtime-validated interface tables, preserving DEC-42 through DEC-47.

Each interface declares:
- a stable 128-bit `interface_id`;
- an independent interface version;
- an explicit table size;
- named function slots and canonical signatures;
- required capabilities;
- visibility and consumer restrictions;
- concurrency, reentrancy, and callback rules where applicable.

A consumer requests an interface by provider framework identity and interface identity. Runtime validates the required slots and their canonical signatures before returning a table. A consumer cannot access the provider's private address space.

Interface version values are descriptive compatibility metadata, not a substitute for signature validation. A provider may expose multiple interface versions simultaneously. A table remains valid for the consumer's lifetime under the accepted dependency/lifetime rules; provider unload is blocked while consumers still hold a valid dependency reference.

### 3.7 Invocation semantics

Hydrogen Base's baseline invocation is a direct synchronous interface call:
1. caller invokes a validated interface-table function;
2. Runtime validates the caller/provider state and access;
3. Runtime enters the provider's isolated execution context;
4. provider executes under its own scheduling and resource constraints;
5. the canonical status and output parameters are returned to the caller.

Ordinary calls are not automatically serialized. Provider frameworks are responsible for thread safety and synchronization, as already accepted. Runtime preserves isolation and execution-context correctness.

Asynchronous work is exposed explicitly by subsystem interfaces using callbacks or request handles; it is not silently inferred from an ordinary synchronous call. Callback execution context, concurrency, ordering, cancellation, and reentrancy are declared by each interface. Cancellation prevents new callback invocations; in-progress callbacks finish unless a separately specified cooperative cancellation contract applies.

The application-level concept of an Activity and WDEXE-based invocation are outside Hydrogen Base. They belong to higher-level WinOS.

---

## 4. WDLL binary format

### 4.1 Initial executable representation

For the initial x86-64 target, a `.wdll` is an ELF64 `ET_DYN` file itself. There is no outer custom wrapper.

Required ELF identity:
- ELF class: ELF64;
- data encoding: little-endian;
- object type: `ET_DYN`;
- machine: `EM_X86_64`;
- target ABI profile: `x86_64-unknown-none-elf-sysv1`.

The loader must reject an interpreter dependency (`PT_INTERP`), unsupported program-header types, malformed or overlapping load ranges, invalid alignment, unsupported dynamic features, and any executable segment that is writable at runtime.

### 4.2 WinOS metadata note

The WinOS metadata is carried in an ELF note discoverable through the program-header table, not solely through section headers.

Initial note identity:
- note name: the six bytes `WINOS\0`;
- note type: `0x57444C31` (`NT_WINOS_WDLL_V1`);
- note and descriptor alignment: 4 bytes;
- descriptor encoding: deterministic/canonical CBOR;
- metadata schema version: explicit and independent of module and ABI versions.

The descriptor must contain, at minimum:
- framework identifier and display name;
- module implementation version;
- target architecture/platform and ABI profile;
- required runtime/metadata feature level;
- imports, exports, and interface declarations;
- dependency identifiers and compatible version ranges;
- required capabilities;
- residency policy;
- initialization and shutdown entry-point identifiers;
- framework resource limits and supported scheduling metadata;
- optional debug/build identity metadata.

Unknown optional fields may be ignored. Unknown required fields or unsupported required feature bits cause rejection. Duplicate required keys, malformed CBOR, non-canonical encoding, invalid UTF-8, invalid lengths, and out-of-bounds references cause rejection.

The metadata note must be covered by the file's structural validation. It is not a digital signature and does not establish publisher trust.

### 4.3 Supported ELF subset

The 1.0.0b loader supports only the explicitly declared subset:
- loadable `PT_LOAD` segments with valid bounds and alignment;
- `PT_NOTE` for the WinOS metadata note;
- the required dynamic symbol and relocation tables;
- RELA-form dynamic relocations only;
- `R_X86_64_RELATIVE`, `R_X86_64_64`, `R_X86_64_GLOB_DAT`, and `R_X86_64_JUMP_SLOT` where their target and symbol rules are satisfied.

Relocations must be applied only to valid writable relocation targets before final memory protection and before initialization. Unsupported relocation types, text relocations, TLS relocations, IFUNC, COPY relocations, malformed symbol references, and unsupported dynamic-linker features are rejected. Link-time-only relocations must be fully resolved by the toolchain and must not remain as unsupported runtime relocations.

The toolchain must emit a conforming ELF subset. The loader must not attempt best-effort interpretation of unsupported ELF features.

### 4.4 Imports, exports, and symbol resolution

- Exported ABI names are exact, case-sensitive C-compatible symbol names. C++ mangled names are not public ABI names.
- Every externally visible import/export is declared in the WinOS metadata and agrees with the ELF symbol table.
- Internal ELF symbols are not visible to other WDLLs.
- Imports identify the required provider framework/interface and canonical signature. There is no unrestricted process-wide symbol interposition or search-order-dependent binding.
- Runtime resolves each declared import against the selected provider instance and validates the complete canonical interface contract.
- A missing required import fails loading. An unavailable optional import is represented as unavailable and must have a documented fallback.
- A framework's private symbols and address space are never exposed by symbol resolution.

### 4.5 Dependency graph and cycles

Dependencies are resolved before dependent initialization. Hydrogen 1.0.0b loads dependencies sequentially in dependency order. Circular dependency graphs are detected and rejected with a clear diagnostic. Parallel loading of independent dependencies and circular-dependency support are future extensions, not requirements for 1.0.0b.

The resolver must produce a deterministic load order. If multiple valid providers exist for the same framework identity, selection must be deterministic and satisfy all dependent constraints; if no single implementation satisfies all constraints, resolution fails rather than loading side-by-side instances.

---

## 5. Loading, execution, and lifecycle

### 5.1 Loading pipeline

The normative loading sequence is:
1. open the selected local `.wdll` and establish a bounded read-only view;
2. validate ELF headers, program headers, note identity, canonical CBOR, metadata schema, file bounds, alignment, and all referenced ranges;
3. validate target/ABI profile and required feature bits;
4. validate framework identity and reject duplicate active instances;
5. resolve dependencies and declared imports;
6. allocate a new isolated address space and execution context;
7. map segments with temporary permissions required for relocation;
8. apply only supported relocations;
9. resolve validated interface exports/imports;
10. apply final page protections and W^X;
11. establish capability/resource grants from system policy;
12. invoke initialization;
13. publish the framework as Active only after initialization succeeds.

Any failure before Active prevents publication and triggers rollback. Rollback releases only resources acquired exclusively for the failed load; shared dependencies remain while referenced by other active dependents.

### 5.2 Lifecycle states

The Runtime uses these externally meaningful states:

- **Discovered** — candidate metadata is known but not yet accepted.
- **Validated** — file, target, metadata, and policy checks passed.
- **Resolving** — dependencies and interfaces are being resolved.
- **Loading** — address space, mappings, relocations, and context are being established.
- **Initializing** — initialization entry point is executing.
- **Active** — initialization succeeded and new calls are accepted.
- **Resident/Idle** — loaded but currently idle under the declared residency policy.
- **Stopping** — new calls are blocked and shutdown is in progress.
- **Unloaded** — code and resources are safely released.
- **Failed** — framework is unavailable after an execution or lifecycle failure; diagnostics are retained.
- **Quarantined** — resources or mappings cannot yet be safely reclaimed; Runtime prevents new access and preserves the resources required for safety.

Transitions are Runtime-controlled. Framework callbacks may report outcomes but cannot directly change their authoritative lifecycle state.

### 5.3 Initialization and shutdown

Initialization returns `WINOS_STATUS`. Success is reported only after the framework is ready to accept calls. Required dependencies must already be initialized. No automatic initialization retry occurs.

Initialization timeout:
- default preferred timeout: 30 seconds;
- system policy may clamp a framework-declared preferred timeout to 1 second through 300 seconds;
- timeout is enforced by the Runtime using the kernel's generic execution termination primitive;
- timeout diagnostics record elapsed time, framework/instance identity, entry point, and execution context.

Shutdown sequence:
1. Runtime changes state to Stopping and rejects new calls/registrations.
2. Runtime allows already accepted calls and accepted reclamation operations to complete under their existing limits.
3. Runtime cancels callback registrations and prevents new callback invocations.
4. Runtime waits for in-flight callbacks and calls to finish.
5. Runtime invokes the shutdown entry point in the framework's isolated context.
6. Runtime records the callback result and performs independent final resource accounting/cleanup.
7. Runtime invalidates interfaces and releases mappings only after no execution, handle, callback, dependency, or hardware reference can access them.
8. Runtime marks Unloaded when cleanup is complete.

Shutdown timeout uses the same system policy bounds as initialization. A failed shutdown callback does not prevent Runtime cleanup. The callback result and overall unload result are recorded independently.

### 5.4 Force termination and failed cleanup

The Runtime may request the kernel's more-privileged force-termination mechanism only after the kernel can safely stop the framework's execution contexts. Force termination is not equivalent to freeing every resource immediately.

- No new calls may enter a failed/stopping framework.
- The kernel isolates a faulting framework and prevents it from continuing to execute.
- Runtime revokes interfaces and coordinates dependent failure handling.
- Runtime reclaims ordinary framework-owned resources after execution is stopped and references are invalidated.
- Hardware-facing resources are reclaimed only after the device is quiesced and DMA/interrupt references are safe.
- If safe reclamation cannot be established, the framework/device is Quarantined and affected memory/resources remain pinned. Safety takes precedence over reclaiming every byte.
- Runtime does not automatically retry or restart a failed framework. Recovery is an explicit authorized operation and must preserve the single-instance rule.

### 5.5 Residency and unloading

The accepted residency policies remain:
- Temporary — unload when no longer needed;
- Cached — remain resident while idle, eligible for eviction under memory pressure;
- Persistent — remain loaded until explicitly stopped or system shutdown.

A dependency reference, active call, live callback, valid interface table, live handle, or hardware reference blocks unload. Cached eviction requests graceful shutdown first. Cooperative unload requests may be accepted, deferred, or refused; refusal leaves the framework loaded. Hot reload is not part of 1.0.0b.

Pause/resume/restart remain distinct lifecycle requests. They are not aliases for unload. Their 1.0.0b implementation is deferred until the Runtime can preserve object, handle, callback, and dependent validity across those transitions.

---

## 6. Driver architecture

### 6.1 Driver model

A device driver is a WDLL framework with a declared driver role and a Driver interface. It uses the same isolated address space, lifecycle, dependency, ABI, resource accounting, and diagnostics model as other frameworks.

A driver is not loaded into kernel address space and does not receive unrestricted kernel privilege. Device access is mediated through kernel-provided resource and capability interfaces.

### 6.2 Discovery and matching

Generic bus services enumerate devices and provide validated device descriptors. Driver metadata declares supported bus/class and device identity match criteria.

For 1.0.0b:
- matching uses explicit metadata predicates against enumerated device descriptors;
- matching does not execute arbitrary driver code inside the kernel or interrupt context;
- the Driver Manager selects a unique best match using declared match specificity and priority;
- equally ranked conflicting matches are reported as ambiguous and are not resolved by arbitrary load order;
- a driver may perform a controlled probe through the Driver interface after Runtime has established its isolated context and the minimum authorized probe resources.

### 6.3 Registration and resource ownership

The Driver Manager owns registration and device-to-driver assignment. A driver declares the device interfaces and capabilities it requires; declarations are requests, not grants.

- A device is assigned only after the driver passes validation and its probe succeeds.
- Hardware resources are granted as explicit Runtime/kernel-mediated leases.
- Exclusive ownership is the default for mutable device resources. Shared access requires an explicit resource contract.
- The driver may access only resources included in its active lease.
- Leases are revoked during orderly stop or failure cleanup.
- A driver cannot claim another driver's resources or free resources it does not own.

### 6.4 Interrupts, DMA, and failure containment

Device-specific driver code does not execute in a kernel interrupt handler. Generic kernel interrupt infrastructure acknowledges/routes the interrupt and schedules a notification into the driver's isolated execution context according to the driver's declared interface contract.

DMA and hardware access are mediated:
- DMA buffers are allocated and tracked through kernel services;
- the driver receives handles/leases rather than arbitrary physical-memory authority;
- buffers remain pinned while hardware may still access them;
- a device must be quiesced or safely reset before its DMA memory is reclaimed;
- where the platform cannot establish safe DMA isolation or quiescence, the affected device/resources are quarantined rather than unsafely reclaimed.

A driver fault blocks new calls, triggers kernel execution isolation, and causes Driver Manager cleanup. No automatic driver restart occurs.

---

## 7. Trust, permissions, and capabilities

Hydrogen Base does not establish publisher identity or enforce a platform-wide code-signing policy. Those belong to higher-level WinOS.

Hydrogen Base does enforce structural validity and runtime boundaries:
- malformed or unsupported modules are rejected;
- framework identity is validated for uniqueness;
- interfaces and visibility are enforced by WDLL Runtime;
- address spaces, execution permissions, and resource boundaries are enforced by the kernel;
- capability requests are explicit and are not self-granting;
- optional permissions/capabilities are denied by default unless a system policy explicitly grants them;
- device and hardware access requires an explicit grant and resource lease;
- Restricted Public allowlists identify consumer framework IDs but do not establish publisher trust;
- diagnostics must not expose another framework's private memory or unauthorized resource details.

A module's metadata may declare requested capabilities and intended resource limits. The effective grant is determined by system policy and kernel enforcement, not by the module itself. A module must continue to work safely when optional capabilities are unavailable.

---

## 8. Hydrogen Editor architecture

### 8.1 Distribution and shared systems

Hydrogen Editor remains bundled with Hydrogen Base. It uses the existing product installation, repair, version-compatibility, and offline-operation model. There is no separate Editor installer, standalone product mode, independent update channel, or duplicate dependency manager.

Existing accepted Editor architecture remains in force:
- preserve the current overall visual identity;
- Dark, Light, and Windows themes, with Windows theme colors sourced from the actual Windows system palette;
- shared commands, diagnostics, project services, settings, and UI components rather than duplicate implementations;
- touch-first editing and IntelliSense; the Editor must remain usable without a physical keyboard;
- minimal, actionable notifications;
- background work must not block the UI thread; cancellation and resource cleanup use shared Editor services.

### 8.2 Project and build products

The Editor distinguishes framework projects from bootable system/run targets.

- A **framework build** compiles, links, validates, and packages a WDLL according to this specification.
- A **system/run-target build** produces the bootable EFI/kernel/virtual-drive artifact required by the selected target.
- A successful WDLL build is not itself a bootable guest OS and must never be passed directly to QEMU as though it were a boot image.
- Build, emulator launch, and guest runtime statuses remain separate.
- Build opens the Build panel immediately. Failure navigates to actionable diagnostics. Successful build may run automatically only when the user has enabled that behavior and the selected target is bootable.
- The current ELF64 shared-object intermediate is not a finished WDLL. The packager must add and validate the WinOS ELF note and produce the final `.wdll` artifact.

### 8.3 Debug information and debugger

The source-level debugger uses **DWARF v5** debug information for the initial x86-64 toolchain profile.

- Debug builds retain the required source/line, type, variable, and call-frame information.
- The linker emits a stable build identifier. If debug information is stored separately, the sidecar must be matched to the exact WDLL by that build identifier; mismatched debug information is rejected.
- Release artifacts may omit private debug information according to build configuration.
- The debugger supports source breakpoints, step over/into/out, thread/execution-context selection, call-stack inspection, variable inspection where debug data permits, and register/memory inspection subject to authorization.
- The debugger identifies the framework ID, framework instance, and isolated execution context for every stop/event.
- The target-side debug agent and Editor communicate through a dedicated, versioned debugging channel. The protocol is transport-independent so QEMU and future physical-hardware transports can implement it.
- Debug access is privileged. It is available only in an explicitly enabled debug session and requires an authorized local developer session. Release builds do not expose an unauthenticated remote-debug endpoint.
- A debugger disconnect must not corrupt or implicitly terminate a guest. The target resumes or remains stopped according to the last explicit execution-control state; the Editor reports the state clearly.

The debugger protocol must define bounded message framing, protocol version negotiation, request IDs, response/error codes, target/context IDs, stop reasons, and cancellation/disconnect behavior before its implementation begins.

### 8.4 QEMU integration

QEMU remains the separately maintained emulator engine. Hydrogen Editor owns the user-facing workflow and the process/session lifecycle through a centralized session manager and QMP.

- QEMU configuration is separate from bundled executable files and user-owned project configuration.
- The bundled QEMU build is the default; an explicitly selected alternative installation is allowed after capability/version validation.
- QMP is the machine-control interface. It owns lifecycle and machine operations; the display viewer never owns the QEMU process.
- The embedded guest display is a shared WPF-compatible Editor component.
- VNC is the first prototype transport, not yet the irrevocably selected final transport.
- The VNC endpoint is discovered through QMP and bound to loopback where supported.
- Display connection state is separate from emulator process state and guest runtime state.
- Native QEMU input capture/release behavior is reused. Touch support is claimed only for capabilities verified end-to-end by the selected viewer and QEMU backend.
- The Lemutec RemoteViewing WPF package remains a candidate until maintenance, API, .NET compatibility, licensing, redistribution, input, focus, scaling, recovery, and performance checks pass.
- Do not introduce custom D3D11 shared-texture or native rendering infrastructure unless measured prototype evidence shows the simpler approach is insufficient.

### 8.5 Run history and diagnostics

The accepted Editor run-history and diagnostic decisions remain normative:
- independent history per run and per framework;
- local persistence;
- readable sequential run number plus unique internal ID;
- logs, timestamps, build configuration/result, runtime information, and available crash diagnostics;
- integrated structured and raw diagnostic viewing;
- text export and ZIP diagnostic package export;
- manual deletion controls;
- no automatic history expiration;
- preserve each run's diagnostics independently;
- build, emulator, display, and guest runtime failures remain separately identified.

---

## 9. Release scope

The architecture is broader than the initial release. The following table is the authoritative scope split for this closure.

| Capability | Hydrogen 1.0.0b baseline | Deferred |
|---|---|---|
| WDLL target | x86-64 only | AArch64 ABI/ELF profile and implementation; AArch32 not currently planned |
| ABI | C-compatible x86-64 System V profile; canonical types/layout/status | Higher alignment and retained-buffer extensions |
| WDLL container | ELF64 ET_DYN plus canonical WinOS ELF note | Multi-architecture package container |
| Dependency resolution | Sequential, deterministic; reject cycles | Parallel independent loading; circular dependency support |
| Framework instances | One active instance per framework ID | Side-by-side versions |
| Interface calls | Direct synchronous calls; explicit async interfaces/callbacks where specified | General message-queue invocation model |
| Pointer lifetime | Call-scoped borrowed pointers; opaque handles | General retained-pointer/ownership-transfer mechanisms |
| Lifecycle | Load, initialize, active/resident, graceful shutdown, safe failure cleanup | Hot reload; state-preserving pause/resume/restart |
| Drivers | Isolated WDLL drivers, metadata matching, mediated leases | Advanced bus-specific discovery and advanced device recovery |
| Trust | Structural validation, capability mediation, deny-by-default grants | Publisher signing/provenance policy in higher-level WinOS |
| WDEXE | Not in Hydrogen Base | Higher-level WinOS feature |
| Editor WDLL build | Compile/link/validate/package conforming .wdll | Other architecture profiles |
| Debugger | Debug-info contract and dedicated protocol architecture; debug build support | Physical-hardware transport until separately validated |
| QEMU | Bundled engine, QMP session management, embedded-display prototype | Final display transport adoption until VNC prototype passes |
| QEMU input | Verified keyboard/pointer; touch only where end-to-end supported | Unverified native multitouch claims |
| Parallelism | Preemptive execution; accepted concurrent operations where specified; dependency loading sequential | Parallel dependency loading and deferred callback parallelism where explicitly noted |

The release scope does not remove accepted architecture decisions. It identifies what the first implementation must support and what may be added later without changing the baseline contracts.

---

## 10. Acceptance gates before implementation

Implementation authorization requires all of the following:

1. **Specification consistency:** WDLL specification, decision records, SDK declarations, and Editor build contract use the same ABI and metadata terms.
2. **Identity and compatibility:** duplicate framework IDs, duplicate class IDs within a framework, incompatible dependency ranges, missing interfaces, and conflicting provider requirements are rejected deterministically.
3. **ABI conformance:** compiler-generated probes verify scalar representations, structure sizes/offsets/alignment, parameter direction, callback signatures, and status handling.
4. **Binary validation:** valid and malformed ELF/CBOR fixtures test every required header, range, alignment, note, metadata, import/export, and relocation rejection rule.
5. **Loader rollback:** failure injection at every loading stage leaves no published partial module and does not unload shared dependencies still in use.
6. **Isolation and failure:** framework faults block new calls, preserve other frameworks, and do not free active or hardware-referenced memory.
7. **Lifecycle:** initialization, shutdown, callback cancellation, outstanding interface calls, unload refusal, timeout, and quarantined cleanup have explicit state-transition tests.
8. **Driver safety:** duplicate matches, ambiguous matches, resource conflicts, interrupt delivery, DMA lifetime, driver crash, and device-quarantine behavior are tested.
9. **Editor build contract:** framework builds produce validated `.wdll` files; bootable run targets produce a separate boot artifact; a WDLL is never treated as a boot image.
10. **Debugger contract:** protocol framing/versioning, build-ID matching, breakpoints, execution control, context identity, disconnect, and authorization are testable before full debugger implementation.
11. **QEMU integration:** QMP session ownership, endpoint discovery, viewer connection lifecycle, input capture/release, scaling, touch capability, recovery, diagnostics, and bundled dependency licensing are validated.
12. **Release scope:** every 1.0.0b feature has a testable acceptance condition; deferred features are not accidentally pulled into the first implementation.

Passing these gates is the definition of implementation readiness. It does not claim that the corresponding functionality is already implemented or validated.

---

## 11. Recommended implementation order

The architecture should be implemented in dependency order, not by starting with the most visible Editor feature.

1. Canonical ABI declarations, SDK types, status registry, metadata schema, and conformance tests.
2. ELF/CBOR parser and strict validation with malformed-input fixtures.
3. Kernel generic address-space, execution-context, protection, termination, and resource primitives required by WDLLs.
4. WDLL Runtime module manager, dependency resolver, symbol/interface validation, and rollback.
5. Framework lifecycle, interface calls, callback handling, residency, resource accounting, and diagnostics.
6. Driver Manager and mediated hardware resource leases.
7. Editor compiler/linker/WDLL packager and framework project workflow.
8. Debug-info production, target debug agent, protocol, and Editor debugger UI.
9. QEMU session manager, QMP, embedded display prototype, and complete input validation.
10. End-to-end acceptance testing and release qualification.

The implementation order may be adjusted when a concrete dependency requires it, but a later stage must not invent an ABI or lifecycle contract that should have been settled in an earlier stage.

---

## 12. Independent review checklist

Reviewers should treat this as a hostile architecture review, not a copy-editing exercise. They should identify contradictions, unsafe assumptions, missing state transitions, underspecified binary behavior, and release-scope leaks.

Required reviewer outputs:
- **APPROVE**, **APPROVE WITH CONDITIONS**, or **REJECT**;
- explicit blockers, each tied to a section and a concrete failure scenario;
- non-blocking observations separately identified;
- compatibility check against accepted DEC-23–DEC-313 WDLL decisions and DEC-314–DEC-497 Editor decisions;
- an explicit statement that WDEXE is excluded from Hydrogen Base;
- an explicit statement that no device-specific driver code enters the kernel;
- validation of the ELF/CBOR note and relocation subset;
- validation of framework identity, dependency conflict, lifecycle, resource, driver, and failure-containment rules;
- validation that Editor build outputs and QEMU boot targets are not conflated;
- validation of debugger and QEMU integration boundaries;
- a clear determination of whether any issue requires another architecture decision before implementation.

Reviewers must not silently rewrite accepted decisions. If a conflict is found, quote the conflicting decision and propose the smallest correction.

---

## 13. Reconciliation notes

The following earlier ambiguities are explicitly resolved:

1. **WDEXE scope:** the older WDLL draft described WDEXE as part of the combined architecture. The Hydrogen Base Phase 2 baseline excludes WDEXE; it is a higher-level WinOS concern.
2. **Driver placement:** “driver” means an isolated WDLL framework. Generic kernel hardware infrastructure is permitted; device-specific driver implementations are not.
3. **Class identity:** class identity is framework-scoped, so same-named classes in different WDLLs are unambiguous when referenced with framework identity.
4. **Pointer retention:** ordinary cross-WDLL pointers are call-scoped in 1.0.0b. Persistent references use opaque handles; arbitrary retained pointers are not an implicit feature.
5. **Binary format:** the .wdll is the ELF64 ET_DYN file itself, with WinOS metadata in a program-header-discoverable canonical CBOR ELF note; no outer wrapper is used.
6. **Loading:** the kernel supplies generic mechanisms; the trusted WDLL Runtime owns module policy, metadata interpretation, linking, dependency and lifecycle management.
7. **Failure cleanup:** execution termination and resource reclamation are separate. Resources that may still be accessed by hardware are pinned/quarantined until safe.
8. **Editor build/run:** a framework WDLL is not a bootable OS image. QEMU runs a bootable system target, never a bare WDLL.
9. **VNC:** VNC is an evaluated prototype. Final adoption depends on end-to-end capability and license validation.
10. **Architecture versus implementation:** this document closes the foundational architecture; it does not state that the builder, loader, runtime, debugger, Driver Manager, or QEMU display integration already exists.

---

## 14. Approval and change control

This document is a complete architecture proposal pending independent review and owner acceptance. It is not implementation authorization.

After independent review:
- blockers must be corrected and reviewed again;
- accepted closure rules are transferred into the normative WDLL specification and the relevant decision records;
- the final approved architecture receives an explicit version and approval record;
- implementation begins only after the owner authorizes the implementation phase.

No implementation, kernel behavior, binary ABI, Editor source, QEMU integration, or release configuration is changed by this document alone.
