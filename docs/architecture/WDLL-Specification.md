# WDLL and WDEXE Architecture

**Status:** Draft proposal  
**Specification version:** 2.23  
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
- **ABI version** describes the externally observable binary contract that compiled consumers rely on, including relevant calling conventions, data layouts, symbol contracts, and ownership rules.

A class keeps its fully qualified identity across implementation changes. Version labels do not independently decide whether a consumer can use an implementation.

**Compatibility is determined by actual interface availability and compatibility:**
- If the required class, function, and data interfaces exist and work with the consumer's expectations, the consumer may run against that implementation regardless of the implementation or ABI version labels.
- If required code or an interface is absent, the request cannot be fulfilled.
- If an interface exists but its binary contract is incompatible with the consumer, it cannot safely be used.
- Version numbers may describe releases or contracts, but must not be used as an automatic compatibility gate by themselves.

The loader can validate structural facts such as symbols, metadata, and declared ABI properties. It cannot prove arbitrary runtime behavior merely from a matching symbol; behavioral correctness remains the responsibility of the implementation and its testing.

## 4. Target calling convention

A WDLL target must use the one calling convention standardized for its target architecture/platform. Individual frameworks and modules do not choose arbitrary calling conventions for cross-WDLL interfaces.

For the current WinOS-Base target, `x86_64-unknown-none-elf`, the selected convention is the **System V AMD64 ABI calling convention**.

When WinOS-Base supports another target architecture/platform, that target must define its own single standard WDLL calling convention. The target convention is part of the platform ABI and is shared by the compiler/toolchain, SDK, WDLL builder, and runtime loader.

This standardization defines how calls cross module boundaries. It does not, by itself, finalize all other parts of the function ABI, such as type layout, object representation, memory ownership, or error handling.

## 5. Cross-WDLL language boundary

Framework and system-module implementations may be written in C++. C++ is the implementation language, not the required cross-module interface ABI.

Cross-WDLL exported interfaces will use a **C-compatible ABI**. This avoids making module interoperability depend on compiler-specific C++ name mangling, class layout, vtables, exceptions, or standard-library implementations.

Consequences:

- Developers may use C++ namespaces, classes, inheritance, templates, and other C++ features internally.
- C++ implementation details must not implicitly become part of the binary contract between WDLLs.
- Cross-WDLL entry points must be exposed through explicitly defined C-compatible interfaces.
- The exact representation of exported class access, object handles, structures, strings, and ownership is still open design work; callback ABI and lifetime rules are defined in Section 7.6. Error reporting is standardized in Section 7. The C-compatible boundary does not mean the entire framework must be written in C.

For the current x86-64 ELF target, these C-compatible calls use the selected System V AMD64 calling convention.

## 6. Cross-WDLL object representation

The standard way to expose objects across WDLL boundaries is through **opaque handles**.

A WDLL must not require consumers to know or directly construct the private C++ object layout of an implementation-owned class. Instead, the owning WDLL exposes C-compatible functions that create, operate on, and destroy an object through an opaque handle.

Conceptual example:

```cpp
extern "C"
{
    RendererHandle* Renderer_Create();

    void Renderer_DrawRect(
        RendererHandle* renderer,
        int32_t x,
        int32_t y,
        int32_t width,
        int32_t height
    );

    void Renderer_Destroy(RendererHandle* renderer);
}
```

In this model:

- The handle identifies an object managed by its owning WDLL.
- The handle's internal representation is private and is not part of the consumer's ABI contract.
- Consumers interact with the object only through the owning WDLL's exported functions.
- Creation, destruction, validity, and ownership rules must be defined by the interface contract.
- A handle must not be assumed to remain valid after its documented lifetime ends.
Opaque handles are the default cross-WDLL object interface. The exact handle representation, validation strategy, reference/ownership model, and rules for passing handles between modules remain to be specified.

### 6.1 Object ownership

The WDLL that creates an object owns that object's allocation and destruction by default.

- The owning WDLL allocates and initializes the object.
- Other WDLLs interact with it through the opaque handle and the owning interface's exported functions.
- The owning WDLL provides the destruction operation for its objects.
- Consumers must not directly free or deallocate memory owned by another WDLL.
- The owning WDLL is responsible for ensuring its destruction operation uses the allocator and implementation appropriate to that object.

This is the default object-ownership rule. Explicit ownership-transfer or shared-reference mechanisms, if needed, must be separately defined rather than assumed.

### 6.2 Cooperative unload requests

Unloading a WDLL is a request-based, cooperative process.

- The runtime sends an unload request to the target WDLL.
- The WDLL's code may acknowledge and act on the request, defer it, or ignore/refuse it.
- The request does not itself force the WDLL to unload.
- The WDLL may use the opportunity to stop accepting new work, release resources, and clean up its state.
- The runtime remains responsible for ensuring that active calls, live objects, and dependent modules are not left referencing unloaded code or data.
- The exact request callback/event, response states, retry policy, and final unload authorization remain to be specified.

Ignoring or refusing an unload request means the module stays loaded; it does not authorize the runtime to invalidate its handles or interrupt its active execution.

### 6.3 Other cooperative lifecycle requests

The runtime may send lifecycle requests other than unload, including:

- **Pause:** request that the module temporarily suspend some or all of its work.
- **Resume:** request that a paused module continue its work.
- **Restart:** request that the module perform a controlled restart through its lifecycle contract.

These are distinct requests with distinct semantics; none is an alias for unloading. The module may handle, defer, or ignore a request according to its lifecycle contract. The runtime must not assume that a request has taken effect until the module reports an appropriate response or state transition.

The exact callbacks/events, response states, guarantees, and restart semantics remain to be specified. In particular, restart must define how existing objects, handles, state, and dependents are treated before it can be implemented safely.

## 7. Cross-WDLL error reporting

Cross-WDLL functions use a standardized status-code return model.

