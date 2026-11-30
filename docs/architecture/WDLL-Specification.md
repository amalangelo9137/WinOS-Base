# WDLL and WDEXE Architecture

**Status:** Draft proposal  
**Specification version:** 0.2  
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

## 3. Class identity and ABI versioning

### 3.1 Namespace-based identity

Every class belongs to a namespace. A class is identified by its fully qualified name, formed from its namespace and class name.

Example:

```cpp
namespace WINDROID::Graphics
{
    class Renderer
    {
    public:
        void Initialize();
    };
}
```

The class identity is:

```text
WINDROID::Graphics::Renderer
```

Rules:

- Fully qualified names are used when identifying classes across WDLL boundaries.
- Different WDLLs may define classes in the same namespace.
- A namespace does not belong to, or identify, a particular WDLL. A WDLL may contain classes from multiple namespaces.
- Two different classes must not claim the same fully qualified identity within the same active identity-resolution scope.
- Runtime access and inheritance checks must use canonical class identity and validated metadata; a matching short class name is insufficient.

The exact encoding, normalization, and collision-resolution rules for fully qualified names remain to be specified.

### 3.2 Stable identity

A class's identity remains stable when its implementation changes. Changing internal code, optimizing behavior, or reorganizing implementation details does not by itself create a new class identity.

A change that intentionally introduces a different conceptual class should use a different identity. Compatibility is not represented by renaming the class for every implementation revision.

### 3.3 Separate implementation and ABI versions

Implementation version and ABI version are separate concepts:

- **Implementation version** identifies a particular release/revision of the implementation supplied by a WDLL.
- **ABI version** identifies the externally observable binary contract that compiled consumers rely on, including relevant calling conventions, data layouts, symbol contracts, and ownership rules.

A class keeps its fully qualified identity across compatible and incompatible implementation revisions. The ABI version is tracked separately so a consumer/runtime can determine whether a particular implementation is compatible with what the consumer was built against.

An implementation update that preserves the binary contract may retain the same ABI version. A change that breaks that contract requires an ABI version change. The precise compatibility policy (including whether versions are major/minor/patch or another scheme) is not yet finalized.

## 4. Member visibility

Visibility is declared on class members and is evaluated at the defining-class level. It must not be inferred merely from two classes residing in the same WDLL.

### 4.1 public

A public member is part of the class's externally accessible interface. A public function may be referenced by another module and may be selected as a WDEXE invocation target.

Public visibility does not grant the caller additional runtime privileges.

### 4.2 protected

A protected member is accessible from the defining class and its derived classes, following class-level inheritance semantics.

This rule must continue to apply when the defining class and a derived class are compiled into different WDLLs. The runtime/toolchain must have enough class identity and inheritance metadata to validate the relationship; matching a class name alone must never grant access.

Protected members are not valid direct WDEXE targets. A derived class may expose a public wrapper when external invocation is intended.

### 4.3 private

A private member is accessible only within the defining class, subject to any future explicitly specified language features such as friendship or nested-class access. Derived classes and unrelated classes cannot access it.

Private members are not valid WDEXE targets.

### 4.4 Visibility is not a security boundary

Visibility controls language/module-level access and invocation eligibility. It does not replace runtime authorization.

In particular:
- a public function does not automatically gain kernel or hardware privileges;
- a WDEXE request must still be validated by the runtime;
- driver permissions, capabilities, and resource access must be governed separately.

## 5. WDEXE invocation model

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
7. checking that the provided ABI is compatible with the required ABI;
8. invoking the function and handling its result/lifecycle contract.

A WDEXE is a trigger/selector, not a general-purpose script and not a container for arbitrary code.

A WDLL may expose multiple public functions and may be referenced by multiple WDEXE definitions.

## 6. Drivers and other system modules

Drivers are intended to be installable WDLL modules rather than hardcoded device-driver implementations embedded in the kernel.

A driver does not need a WDEXE merely to be loaded. A system driver manager may discover, validate, load, initialize, and manage driver WDLLs through a dedicated driver lifecycle contract.

The fact that drivers and application code use the WDLL container does not mean they receive the same privileges. Driver authorization, hardware-resource ownership, memory access, interrupt handling, and isolation remain separate runtime/kernel design concerns.

Kernel-provided hardware infrastructure may still exist where required (for example, memory mapping, interrupt routing, and bus/resource enumeration). This does not make individual device-driver implementations part of the kernel.

## 7. Current repository state

The repository currently contains only preliminary WDLL-related work:

- `Shared.h` defines a preliminary `WDLL_HEADER`.
- `Editor/BuildManager.cs` compiles freestanding C/C++ sources and links an ELF64 shared object (`ET_DYN`).
- The editor does not yet package the ELF output into a functional WDLL.
- The kernel does not yet implement a WDLL loader, relocation/linking, symbol resolution, or module lifecycle.
- A WDEXE format and invocation runtime are not implemented.

The existing preliminary header is not a finalized binary specification. The ELF build output is not yet a loadable WinOS module simply because it is a shared object.

## 8. Decisions recorded in this draft

| Topic | Current direction |
|---|---|
| WDLL unit | One independently loadable module |
| WDLL contents | May contain multiple classes and functions |
| Class identity | Namespace + fully qualified class name |
| Namespace ownership | Independent of WDLL/module ownership |
| Class identity stability | Stable across implementation changes |
| Versioning | Implementation version and ABI version tracked separately |
| WDEXE purpose | Metadata trigger selecting a function to invoke |
| WDEXE code | No executable payload |
| WDEXE target | Explicitly public function |
| public | Externally accessible and eligible for WDEXE |
| protected | Defining class and derived classes, including across WDLL boundaries |
| private | Defining class only |
| Driver packaging | Drivers are WDLL modules |
| Driver launch | Driver manager lifecycle; WDEXE not required |
| Security | Visibility is separate from runtime authorization/capabilities |

## 9. Open design work

The following are deliberately not frozen by this draft:

1. **Class identity encoding and scope:** canonical name encoding/normalization, duplicate identity handling, and side-by-side version resolution.
2. **ABI compatibility policy:** exact ABI version scheme, compatibility rules, and how consumers declare required ABI contracts.
3. **Function ABI:** calling convention, argument/return representation, error propagation, and ownership rules.
4. **WDLL binary format:** header fields, alignment, sections, manifest encoding, architecture, versioning, signatures, and bounds validation.
5. **Object format and linking:** ELF policy, relocation types, imports/exports, symbol resolution, and dependency loading.
6. **WDEXE binary format:** encoding, target identity, optional arguments/configuration, and compatibility rules.
7. **Invocation lifecycle:** synchronous/asynchronous invocation, thread/context requirements, cancellation, return handling, and activity creation.
8. **Module lifecycle:** initialization, shutdown, failure rollback, reference counting, unloading, and hot-reload policy.
9. **Driver contract:** registration, device matching, resource ownership, capabilities, and isolation.
10. **Trust model:** module provenance, signature policy, privilege assignment, and failure containment.

These items should be designed before implementing the loader/runtime ABI. The editor package builder and kernel loader must implement the same finalized specification.
