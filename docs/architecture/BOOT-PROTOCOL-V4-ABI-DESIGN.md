# WinOS Boot Protocol v4 — Resource Descriptor ABI Design

Status: ABI declarations, internal EFI resource inventory, and a separate v4 memory-map translator are implemented. The resource array and v4-translated map are validation-only; the active handoff remains v3. The v4 header producer, kernel v4 consumer, and resource-release behavior remain unimplemented.

## 1. Design goals

Protocol v4 adds explicit boot-producer resource descriptions so the kernel can validate resource ownership and apply safe lifetime gates. It must:

- Preserve the protocol-v3 structure and behavior byte-for-byte.
- Keep the common ABI independent of EFI types and services.
- Describe physical allocation extents, not expose firmware allocator internals.
- Make ownership and release conditions explicit.
- Fail closed: unknown values or ambiguous ranges are not reclaimable.
- Allow a v4 kernel to accept v3 handoffs conservatively.
- Never make a v3 kernel accept a v4 handoff accidentally.

## 2. Version identity and compatibility

Keep the existing v3 definitions unchanged:

- `WINOS_BOOT_PROTOCOL_MAGIC`: existing `WINOSBT3` value.
- `WINOS_BOOT_PROTOCOL_VERSION`: 3.
- `WINOS_BOOT_INFO`: existing 184-byte structure.

Add a distinct v4 identity:

- `WINOS_BOOT_PROTOCOL_MAGIC_V4`: `UINT64_C(0x345442534F4E4957)` (ASCII `WINOSBT4` in the protocol's existing little-endian magic convention).
- `WINOS_BOOT_PROTOCOL_VERSION_V4`: 4.
- `WINOS_BOOT_INFO_V4`: a separately declared structure.

Do not append fields to the existing `WINOS_BOOT_INFO` typedef, change its size, reinterpret its reserved fields, or change the v3 constants. The v4 structure repeats the v3 prefix fields in the same order and with the same types, then appends the v4 extension fields. This intentional duplication makes the two ABI layouts explicit and prevents a v3 build from silently changing.

A v4-aware kernel dispatches by magic and then validates the matching version and minimum header size. A v3 handoff is parsed using the v3 structure and has no resource descriptor array. A v4 handoff is parsed using the v4 structure. A v3-only kernel continues to reject v4.

## 3. Proposed v4 header layout

The first 184 bytes are identical to protocol v3. The v4 extension is:

| Offset | Field | Type | Required value / meaning |
|---:|---|---|---|
| 184 | `ResourceMapAddress` | `uint64_t` | Canonical virtual address of the descriptor array |
| 192 | `ResourceMapCount` | `uint64_t` | Number of descriptors; must be nonzero |
| 200 | `ResourceDescriptorSize` | `uint32_t` | Descriptor stride; at least 48 and a multiple of 8 |
| 204 | `ResourceMapFlags` | `uint32_t` | Reserved; must be zero |

Proposed ABI assertions:

- `offsetof(WINOS_BOOT_INFO_V4, ResourceMapAddress) == 184`
- `offsetof(WINOS_BOOT_INFO_V4, ResourceMapCount) == 192`
- `offsetof(WINOS_BOOT_INFO_V4, ResourceDescriptorSize) == 200`
- `offsetof(WINOS_BOOT_INFO_V4, ResourceMapFlags) == 204`
- `sizeof(WINOS_BOOT_INFO_V4) == 208`
- The v3 prefix fields retain every v3 offset, including `Framebuffer == 48`, `BootstrapMemory == 112`, and `ArchitectureDataAddress == 168`.

For v4, `HeaderSize` must be at least 208. Producers set it to `sizeof(WINOS_BOOT_INFO_V4)`. Consumers may accept a larger header only when every unknown extension byte is zero; otherwise they reject it. This permits a future append-only extension without silently accepting unknown semantics.

## 4. Proposed resource descriptor

Each descriptor describes one non-overlapping, page-granular physical allocation extent. It does not describe an arbitrary C object or a firmware pool suballocation.

Proposed C-compatible layout:

```c
typedef struct WINOS_BOOT_RESOURCE {
    uint64_t PhysicalBase;
    uint64_t VirtualBase;       /* Zero if not mapped at handoff. */
    uint64_t Size;
    uint32_t Kind;
    uint32_t Ownership;
    uint32_t ReleaseCondition;
    uint32_t Flags;             /* Reserved; must be zero in v4. */
    uint64_t Reserved;          /* Must be zero in v4. */
} WINOS_BOOT_RESOURCE;
```

Required ABI properties:

- Size: 48 bytes.
- Alignment: 8 bytes.
- `PhysicalBase` and `Size` are page-aligned; `Size` is nonzero.
- `VirtualBase == 0` means the extent is not mapped at handoff. Otherwise it is page-aligned and canonical for the complete range.
- Physical and virtual end calculations must be checked for overflow.
- Physical extents must not overlap one another.
- Nonzero virtual extents must not overlap one another.
- A descriptor's virtual range, when supplied, maps the same physical backing described by the descriptor.
- `Flags` and `Reserved` must be zero in v4.
- The descriptor array address must be 8-byte aligned, canonical, fully readable under the incoming address space, and remain readable until validation and copying are complete.

The array stride may be larger than 48 for forward-compatible extension. It must be a multiple of 8, and every byte beyond the known 48-byte descriptor must be zero until a later protocol revision assigns meaning to it.

## 5. Resource kinds

Proposed common enum values:

| Value | Name | Meaning |
|---:|---|---|
| 1 | `WINOS_BOOT_RESOURCE_KERNEL_IMAGE` | Physical pages backing the loaded kernel image |
| 2 | `WINOS_BOOT_RESOURCE_PRODUCER_STACK` | Producer/firmware transition-stack pages |
| 3 | `WINOS_BOOT_RESOURCE_PRODUCER_PAGE_TABLES` | Producer-created page-table storage |
| 4 | `WINOS_BOOT_RESOURCE_BOOT_INFO` | Pages backing the boot-info allocation |
| 5 | `WINOS_BOOT_RESOURCE_MEMORY_MAP` | Pages backing the WinOS memory-region array |
| 6 | `WINOS_BOOT_RESOURCE_ARCHITECTURE_STATE` | Pages backing the architecture-state allocation |
| 7 | `WINOS_BOOT_RESOURCE_BOOTSTRAP_ARENA` | Kernel bootstrap arena |
| 8 | `WINOS_BOOT_RESOURCE_PRODUCER_METADATA` | Other producer metadata allocation extents |
| 9 | `WINOS_BOOT_RESOURCE_OTHER` | Explicitly identified producer allocation not covered above |

Kinds describe purpose only. They do not encode EFI memory types, protocol handles, page-table formats, or firmware-specific allocator metadata.

A producer may use multiple descriptors of the same kind. A resource kind does not imply ownership or a release condition.

Unknown kinds are invalid in the initial v4 revision and cause the handoff to be rejected. A future protocol revision may add kinds explicitly; an older v4 consumer must not guess their meaning.

## 6. Ownership values

Proposed enum:

| Value | Name | Meaning |
|---:|---|---|
| 1 | `WINOS_BOOT_OWNERSHIP_PRODUCER` | Producer-owned at handoff; kernel may use only as specified and must wait for its release gate |
| 2 | `WINOS_BOOT_OWNERSHIP_KERNEL` | Ownership transferred to the kernel before handoff; producer must no longer access or modify it |
| 3 | `WINOS_BOOT_OWNERSHIP_SHARED_READ_ONLY` | Both sides may read during the defined handoff window; neither may mutate it |

Ownership describes the state at the instant of handoff. It is not inferred from the physical memory-map type.

For a producer-owned resource, the kernel must not repurpose its pages until the release condition is met and all live dependencies have been removed.

For a kernel-owned resource, the producer must have relinquished all references before entering the kernel. Its release condition must be `NEVER_AUTOMATIC`; its later lifetime is managed by the kernel's own allocator and subsystem rules.

A shared-read-only resource must use `NEVER_AUTOMATIC` in v4. The current protocol does not define a general ownership-promotion handshake, so a shared resource cannot be automatically reclaimed.

Unknown ownership values are invalid.

## 7. Release-condition values

Proposed enum:

| Value | Name | Meaning |
|---:|---|---|
| 0 | `WINOS_BOOT_RELEASE_NEVER_AUTOMATIC` | No automatic reclamation based solely on this descriptor |
| 1 | `WINOS_BOOT_RELEASE_AFTER_HANDOFF_CONSUMED` | Kernel has copied/consumed the resource's handoff data and has no remaining references |
| 2 | `WINOS_BOOT_RELEASE_AFTER_STACK_TRANSITION` | Kernel is no longer executing on or referencing the producer transition stack |
| 3 | `WINOS_BOOT_RELEASE_AFTER_ADDRESS_SPACE_TRANSITION` | Kernel-owned address-space root is active and producer page-table storage is no longer referenced |
| 4 | `WINOS_BOOT_RELEASE_AFTER_EXPLICIT_KERNEL_RELEASE` | Kernel has completed a resource-specific teardown and explicitly authorized release |

Release conditions are minimum gates, not commands to free memory. The kernel must independently prove the condition and check for remaining references, mappings, stack frames, page-table dependencies, DMA activity, or subsystem use.

A descriptor with an unknown release condition is invalid. A kernel must not guess that an unknown value means immediate or safe release.

## 8. Physical-memory map relationship

The existing `WINOS_MEMORY_REGION` array remains unchanged in v4. It continues to classify broad physical ranges as usable, reserved, bootloader-reclaimable, ACPI-reclaimable, MMIO, or bad.

The resource array adds allocation identity and lifetime information; it does not override the memory map.

Rules:

1. A producer-owned resource must be covered by memory-map regions that do not classify it as general usable RAM at handoff.
2. A kernel-owned resource must also be reserved from general PMM allocation at handoff, even though the kernel owns it.
3. MMIO and bad-memory ranges can never become general RAM through a resource descriptor.
4. A descriptor cannot make an otherwise reserved, MMIO, ACPI-reclaimable, or bad range usable.
5. A resource descriptor cannot override a memory-map classification conflict. Conflicts fail validation.
6. Reclamation may add pages to the PMM only when the physical-memory map permits that class of memory to be reclaimed and the kernel has proved the descriptor's release gate.
7. The PMM must not free a page that intersects any still-live resource extent.

The EFI producer's separate v4 translator now implements an explicit policy for loader allocations: exact `EfiLoaderData` extents covered by producer-owned descriptors with a defined release gate may be translated to `WINOS_MEMORY_BOOTLOADER_RECLAIMABLE`; kernel-owned, shared-read-only, and never-automatic resource extents remain reserved. The translator splits EFI descriptors at resource boundaries, validates that every resource extent is covered by compatible EFI loader/boot-services descriptors, and leaves untracked loader-data gaps reserved. Existing `EfiBootServicesCode/Data` classification is preserved outside resource overrides. The descriptors still gate when reclaimable pages may actually enter the PMM. This v4-only path does not alter the existing v3 translator and is currently exercised only as an internal validation pass.

A descriptor is page-granular because the PMM manages pages. Firmware pool suballocations must not be emitted as overlapping descriptors. The producer must coalesce allocations sharing backing pages into a single non-overlapping page extent, normally classified as `PRODUCER_METADATA`, and use the most conservative release condition needed by any object in that extent. The producer must not claim a page as independently reclaimable while another allocation sharing that page remains live.

This coalescing rule is especially important for EFI `AllocatePool` allocations, which are not guaranteed to be page-aligned or independently page-backed. The common ABI describes page extents, not the pool allocator's internal objects.

## 9. Required v4 kernel validation

Before dereferencing any descriptor, validate the v4 header and the complete descriptor-array span:

- Correct v4 magic and version.
- `HeaderSize >= 208`; known extension fields present.
- All unknown header extension bytes zero.
- `ResourceMapAddress` nonzero, 8-byte aligned and canonical.
- `ResourceMapCount` nonzero and representable by the kernel.
- `ResourceDescriptorSize >= 48` and divisible by 8.
- Checked multiplication of count by stride and checked end-address arithmetic.
- Entire descriptor array readable under the incoming page tables.
- Every descriptor's size, alignment, ranges, reserved fields, kind, ownership, release condition and flags valid.
- Physical ranges within the supported physical-address limit and fully covered by the supplied memory map.
- No physical overlap between descriptors.
- No virtual overlap between nonzero mapped ranges.
- No conflicting classification between resource descriptors and the physical-memory map.
- Required architecture-specific resources present for the selected boot path.
- Critical ranges do not conflict with kernel image, bootstrap arena, active stack, boot info, memory map, architecture state, or framebuffer backing.

The consumer must also impose a reasonable implementation limit on descriptor count before allocating or copying the array. Count and stride arithmetic must be validated before applying that limit or reading entries.

Malformed or ambiguous descriptors fail closed. A required resource that cannot be validated rejects the handoff. Unknown resource kinds are invalid under the initial v4 specification; the consumer rejects the handoff rather than silently ignoring an entry.

## 10. Current EFI producer mapping

The current EFI source uses both page allocations and pool allocations:

- The kernel image is allocated with `AllocatePages` as `EfiLoaderCode`.
- The bootstrap arena is allocated with `AllocatePages` as `EfiLoaderData`.
- The dedicated kernel stack and its guard pages are allocated together with `AllocatePages`. The producer inventory now represents the lower guard, usable stack, and upper guard as three separate descriptors.
- The extra producer page-table storage is allocated separately by the x86-64 page-table setup.
- Boot info, the WinOS memory-region array, architecture state, and the resource descriptor array now use exact page-backed allocations. The EFI memory-map scratch buffer and temporary metadata still use `AllocatePool`; pool-backed live storage is not individually inventoried and remains reserved.

The current producer tracks the exact page extents of its page allocations and describes them without overlap. It deliberately leaves pool-backed live storage untracked and reserved rather than guessing the pool allocator's backing pages. The page-backed resource descriptor array describes its own backing pages. Temporary pool objects already freed before handoff are not described as live resources. If a future producer begins tracking pool-backed resources, it must first coalesce shared backing pages into non-overlapping extents and retain each page until every object sharing it is no longer needed.

The EFI producer must construct the final resource array and all its backing allocations before the final `GetMemoryMap` / `ExitBootServices` attempt. If any allocation changes the firmware memory map, the producer must reacquire the map and rebuild the translated memory map and resource metadata before retrying `ExitBootServices`.

No EFI service pointer or EFI descriptor is exposed to the kernel.

## 11. v3-to-v4 kernel behavior

A future v4-aware kernel should support both formats:

- **v3:** Validate and boot using the existing v3 rules. Do not infer per-allocation release rights. Keep the existing conservative behavior for producer allocations.
- **v4:** Validate the v4 header, resource array and cross-consistency rules before using release conditions.
- **Unknown version/magic:** Reject.
- **Malformed v4 resource array:** Reject the v4 handoff; do not silently downgrade it to v3.

A v4 producer must not send v4 to a v3-only kernel. Supporting both protocols in one kernel does not make the v4 ABI backward-compatible with older kernels.

## 12. ABI assertion coverage

The shared header now asserts, in C- and C-compatible form:

- v3 `WINOS_BOOT_INFO` remains 184 bytes with all current offsets unchanged.
- v4 `WINOS_BOOT_INFO_V4` is 208 bytes with the extension offsets listed above.
- `WINOS_BOOT_RESOURCE` is 48 bytes with offsets 0, 8, 16, 24, 28, 32, 36 and 40.
- Fixed-width integer sizes remain 8 and 4 bytes as appropriate.

The declaration commit includes these layout checks. The integration audit additionally verifies that the current v3 producer and consumers remain unchanged.

## 13. ABI review findings and required decisions

The initial proposal review identified three rules that must be treated as normative before implementation:

1. **EFI memory-map translation:** the current v3 EFI translator maps `EfiBootServicesCode/Data` to bootloader-reclaimable, but maps `EfiLoaderCode/Data` through the default reserved case. Since current kernel, stack, arena, page-table and protocol allocations use loader allocation types, a v4 producer cannot reclaim inventoried loader pages unless it adds the explicit v4 translation policy in Section 8. The v3 translator remains unchanged.
2. **Unknown resource kinds:** the initial v4 revision rejects unknown kinds. It does not both reject unknown descriptors and silently retain a non-required unknown descriptor; the former is the consistent fail-closed rule.
3. **Self-description and guard pages:** the descriptor array must describe its own backing pages, and the usable kernel stack must not claim that unmapped guard pages share its mapped virtual range. Pool pages are coalesced, and guard pages are represented separately.

These points are normative constraints. The current EFI producer implements page-backed self-description, separate guard-page descriptors, and the v4-only translation policy internally; v4 header emission and kernel consumption remain gated.

## 14. Explicit non-goals

This design does not:

- Modify protocol v3 or its current 184-byte structure.
- Expose the internal resource inventory through a v4 boot-info header or enable v4 handoff to the current v3-only kernel.
- Implement the kernel v4 consumer or change the PMM's current reclaim behavior.
- Reclaim the current separate 128-page producer page-table allocation.
- Claim that the current EFI producer tracks pool-backed or every possible producer resource extent.
- Define a general ownership-transfer handshake after boot.
- Define DMA/IOMMU ownership, runtime firmware services, ACPI table lifetime, or device-memory reclamation.
- Change the current x86-64 entry ABI, PE image format, or framebuffer requirement.

## 15. Source basis

The design was checked against the current `main` branch versions of:

- `Boot/WinOSBootProtocol.h` — v3 constants, structure layout, memory-map types and bootstrap contract.
- `EFI/main.c` — current EFI page/pool allocations, memory-map translation and handoff construction.
- `WINOS_BOOTLOADER_CONFORMANCE_X64.md` — current x86-64 entry and mapping requirements.
- `Kernel/Memory/PhysicalMemoryManager.cpp` — current conservative PMM initialization and memory-type handling.
- `docs/architecture/BOOT-RESOURCE-OWNERSHIP.md` — ownership and release-gate rationale.

The ABI declarations are implemented in the shared header. The EFI producer has an internal resource inventory and v4 memory-map translation path, but still emits v3. The kernel v4 consumer and runtime resource-release behavior must be reviewed and implemented separately before v4 handoff is enabled.