- Each exported function returns a fixed-width WinOS status value indicating success or failure.
- Functions that produce data return it through explicitly defined output parameters.
- A function's status value and output parameters are part of its declared interface contract.
- C++ exceptions must not cross a WDLL boundary. A WDLL implementation must handle exceptions internally and translate failures into the standardized status model.
- The status model must distinguish general platform errors from documented subsystem- or module-specific errors without relying on compiler-specific exception types.

The exact status-code registry, reserved ranges, and output-parameter conventions remain to be specified. Output-parameter behavior on failure is defined in Section 7.2.1.

### 7.1 Module-defined status codes

A WDLL may define additional status codes for errors specific to its own module or subsystem.

- WinOS reserves and owns its platform-wide status-code ranges.
- A module must declare and identify its custom status-code namespace/range in its metadata or interface contract.
- Module-defined codes must not collide with reserved WinOS codes or with another module's codes within the applicable identity scope.
- Consumers that do not understand a module-specific code must still be able to recognize the general status category (for example, success versus failure) and handle it safely.
- Numeric values alone must not be treated as globally meaningful without their owning status-code namespace.

The precise encoding and allocation mechanism for module-defined status codes remains open.


### 7.2 Cross-WDLL parameter and data types

Cross-WDLL function parameters and results must use types with explicitly defined, compiler-independent representations.

The baseline interface types are:

- Fixed-width signed and unsigned integers.
- Floating-point values with explicitly specified representation.
- Boolean values with a defined ABI representation.
- Opaque handles for implementation-owned objects.
- Explicitly laid-out structures whose size, alignment, field offsets, and field representations are part of the interface contract.
- Pointers paired with explicit lengths for strings, byte buffers, and other variable-sized data.

C++ standard-library types, compiler-dependent enums, native C++ classes, and implicit object layouts must not be passed directly across a WDLL boundary.

Pointer-plus-length parameters must define the pointer's validity, buffer length units, mutability, and lifetime. The interface contract must also define whether the callee may retain a pointer after the call returns. These details cannot be inferred from the pointer and length alone.

**Length units:** Every pointer-plus-length pair uses a length measured in bytes, regardless of the pointed-to data type. This applies to strings, structures, arrays, and raw buffers. For typed arrays, the interface separately defines the element type and element count; the pointer's declared length remains a byte count. For example, an array of ten 32-bit integers occupies 40 bytes. Implementations must validate that the declared byte length is sufficient for the operation and must not reinterpret it as a character count or element count.

**Pointer lifetime and ownership:** A pointer passed across a WDLL boundary is borrowed for the duration of the call by default. The receiving WDLL must not retain or use that pointer after the call returns unless the interface explicitly permits retention and defines how long the pointer remains valid and how that validity is ended. Ownership transfer is a separate, explicit contract: it must identify the transfer point, the new owner, and the permitted destruction/deallocation operation. A receiving WDLL must never assume that receiving a pointer automatically transfers ownership. These rules apply independently of whether the pointer is read-only or writable.

**Pointer and buffer mutability:** Cross-WDLL pointer parameters are read-only by default. An interface must explicitly declare a pointer or buffer writable before the receiving function may modify the referenced memory. The contract must distinguish read-only input from writable input/output or output buffers, and must specify the affected byte range. A read-only declaration is an ABI contract; implementations and SDKs must prevent or avoid writes through that interface.

**Pointer nullability:** Pointers are non-null by default. An interface must explicitly declare a pointer nullable before `null` is a valid argument or value. Passing `null` to a non-null pointer parameter violates the interface contract. Nullability is independent of length: a zero-length buffer may be valid, and each interface must specify whether its pointer may be null when its length is zero.

**Pointer and buffer alignment:** Every ABI type has a defined alignment requirement. A pointer to a structure or typed value must satisfy that type's declared alignment before the receiving WDLL accesses it. Interfaces must declare any alignment requirement beyond the type's canonical requirement. Raw byte buffers have an alignment requirement of one byte unless the interface declares a stricter requirement. A receiver must not blindly dereference a misaligned pointer: it must reject the argument or use a safe, correctly aligned copy where the interface permits copying. SDKs and build tools should enforce or verify alignment automatically wherever possible.

Pointer nullability, mutability, default borrowing, byte-based length units, and alignment requirements are defined in Section 7.2. More advanced retained-pointer lifetime protocols and the exact ownership-transfer mechanism remain to be specified. The canonical boolean and floating-point representations are defined in Section 7.4.

#### 7.2.1 Canonical parameter-passing model

Cross-WDLL function signatures must use a canonical parameter-passing model that does not depend on compiler-specific C or C++ decisions.

- Fixed-width integer values, canonical boolean values, canonical floating-point values, and opaque handles are passed by value when the interface declares them as scalar parameters.
- Structures are passed by pointer, not by value. The interface must declare whether each structure pointer is read-only input or writable input/output, and must follow the pointer nullability, alignment, length, and lifetime rules in Section 7.2.
- Variable-sized data is passed using a pointer and an explicit byte length. Typed arrays must additionally declare their element type and element count.
- Function results are reported through the standardized status-code return value. Additional result data is provided through explicitly declared output parameters.
- Variadic cross-WDLL functions are not permitted. Every function must declare its complete parameter list and types.
- The compiler, SDK, and WDLL build tools must generate and verify calls according to this canonical model and the target's standardized calling convention.

This rule avoids making interoperability depend on compiler-specific aggregate passing, implicit conversions, or variadic-call behavior. It does not prescribe the internal calling convention used within a WDLL.

**Parameter ordering and explicit context:**

- Cross-WDLL parameters are passed in exactly the order declared by the function's canonical signature.
- The ABI must not introduce compiler-dependent parameter reordering or implicit parameters.
- Any runtime, module, instance, or caller context required by a function must be represented by an explicitly declared parameter with a canonical type and documented pointer rules.
- The target calling convention may assign declared parameters to registers or stack locations according to its standardized rules; this does not change their logical signature order.

