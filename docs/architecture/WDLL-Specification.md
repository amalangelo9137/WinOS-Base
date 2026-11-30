# WDLL and WDEXE Architecture

**Status:** Draft proposal  
**Specification version:** 0.1  
**Target:** WinOS-Base  
**Implementation status:** Not implemented

This document records the current architectural direction for WinOS Dynamic Framework Libraries (`.wdll`) and WinOS Execution Definitions (`.wdexe`). It is a design specification, not a description of working functionality.

## 1. Core model

- A **WDLL** is one independently loadable code module.
- A WDLL may contain multiple classes, functions, data, and module metadata.
- A **WDEXE** is an invocation definition. It identifies an explicitly exposed function in a WDLL and describes a request to invoke it.
- A WDEXE contains invocation metadata, not executable machine code.
- An **invocation** is a runtime request to call a function.
- An **activity** is an application-level execution/lifecycle concept. An invocation may create or interact with an activity, but invocation and activity are not synonymous.

A WDLL does not require a WDEXE. The system may load a WDLL directly for a system role, service, driver, dependency, or other runtime purpose.

## 2. WDLL module model

One WDLL represents one independently loadable module. It is not necessarily one class or one application.

A module may:
- define multiple classes;
- export explicitly public functions;
- expose class metadata and inheritance information needed for access checks;
- import APIs or symbols from other modules;
- declare dependencies and module-level metadata;
- provide initialization and shutdown hooks, subject to a separately defined lifecycle contract.

The module boundary is a loading, linking, versioning, and lifecycle boundary. It is not itself a class-access boundary.

## 3. Member visibility

Visibility is declared on class members and is evaluated at the defining-class level. It must not be inferred merely from two classes residing in the same WDLL.

### 3.1 public

A public member is part of the class's externally accessible interface. A public function may be referenced by another module and may be selected as a WDEXE invocation target.

Public visibility does not grant the caller additional runtime privileges.

### 3.2 protected

A protected member is accessible from the defining class and its derived classes, following class-level inheritance semantics.

This rule must continue to apply when the defining class and a derived class are compiled into different WDLLs. The runtime/toolchain must have enough class identity and inheritance metadata to validate the relationship; matching a class name alone must never grant access.

Protected members are not valid direct WDEXE targets. A derived class may expose a public wrapper when external invocation is intended.

### 3.3 private

A private member is accessible only within the defining class, subject to any future explicitly specified language features such as friendship or nested-class access. Derived classes and unrelated classes cannot access it.

Private members are not valid WDEXE targets.

### 3.4 Visibility is not a security boundary

Visibility controls language/module-level access and invocation eligibility. It does not replace runtime authorization.

In particular:
- a public function does not automatically gain kernel or hardware privileges;
- a WDEXE request must still be validated by the runtime;
- driver permissions, capabilities, and resource access must be governed separately.

## 4. WDEXE invocation model

A WDEXE identifies a target module, a class or symbol identity, and an explicitly public function to invoke.

Conceptual example only (not a finalized file format):

```json
{
  "module": "Example.wdll",
  "class": "Example::Main",
  "function": "Open"
}
```

The runtime is responsible for:
1. validating the WDEXE metadata and its version;
2. locating and validating the target WDLL;
3. resolving the target class/function identity;
4. confirming that the target is public and WDEXE-invokable;
5. checking caller authorization and required capabilities;
6. validating arguments according to the function ABI;
7. invoking the function and handling its result/lifecycle contract.

A WDEXE is a trigger/selector, not a general-purpose script and not a container for arbitrary code.

A WDLL may expose multiple public functions and may be referenced by multiple WDEXE definitions.

## 5. Drivers and other system modules

Drivers are intended to be installable WDLL modules rather than hardcoded device-driver implementations embedded in the kernel.

A driver does not need a WDEXE merely to be loaded. A system driver manager may discover, validate, load, initialize, and manage driver WDLLs through a dedicated driver lifecycle contract.

The fact that drivers and application code use the WDLL container does not mean they receive the same privileges. Driver authorization, hardware-resource ownership, memory access, interrupt handling, and isolation remain separate runtime/kernel design concerns.

Kernel-provided hardware infrastructure may still exist where required (for example, memory mapping, interrupt routing, and bus/resource enumeration). This does not make individual device-driver implementations part of the kernel.

## 6. Current repository state

The repository currently contains only preliminary WDLL-related work:

- `Shared.h` defines a preliminary `WDLL_HEADER`.
- `Editor/BuildManager.cs` compiles freestanding C/C++ sources and links an ELF64 shared object (`ET_DYN`).
- The editor does not yet package the ELF output into a functional WDLL.
- The kernel does not yet implement a WDLL loader, relocation/linking, symbol resolution, or module lifecycle.
- A WDEXE format and invocation runtime are not implemented.

The existing preliminary header is not a finalized binary specification. The ELF build output is not yet a loadable WinOS module simply because it is a shared object.

## 7. Decisions recorded in this draft

| Topic | Current direction |
|---|---|
| WDLL unit | One independently loadable module |
| WDLL contents | May contain multiple classes and functions |
| WDEXE purpose | Metadata trigger selecting a function to invoke |
| WDEXE code | No executable payload |
| WDEXE target | Explicitly public function |
| public | Externally accessible and eligible for WDEXE |
| protected | Defining class and derived classes, including across WDLL boundaries |
| private | Defining class only |
| Driver packaging | Drivers are WDLL modules |
| Driver launch | Driver manager lifecycle; WDEXE not required |
| Security | Visibility is separate from runtime authorization/capabilities |

## 8. Open design work

The following are deliberately not frozen by this draft:

1. **Class identity and ABI:** canonical identity across WDLLs, versioning, layout compatibility, and inheritance metadata.
2. **Function ABI:** calling convention, argument/return representation, error propagation, and ownership rules.
3. **WDLL binary format:** header fields, alignment, sections, manifest encoding, architecture, versioning, signatures, and bounds validation.
4. **Object format and linking:** ELF policy, relocation types, imports/exports, symbol resolution, and dependency loading.
5. **WDEXE binary format:** encoding, target identity, optional arguments/configuration, and compatibility rules.
6. **Invocation lifecycle:** synchronous/asynchronous invocation, thread/context requirements, cancellation, return handling, and activity creation.
7. **Module lifecycle:** initialization, shutdown, failure rollback, reference counting, unloading, and hot-reload policy.
8. **Driver contract:** registration, device matching, resource ownership, capabilities, and isolation.
9. **Trust model:** module provenance, signature policy, privilege assignment, and failure containment.

These items should be designed before implementing the loader/runtime ABI. The editor package builder and kernel loader must implement the same finalized specification.