**Function return values:**

- Every cross-WDLL function returns the fixed-width `WINOS_STATUS` type, including functions that conceptually produce no result data.
- The status value communicates success or failure according to the standardized status-code contract in Section 7.
- Functions must not return additional scalar values, structures, pointers, or handles directly through the machine-level return value.
- Any additional result data must be written through explicitly declared output parameters that follow the canonical parameter-passing and pointer rules.
- Callback functions follow the same return-value rule.

**Parameter direction:**

Every cross-WDLL parameter must have an explicitly declared direction:

- `in`: caller supplies input; the callee may read it but must not modify it through that parameter.
- `out`: callee produces output; the caller must not rely on its incoming contents unless the interface explicitly defines them as initialized input.
- `inout`: caller supplies an initial value that the callee may read and modify.

Direction must be part of the canonical interface declaration. It must not be inferred from parameter names, pointer types, or implementation language conventions. Direction is independent of pointer nullability, alignment, byte length, ownership, and lifetime; all applicable pointer rules continue to apply. Scalar input parameters may be passed by value, while output or inout data must use the canonical representation and explicit output storage rules.

**Caller initialization:** The caller must initialize `inout` parameters with valid initial values before the call because the callee may read them. A pure `out` parameter does not require caller initialization; its incoming contents are ignored unless the interface explicitly specifies otherwise. An `out` parameter is optional by default. If the caller must receive a valid value on success, the interface must explicitly declare that parameter as `required`; the callee must then write it before returning success. **Optional `out` parameters are nullable by default:** the caller may pass a null output pointer to indicate that it does not request that output, and the callee must accept this and must not write through the null pointer. This is a specific exception to the general non-null-by-default pointer rule and applies only to optional `out` parameter storage; it does not make other pointers nullable. **Required `out` parameters are non-nullable:** the caller must supply valid output storage, and passing a null pointer violates the interface contract. When a non-null optional output pointer is supplied, the interface must define when the output is provided and when its contents are valid.

**Output parameters on failure:** Unless a function's interface explicitly guarantees otherwise, the contents of its `out` and `inout` parameters are undefined when it returns a failure status. Callers must not rely on partial results or modified values after failure. An interface that guarantees valid output on particular failure statuses must document exactly which outputs are valid and under what conditions.

#### 7.3 Canonical structure layout

A structure exposed across a WDLL boundary must have a canonical layout that does not depend on a compiler's implicit padding or default packing choices.

Its interface definition must specify:
- the total structure size;
- the byte offset and representation of every field;
- the required alignment of the structure and its fields;
- any padding or reserved bytes, including their required values where applicable.

Padding must be explicit in the canonical definition rather than left to compiler-dependent insertion. Implementations must not assume that a compiler's native C or C++ structure layout automatically matches the WDLL ABI. SDK definitions and build tooling must enforce or verify the declared layout.

#### Structure extensibility

Extensible WDLL structures use a mandatory `struct_size` field as their first field. It is an unsigned 32-bit integer containing the total size of the structure, in bytes, as supplied by the caller or producer. Its offset, representation, and alignment are fixed by the canonical structure definition.
- New fields may be added only at the end of the structure. Existing fields must not be reordered, removed, or have their meanings or representations changed.
- A consumer must read `struct_size` before accessing any other field and must access a field only when the declared size includes that field's complete byte range.
- Older consumers must ignore unknown trailing fields and must not reject a structure solely because its declared size is larger than the size they know.
- Newer consumers must safely handle older, smaller structures. A field absent from the supplied size may be treated as a default only when that default is explicitly defined by the interface; otherwise, the consumer must report that the required field is unavailable.
- Producers must set `struct_size` to the actual structure size they provide. Consumers must reject sizes smaller than the minimum size required to read the mandatory base fields, and must validate all field ranges against the supplied size before access.
- Appended fields must follow the canonical alignment and padding rules. The structure's total size and declared alignment must remain valid under Section 7.3.

This mechanism supports compatible append-only extension. Changes that alter existing field semantics, offsets, or representations require a distinct interface contract rather than an in-place structure revision.

Canonical alignment rules are:
- Every primitive and explicitly defined ABI type has a specified alignment.
- A structure declares its required alignment, which must be at least the alignment of each of its fields.
- Each field offset must satisfy that field's alignment requirement.
- The total structure size must be a multiple of the structure's declared alignment.
- Any padding needed to satisfy these rules is explicit in the canonical layout; it is not compiler-inserted ABI state.
- A pointer to a structure must satisfy the structure's declared alignment. A typed buffer must satisfy the alignment of its element type unless the interface explicitly defines a different safe representation.

SDKs and build tools must generate or verify layouts and alignment. Receivers must validate externally supplied alignment before typed access and must not blindly dereference misaligned pointers. They may reject a misaligned argument or copy it into correctly aligned storage when the interface permits that behavior. Raw byte buffers require only one-byte alignment unless a stricter requirement is declared.

The maximum supported alignment remains open; structure extensibility is defined above.

**String encoding:** All strings crossing a WDLL boundary use UTF-8. A string is represented as a pointer to its bytes plus an explicit byte length; consumers must not rely on null termination. The pointer's validity and lifetime follow the interface's documented pointer contract.

#### 7.4 Canonical primitive representations

Primitive values crossing a WDLL boundary must use the following canonical representations:

**Boolean**
- A boolean occupies exactly 8 bits (one byte).
- `0` represents false; `1` represents true.
- All other bit patterns are invalid boolean values. Producers must emit only `0` or `1`; consumers must not silently interpret other values as true.
- Native language `bool` types may be used internally, but their representation must not be assumed at the module boundary. SDK declarations and build tooling must enforce the canonical one-byte representation.

**Floating-point**
- `float32` uses the IEEE 754 binary32 interchange format.
- `float64` uses the IEEE 754 binary64 interchange format.
- The bit-level representation, including signed zero, infinities, and NaN encodings, follows the corresponding IEEE 754 format.
- Native floating-point types may be used internally only when the compiler and target represent them compatibly with the specified format; otherwise, conversion is required at the boundary.
- A WDLL interface must declare which floating-point width each parameter and field uses. A generic or compiler-dependent floating-point type is not permitted in the ABI.

**Byte order**
- Multi-byte primitive values and structure fields use the byte order defined by the target platform ABI.
- Every supported target ABI must state its byte order explicitly. WDLLs must not independently choose or infer byte order.
- The current `x86_64-unknown-none-elf` target uses little-endian representation.

These rules define data representation, not every aspect of floating-point execution. Rounding modes, exception handling, and cross-implementation numerical reproducibility are outside this primitive representation contract unless a particular interface specifies them.

#### 7.5 Canonical bitfields

WDLL interfaces may use bitfields to represent compact groups of boolean flags and small integer fields. Their layout must be explicit and must not depend on native C or C++ bitfield behavior.

- A bitfield group uses an explicitly declared unsigned storage unit of 8, 16, 32, or 64 bits.
- Each field declares its bit offset and width within that storage unit.
- Bit offset zero identifies the least-significant bit. Fields occupy consecutive bits toward the most-significant bit according to their declared offset and width.
- A boolean flag occupies one bit: `0` is false and `1` is true. Multi-bit fields use their declared unsigned integer representation.
- Reserved bits must be declared and must be written as zero. Consumers must ignore reserved bits when reading a group unless a later interface contract assigns them meaning.
- Fields must not overlap, and every field must fit entirely within its declared storage unit.
- SDKs should expose named masks and shift operations or equivalent accessors. Implementations must not rely on compiler-native C/C++ bitfield layout.

The storage unit's byte order follows the target ABI's byte-order rule in Section 7.4. Bit offsets are defined within the resulting unsigned integer value, independently of how the bytes are laid out in memory.

#### 7.6 Cross-WDLL callbacks

Callbacks that cross a WDLL boundary must use the target's standardized calling convention and a C-compatible function-pointer ABI. Their signatures must use only the canonical parameter, return, and data representations defined by this specification.

- A callback contract must declare its complete function signature, including parameter types, return/status representation, pointer rules, and any applicable structure layouts.
- Callback registration or transfer must include an explicit user-data/context pointer when caller context is needed. The callback contract must define its nullability, mutability, ownership, and lifetime; it is opaque to the receiving WDLL unless the interface explicitly defines its representation.
- The callback contract must define when the callback may be invoked and how long the function pointer and user-data pointer remain valid.
- A callback must not be invoked after its documented registration or validity period ends. The registration contract must define how callbacks are unregistered or otherwise invalidated.
- The WDLL containing callback code must remain loaded and callable for the entire period in which the callback may be invoked. Unregistration or lifetime termination must ensure that no new invocation can begin; any required handling of callbacks already in progress must be specified by the interface.
- Callback functions must follow the ordinary cross-WDLL error-reporting rules. C++ exceptions must not cross the callback boundary.
- A callback implementation must obey the declared pointer alignment, nullability, mutability, length, and lifetime rules just like any other cross-WDLL function.

Callbacks do not transfer ownership of the callback function, user-data pointer, or any referenced objects by themselves. Any ownership transfer must be separately and explicitly defined by the interface.

**Callback execution context and threading:**

- The WDLL ABI does not impose one universal thread or execution context for all callbacks.
- Each callback interface must declare the execution context in which the callback may run. This may identify a specific runtime-managed thread, the thread that registered the callback, the thread that triggered the event, or another explicitly defined context.
- The contract must state whether callbacks may run concurrently, whether multiple invocations may overlap, and whether callback ordering is guaranteed.
- The runtime and the WDLL invoking a callback must honor the declared execution-context and concurrency guarantees.
- A callback must not assume it can block, perform privileged operations, or call arbitrary APIs unless its execution-context contract permits those actions.
- If an interface permits callbacks on multiple threads or concurrent invocations, its implementation and user-data handling must be safe under those conditions, or the interface must define serialization.
- Thread identity, scheduling policy, synchronization primitives, and cancellation behavior are defined by the relevant runtime or subsystem contract, not by the generic callback ABI.

**Callback reentrancy:**

- Callbacks are non-reentrant by default. While a callback invocation is active, the runtime or invoking WDLL must not re-enter that same callback registration unless the interface explicitly permits it.
- An interface that permits reentrancy must identify which callback or related API calls may be re-entered and under what conditions.
- The interface must define which state may be accessed or modified during reentrant execution, including any required serialization or synchronization.
- Implementations must not assume reentrancy is supported merely because callbacks may execute on multiple threads; concurrency and reentrancy are separate properties.

**Callback cancellation:**

- A callback interface must define how callback registration is cancelled or invalidated.
- Successful cancellation prevents any new invocation from beginning under that registration.
- A callback that has already begun executing is allowed to finish. Cancellation does not implicitly terminate or interrupt an in-progress callback.
- The cancellation contract must define how the caller determines that no callback is still in progress and when callback code, user data, and related resources may safely be released.
- An interface may define an additional cooperative cancellation mechanism for in-progress callbacks, but it must specify its signaling, observation, completion, and state-safety rules. It must not assume that arbitrary callback execution can be forcibly interrupted.

**Callback registration limits:**

- The generic WDLL callback ABI imposes no universal maximum number of registrations.
- Each callback interface must state whether it permits one registration, a bounded number, or multiple registrations subject to available resources.
- If an interface defines a registration limit, it must specify how attempts beyond that limit are reported.
- Runtime resource exhaustion may prevent a registration even when the interface does not declare a fixed limit; the registration operation must report failure through the standard status-code contract.
- Registration limits and resource availability must not weaken the callback lifetime, cancellation, or execution-context guarantees.

**Callback registration ownership:**

- The WDLL that accepts a callback registration owns the registration record and any internal resources allocated to manage it.
- The registering WDLL remains responsible for keeping the callback function code and any referenced user-data valid for the entire registered lifetime, including any in-progress invocation.
- Callback registration must be atomic: success means the registration is fully established under the interface's guarantees; failure means no active registration remains.
- If registration fails after resources have been allocated, the accepting WDLL must clean up all partial registration state and resources before reporting failure.
- Registration failure must be reported through the standard status-code contract. The interface may define specific status codes for causes such as invalid arguments, registration limits, or resource exhaustion.
- The registering WDLL must complete the defined cancellation/unregistration process before releasing callback code or user-data that the registration may reference.
- Ownership of the registration record does not imply ownership of the callback function, user-data, or other objects referenced by the callback.
- An interface may define a different ownership arrangement, but it must state the responsible parties and lifetime rules explicitly.

**Callback replacement:**

- Replacing an existing callback registration must be an explicit interface operation; registering another callback must not implicitly replace an existing registration.
- Replacement must be atomic: either the new callback registration is fully established and takes effect, or the existing registration remains active and unchanged.
- The interface must define the point at which the replacement takes effect and how it handles invocations already in progress under the previous registration.
- The replacement operation must preserve the callback lifetime, execution-context, cancellation, and ownership guarantees defined above.

**Callback behavior during module shutdown:**

- Before a WDLL completes shutdown, it must stop accepting new callback registrations for registrations it owns or manages.
- It must cancel or invalidate its existing callback registrations according to each interface's cancellation contract.
- Any callback already in progress must be allowed to finish before the WDLL releases callback code, user-data, or other resources that invocation may access.
- Shutdown must not be considered complete while callbacks can still begin or while in-progress callbacks may access resources being released.
- If callback cancellation or completion cannot be established, the runtime must keep the relevant code and resources valid; it must not force their release merely to complete shutdown.

## 8. Member visibility

Visibility is declared on class members and is evaluated at the defining-class level. It must not be inferred merely from two classes residing in the same WDLL.

### 8.1 public

A public member is part of the class's externally accessible interface. A public function may be referenced by another module and may be selected as a WDEXE invocation target.

Public visibility does not grant the caller additional runtime privileges.

### 8.2 protected

A protected member is accessible from the defining class and its derived classes, following class-level inheritance semantics.

This rule must continue to apply when the defining class and a derived class are compiled into different WDLLs. The runtime/toolchain must have enough class identity and inheritance metadata to validate the relationship; matching a class name alone must never grant access.
Protected members are not valid direct WDEXE targets. A derived class may expose a public wrapper when external invocation is intended.

### 8.3 private

A private member is accessible only within the defining class, subject to any future explicitly specified language features such as friendship or nested-class access. Derived classes and unrelated classes cannot access it.

Private members are not valid WDEXE targets.

### 8.4 Visibility is not a security boundary

Visibility controls language/module-level access and invocation eligibility. It does not replace runtime authorization.

In particular:
- a public function does not automatically gain kernel or hardware privileges;
- a WDEXE request must still be validated by the runtime;
- driver permissions, capabilities, and resource access must be governed separately.

## 9. WDEXE invocation model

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
7. checking that required interfaces are present and structurally compatible;
8. invoking the function and handling its result/lifecycle contract.

A WDEXE is a trigger/selector, not a general-purpose script and not a container for arbitrary code.

A WDLL may expose multiple public functions and may be referenced by multiple WDEXE definitions.

## 10. Drivers and other system modules

Drivers are intended to be installable WDLL modules rather than hardcoded device-driver implementations embedded in the kernel.

A driver does not need a WDEXE merely to be loaded. A system driver manager may discover, validate, load, initialize, and manage driver WDLLs through a dedicated driver lifecycle contract.

The fact that drivers and application code use the WDLL container does not mean they receive the same privileges. Driver authorization, hardware-resource ownership, memory access, interrupt handling, and isolation remain separate runtime/kernel design concerns.

Kernel-provided hardware infrastructure may still exist where required (for example, memory mapping, interrupt routing, and bus/resource enumeration). This does not make individual device-driver implementations part of the kernel.

## 11. Current repository state

The repository currently contains only preliminary WDLL-related work:

- The former preliminary `WDLL_HEADER` declaration was removed from legacy `Shared.h` because it had no code consumers and did not define a complete container ABI.
- `Editor/BuildManager.cs` compiles freestanding C/C++ sources and links an ELF64 shared object (`ET_DYN`).
- The editor does not yet package the ELF output into a functional WDLL.
- The kernel does not yet implement a WDLL loader, relocation/linking, symbol resolution, or module lifecycle.
- A WDEXE format and invocation runtime are not implemented.

No stable WDLL container header is currently published in the SDK. The ELF build output is not yet a loadable WinOS module simply because it is a shared object. A future container specification must define the complete header, manifest, payload layout, alignment, bounds, architecture identifiers, and compatibility rules before a public binary-format header is introduced.

## 12. Output buffer contract

Variable-sized output data uses an explicit output-buffer pointer and a capacity measured in bytes. The interface must declare the output buffer's direction, mutability, nullability, alignment, and lifetime according to Section 7.2.

### 12.1 Capacity and bounds

- Every output buffer must have an explicit byte capacity supplied by the caller.
- The callee must never write beyond that capacity.
- The callee must validate the capacity and all relevant size calculations before writing.
- The caller is responsible for supplying valid storage of at least the declared capacity and satisfying the required alignment.
- The interface must define the output's required size and any maximum supported size.
- A function must not assume that the buffer is large enough merely because its pointer is non-null.

### 12.2 Insufficient capacity

If the supplied capacity is insufficient:

- The function returns the designated buffer-too-small failure status.
- The function does not partially write the requested output buffer.
- If the interface provides a required-size output, that output reports the total capacity needed in bytes.
- The interface must explicitly guarantee that the required-size output is valid for this failure status. This is an exception to the general rule that output contents are undefined on failure.
- If the required size cannot be determined, the interface must define the alternative failure behavior.

The exact numeric value and encoding of the buffer-too-small status remain part of the status-code registry work.

### 12.3 Size-query operation

An interface may support querying the required output size before providing storage:

- The caller passes a null output-buffer pointer and zero capacity.
- This null/zero combination is valid only when the interface explicitly supports size queries.
- The function calculates and reports the required byte capacity without writing output data.
- On a successful size query, the required-size output is valid.
- The caller can then allocate storage and call the function again.
- The interface must define whether the required size can change between the query and the subsequent data-producing call; callers must still handle an insufficient-capacity result safely.

The size-query operation does not make arbitrary pointers nullable. It is an explicitly documented exception for that output-buffer parameter.

### 12.4 Zero-length buffers and overlap

- A zero-capacity buffer is valid only where the interface permits it, including the documented size-query case.
- A zero-capacity buffer must not be written.
- A zero-length buffer is distinct from a null pointer unless the interface explicitly defines their relationship.
- Input and output buffers must not overlap unless the interface explicitly permits overlap and defines the behavior.
- When overlap is permitted, the interface must specify the supported overlap pattern and the result semantics.

### 12.5 String output

- String output uses UTF-8.
- String lengths and capacities are measured in bytes.
- Null termination is not required unless the interface explicitly declares it.
- The interface must define whether the reported output length includes any terminator when one is required.

## 13. WDLL binary container and executable representation

For the initial x86-64 ELF target, the proposed WDLL executable representation is an ELF64 shared object (ET_DYN) identified as a .wdll module. The architecture-neutral WDLL specification and multi-architecture strategy are defined in Section 15.1.

The .wdll extension identifies a WinOS module; it does not imply that the executable representation must be an entirely custom machine-code format.

A WDLL package is expected to contain or reference:

- The ELF executable representation and its loadable program segments.
- WinOS-specific module metadata describing module identity, target, ABI declarations, dependencies, and framework-specific information.
- Import and export information needed for linking and interface validation.
- Relocation information required by the supported loading model.

The initial binary-format direction is an embedded WinOS ELF note, discoverable through program headers so it remains available when section headers are absent. For this initial format, the `.wdll` file is the ELF file itself; no separate outer wrapper is used. The exact note name/type, encoding, ELF feature subset, and package-validation rules remain implementation-format work.

### 13.1 Required metadata

The finalized metadata schema must provide, at minimum:

- Module identity and name.
- Target architecture and platform.
- Required ABI and interface properties.
- Exported symbols and their canonical identities.
- Imported symbols and their required interface properties.
- Module dependencies.
- Public class identities and required inheritance metadata.
- Module initialization and shutdown contract identifiers or entry points.

### 13.2 Versioning and unknown metadata
- Binary-format versioning is separate from module implementation and ABI versioning.
- Compatibility is based on actual required interface availability and binary compatibility, not version labels alone.
- Unknown optional metadata may be ignored.
- Unknown metadata declared as required must cause safe rejection.
- A module targeting an unsupported architecture or platform must be rejected.

### 13.3 Validation and trust

- The loader must validate file bounds, offsets, sizes, alignment, and segment descriptions before using them.
- Malformed structures, invalid references, out-of-bounds ranges, and prohibited segment overlaps must be rejected.
- Module contents must not be executed before the required structural validation and loading checks have succeeded.
- Digital signatures, provenance, trust policy, and privilege assignment remain separate open design work.

## 14. Linking and module loading architecture

The module-loading implementation is shared work between the kernel's memory/hardware primitives and the WinOS runtime's module-management policy. The kernel provides the mechanisms needed to map and protect memory; the loader/runtime performs module-format validation, dependency management, symbol resolution, relocation orchestration, and lifecycle management. The exact boundary between privileged loader code and runtime services must be defined before implementation.

### 14.1 Imports, exports, and dependencies

- WDLLs explicitly declare the symbols they export and import.
- Internal symbols are not externally resolvable unless explicitly exported.
- Each import identifies the required symbol and its canonical interface properties.
- Missing required imports cause loading to fail.
- An optional import may be absent only when the importing interface explicitly declares it optional and defines behavior for its absence.
- Dependencies are resolved before the dependent module is initialized.
- Circular dependencies must be detected and handled by a defined policy; they must not cause uncontrolled or partially ordered initialization.
- The runtime tracks active dependencies and references. A module must not be unloaded while another active module can still call or reference its code or data.

### 14.2 Compatibility validation

- The loader validates required symbols, metadata, and declared ABI properties.
- Unsupported or structurally incompatible interfaces are rejected before invocation.
- Version labels alone must not reject an otherwise structurally compatible interface.
- Structural validation cannot prove arbitrary implementation behavior; behavioral correctness remains the responsibility of the module and its testing.

### 14.3 Loading stages

The initial loader is expected to perform these stages in order:

1. Receive the WDLL and validate its container and metadata.
2. Verify target architecture and supported executable-format features.
3. Resolve and validate dependencies.
4. Allocate and map required segments through kernel memory-management facilities.
5. Apply supported relocations.
6. Resolve required imports and validate exports.
7. Establish required memory protections.
8. Invoke the module initialization contract.
9. Mark the module loaded and available only after successful initialization.

Any failure must prevent the module from becoming available and must trigger safe rollback of resources and state acquired during loading.

### 14.4 Memory protection and relocations

- Executable segments must not remain writable by default.
- Read-only segments must remain read-only.
- Writable data segments must have only the permissions they require.
- Enforce write-xor-execute (W^X) wherever the target's memory-management facilities support it.
- Only explicitly supported relocation types may be applied.
- Unsupported relocation types, invalid relocation targets, and out-of-bounds relocation writes must cause loading to fail.
- Relocations must be applied before module initialization code executes.

### 14.5 Initialization and unloading

- A WDLL must expose or declare a defined initialization contract before it can be initialized.
- Initialization receives any required runtime/module context through explicit, documented parameters.
- Initialization failure prevents the module from becoming available.
- Partial initialization must be rolled back safely according to the module lifecycle contract.
- Unloading remains cooperative as defined in Section 6.2.
- Module memory and resources must remain valid while active calls, objects, callbacks, or dependent modules can reference them.
- The loader/runtime must not release module memory until safe unloading has been established.

## 15. Architecture portability and supported targets

The WDLL architecture is platform- and architecture-neutral. Its module model, metadata concepts, symbol identity, visibility, lifecycle, ownership, error handling, and canonical interface rules must not depend on one processor architecture, executable format, bootloader, firmware, kernel implementation, or device category.

### 15.1 Supported architecture families

The initial supported architecture targets are:

- **x86-64**.
- **ARM 64-bit (AArch64 / ARM64)**.

AArch32 / ARM32 is a possible future target, but is not part of the initial support commitment. Other processor architectures are not currently targeted. Adding a target requires a defined ABI profile and implementation support; it must not require redesigning the architecture-neutral WDLL model.

Both initial targets use 64-bit execution environments and may use ELF64, but they have distinct machine identifiers, calling conventions, relocation rules, processor features, and ABI profiles. An x86-64 WDLL binary is not executable on AArch64, or vice versa. A module must identify its target architecture and ABI profile, and the loader must reject unsupported or mismatched targets before execution.

### 15.2 Architecture-specific ABI profiles

Each supported target must define a complete ABI profile covering, as applicable:

- Calling convention and register/stack usage.
- Pointer width and canonical scalar representations.
- Type alignment, structure layout, and byte order.
- ELF machine type, executable requirements, and supported relocation types.
- Required processor features and platform ABI properties.

The SDK, compiler/toolchain, Editor build and packaging pipeline, loader, and runtime must agree on the same target ABI profile. Architecture-specific implementation code may exist behind common WinOS interfaces.

### 15.3 Binary format and packaging portability

ELF64 ET_DYN is the initial executable representation for both initial targets, using the architecture-appropriate ELF machine type and relocation model. ELF is an initial implementation choice, not a mandatory property of the architecture-neutral WDLL specification.

For the initial format, WinOS-specific metadata is intended to be embedded in an ELF note. The note must be discoverable through loadable program-header information and must not depend solely on section headers, which may be absent from a runtime image. The exact note identity, encoding, alignment, and validation rules remain open binary-format work.

Initially, each WDLL binary targets one architecture/ABI profile. A future package may carry multiple architecture-specific binaries and let the loader select a compatible one, but multi-architecture packaging is not required for the initial implementation.

### 15.4 Source and implementation portability

The architecture aims to support three distinct forms of portability:

- **Specification portability:** the same WDLL concepts and contracts apply across supported targets.
- **Binary portability:** a binary runs only on systems implementing its exact compatible architecture and ABI profile; it is not assumed to run across different processor families.
- **Source portability:** developers can build the same or suitably portable source for different targets using the corresponding SDK and toolchain. Source portability does not guarantee identical binaries or eliminate architecture-specific code.

### 15.5 Device and host portability

WinOS and its modules must support capability-constrained and non-desktop devices, including computers, mobile devices, embedded systems, and specialized WINDROID products such as pianos and musical instruments.

A WDLL must not assume that its host provides a desktop display, keyboard, mouse, filesystem, conventional process model, large memory capacity, or any other optional facility. It must declare the interfaces and capabilities it requires. The host exposes only the facilities it supports, and a module may be loaded or invoked only when its required capabilities and interfaces are available.

Device-specific services such as audio, MIDI, physical key input, display, storage, and networking are exposed through defined interfaces where supported; they are not universal requirements of the WDLL runtime. Capability availability and authorization are separate from class visibility and symbol resolution.

The WinOS implementation may be configured for the resources and facilities of each device class. Supporting the same WDLL architecture across devices does not require every device to ship the same services, drivers, runtime components, or OS image.

## 16. Decisions recorded in this draft


| Topic | Current direction |
|---|---|
| WDLL unit | One independently loadable module |
| WDLL contents | May contain multiple classes and functions |
| Class identity | Namespace + fully qualified class name |
| Namespace ownership | Independent of WDLL/module ownership |
| Class identity stability | Stable across implementation changes |
| Compatibility | Based on required interfaces being present and compatible, not version labels |
| Calling convention | One standard per target architecture/platform |
| Current x86-64 convention | System V AMD64 ABI |
| Cross-WDLL language ABI | C-compatible ABI; C++ may be used internally |
| Cross-WDLL object exposure | Opaque handles by default |
| Cross-WDLL error reporting | Fixed-width status return; output parameters for results; no exceptions across boundary |
| Custom status codes | Allowed per module/subsystem, with collision-free declared identity and reserved WinOS ranges |
| Cross-WDLL strings | UTF-8, pointer plus explicit byte length; null termination not required |
| Pointer nullability | Non-null by default; nullable pointers must be explicitly declared |
| Pointer/buffer mutability | Read-only by default; writable access must be explicitly declared |
| Pointer lifetime | Borrowed for the call by default; retention and ownership transfer require explicit contracts |
| Pointer length units | Always bytes; typed-array element type/count are declared separately |
| Boolean representation | 8-bit value: `0` false, `1` true; other values invalid |
| Bitfields | Explicit unsigned storage units; declared bit offsets/widths; LSB-based numbering; no native compiler bitfields |
| Floating-point representation | IEEE 754 binary32 and binary64 |
| Byte order | Defined per target ABI; current x86-64 target is little-endian |
| Cross-WDLL structures | Canonical size/alignment/offsets; mandatory byte-sized `struct_size`; append-only extension; unknown trailing fields ignored |
| Parameter passing | Canonical scalar/handle by-value; structures and variable-sized data by explicit pointers; no variadic cross-WDLL functions |
| Parameter ordering | Declared signature order is preserved; any required context is an explicit parameter; no implicit ABI parameters |
| Function return values | Every cross-WDLL function returns fixed-width `WINOS_STATUS`; additional results use explicit output parameters |
| Parameter direction | Every parameter explicitly declares `in`, `out`, or `inout`; direction is not inferred |
| Caller initialization and output requirements | Caller initializes `inout`; pure `out` inputs are ignored; `out` is optional and nullable by default; null means not requested; `required out` must be non-null and written before success |
| Output parameters on failure | `out` and `inout` contents are undefined on failure unless the interface explicitly guarantees otherwise |
| Output parameters on failure | out and inout contents are undefined on failure unless the interface explicitly guarantees otherwise; insufficient-capacity may guarantee a required-size output |
| Output buffers | Explicit byte capacity; no writes beyond capacity; no partial output on insufficient capacity |
| Buffer size queries | Null pointer plus zero capacity only when explicitly supported; required byte size returned without output writes |
| WDLL executable representation | Architecture-specific ELF64 ET_DYN binaries for the initial x86-64 and AArch64 targets; the `.wdll` file is the ELF file itself, with WinOS metadata embedded in a program-header-discoverable ELF note and no outer wrapper |
| Module metadata | Identity, target, ABI, imports, exports, dependencies, public class and inheritance metadata, lifecycle contract |
| Module loading | Validate, resolve dependencies, map, relocate, link, protect memory, initialize, then publish as loaded |
| Loader responsibilities | Kernel supplies memory-management mechanisms; loader/runtime manages format validation, linking, dependencies, and lifecycle; exact privilege boundary remains open |
| Callback reentrancy | Non-reentrant by default; explicit interface opt-in must define permitted re-entry and safe state access |
| Callback cancellation | Successful cancellation prevents new invocations; in-progress callbacks finish unless a separate cooperative mechanism is defined |
| Callback registration limits | No universal ABI limit; each interface defines its registration policy and reports limit/resource failures |
| Callback registration ownership | Registering WDLL owns callback code and user-data lifetime; accepting WDLL owns the registration record and its internal resources |
| Callback registration failure | Atomic registration; failure leaves no active registration and the accepting WDLL cleans up partial resources |
| Callback replacement | Explicit operation; atomic success replaces the old registration, while failure leaves it unchanged |
| Callbacks during shutdown | Stop new registrations, cancel existing registrations, and wait for in-progress callbacks before releasing referenced resources |
| Object allocation/destruction | Creating WDLL owns allocation and destruction by default |
| Unloading | Cooperative request; WDLL may accept, defer, or ignore/refuse |
| Other lifecycle controls | Separate cooperative pause, resume, and restart requests |
| WDEXE purpose | Metadata trigger selecting a function to invoke |
| WDEXE code | No executable payload |
| WDEXE target | Explicitly public function |
| public | Externally accessible and eligible for WDEXE |
| protected | Defining class and derived classes, including across WDLL boundaries |
| private | Defining class only |
| Driver packaging | Drivers are WDLL modules |
| Driver launch | Driver manager lifecycle; WDEXE not required |
| Security | Visibility is separate from runtime authorization/capabilities |

## 17. Open design work

The following are deliberately not frozen by this draft:

1. **Class identity encoding and scope:** canonical name encoding/normalization, duplicate identity handling, and side-by-side identity resolution.
2. **Canonical interface type definitions:** boolean and floating-point representations are defined in Section 7.4; bitfield layout is defined in Section 7.5; canonical structure and pointer alignment rules are defined in Sections 7.2 and 7.3; maximum supported alignment remains open; extensible structures use the `struct_size` and append-only rules in Section 7.3.
3. **Pointer and buffer contract:** nullability is non-null by default and nullable use must be explicit; read-only by default with writable access explicitly declared; pointers are borrowed for the call by default; all pointer lengths are measured in bytes; alignment requirements are explicit; retained-pointer protocols and ownership-transfer mechanisms require explicit contracts; remaining validity rules must be specified.
4. **Function ABI details:** remaining target calling-convention details, exact status-code registry, and advanced memory ownership/retained-pointer protocols. Output-buffer capacity, size queries, and insufficient-capacity behavior are defined in Section 12.
5. **WDLL binary-format details:** exact WinOS metadata note name/type and encoding, supported ELF feature subset for x86-64 and AArch64, package layout, and complete validation rules. The current direction is architecture-specific ELF64 ET_DYN binaries with an embedded WinOS ELF note.
6. **Object linking details:** exact supported relocation types, import/export encoding, symbol-resolution scope, circular-dependency policy, and the boundary between kernel loader mechanisms and runtime module-management policy.
7. **WDEXE binary format:** encoding, target identity, optional arguments/configuration, and compatibility rules.
8. **Invocation lifecycle:** synchronous/asynchronous invocation, thread/context requirements, cancellation, return handling, and activity creation. Callback execution context, concurrency, and reentrancy are declared by each callback interface; subsystem-specific scheduling and synchronization guarantees remain to be defined.
9. **Module lifecycle:** initialization, shutdown, failure rollback, reference counting, unloading, and hot-reload policy.
10. **Driver contract:** registration, device matching, resource ownership, capabilities, and isolation.
11. **Trust model:** module provenance, signature policy, privilege assignment, and failure containment.

12. **Architecture-specific implementation details:** finalize the x86-64 and AArch64 ABI profiles, exact ELF machine/feature subsets and relocation support, and the embedded ELF-note identity/encoding. AArch32 remains a possible later target, not an initial requirement.\n\nThese items should be designed before implementing the loader/runtime ABI. The editor package builder and loader/runtime must implement the same finalized specification. The current repository state remains preliminary; these architecture decisions do not imply that a functional WDLL builder or loader already exists.