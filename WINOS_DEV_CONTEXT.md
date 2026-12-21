# WinOS-Base Development Context

Last updated: 2026-12-21

This document records the current architecture, implementation boundaries, and development workflow. Repository code remains the source of truth for what is implemented.

## Project identity and boundaries

- **WinOS-Base** and **WinOS** are distinct projects.
- WinOS-Base is the foundational layer for the future WINDROID ecosystem; it is not the complete end-user OS.
- The full proprietary WinOS product is planned as WinOS-Base plus **WinOS-Studio**.
- **WinOS-Studio** is the future Application Studio. It is not part of this repository.
- **WinOS-Editor** is the Framework Studio: a development environment for authoring WinOS frameworks. It is not the Application Studio.

The conceptual analogy:
- WinOS-Kernel provides low-level system capabilities, comparable to an engine.
- WinOS-Editor provides IDE and framework-authoring tools.
- WinOS-Studio will eventually use proprietary frameworks to create applications.

## Current solution projects

The current `WinOS.sln` contains four projects:

| Project | Responsibility | Current implementation |
|---|---|---|
| `WinOS-EFI` | UEFI bootloader and firmware-to-kernel handoff | C / UEFI; built through the VisualUefi and EDK II environment |
| `WinOS-Kernel` | Freestanding system kernel | C++20 and x86-64 assembly |
| `WinOS-SDK` | Public header surface | Early header-only project; currently includes graphics framebuffer definitions |
| `WinOS-Editor` | Framework-authoring development environment | C# / WPF on .NET 10 Windows |

WinOS-SDK is a supporting solution project, not a replacement for the kernel and not proof that a complete public API is already available.

When giving implementation instructions, always identify the exact subproject and file path. Do not invent directories or assume that a file exists; inspect the current repository first.

## Important architecture rules

- Keep WinOS-EFI, WinOS-Kernel, WinOS-SDK, and WinOS-Editor responsibilities separate.
- `Boot/WinOSBootProtocol.h` is the firmware- and bootloader-independent EFI-to-kernel ABI. EFI is only the first producer; future loaders must implement this WinOS-owned contract.
- Do not put framework APIs, editor-specific types, EFI descriptors, or future .wdll packaging details into the boot protocol.
- `Shared.h` is transitional compatibility for the legacy handoff and still contains legacy WDLL definitions. Do not treat it as the long-term boot ABI or redesign the WDLL format as part of boot migration.
- Boot protocol v3 is the current approved handoff ABI. It includes generic WinOS memory regions, a supplied bootstrap-memory arena (including bitmap and page-table-pool ranges), and an architecture-data pointer. The x86-64 architecture state describes the active page-table root, recursive mapping index, firmware-stack range, and dedicated kernel-stack range.
- The boot producer must map the complete bootstrap arena read/write and keep the memory map, boot info, architecture data, kernel image, and active stack accessible at handoff. The framebuffer is usable only when its mapped and writable flags are both set.
- EFI reserves the protocol-v3 bootstrap arena before the final memory-map query. Its bitmap size is derived from the highest physical address in the EFI map; the arena contains page-aligned bitmap storage and a 128-page page-table pool.
- EFI now constructs initial four-level x86-64 page tables. The root page occupies the first page of the bootstrap pool; 128 additional live page-table pages are allocated separately, outside that pool. The root has a recursive mapping at PML4 index 510. Remaining pages in the bootstrap pool are reserved for kernel-created tables.
- The initial EFI mappings cover the kernel image, boot info, WinOS memory-region array, architecture state, complete bootstrap arena, active firmware-stack window, dedicated kernel stack, external page-table pages, and framebuffer. These early mappings are identity mappings; this does not grant the kernel permission to assume arbitrary RAM is identity-mapped.
- The framebuffer is mapped writable with page-level cache-disable enabled, and its protocol flags are set only after the mapping is established. Kernel PE headers are mapped read-only/NX; sections receive page-level permissions from their PE characteristics. Writable+executable sections and overlapping/page-sharing sections are rejected. NX support is detected and EFER.NXE is enabled before any NX PTEs are installed; CR0.WP is also enabled so supervisor writes respect read-only mappings. The loader still uses identity mappings for the initial handoff, but now allocates a dedicated 64 KiB kernel stack, maps it read/write/NX, and switches to it before kernel initialization. The firmware stack remains mapped only across the transition.
- EFI constrains kernel fallback, arena, and external page-table allocations to the lower canonical address range. The current x86-64 path rejects LA57 and PCID modes because the VMM does not manage them yet.
- The kernel must consume only WinOS protocol structures and must not include or parse EFI/UEFI types. The EFI adapter translates firmware data into this ABI.
- `Kernel/Boot/KernelEntryV2.cpp` runs `RunPmmBasicTest()` immediately after protocol PMM initialization and before VMM initialization. It checks two distinct page allocations and alignment, rejects an unaligned free and an out-of-range free, verifies a freed page cannot be freed twice, and releases both allocated pages. The user confirmed the test passes in both QEMU/OVMF and on real hardware; the test emits `KM:PMMTEST:BEFORE` and `KM:PMMTEST:OK` markers. This is a focused allocator behavior test, not exhaustive PMM stress or concurrency testing.
`Kernel/Boot/KernelEntryV2.cpp` includes `RunPmmInputValidationTests()`, an isolated synthetic-input suite that constructs local PMM instances rather than modifying the live allocator. It covers a valid map and rejection of null/empty region inputs, invalid strides, null bitmap, unaligned bitmap physical address, zero/undersized bitmap, non-canonical bitmap virtual address, reserved/unknown region metadata, invalid type, overflowing/unaligned regions, overlap, empty physical maps, physical-address-limit overflow, and bitmap backing outside a reserved region. It emits `KM:PMMPREFLIGHT` markers and runs after the live PMM initializes but before its basic allocation test. The 4 KiB aligned test bitmap uses static storage rather than the kernel stack, avoiding MSVC's freestanding `__chkstk` dependency. The user confirmed a clean Release x64 build and QEMU/OVMF run pass: all 20 PMM preflight assertions passed, including `null-bitmap`, and the complete boot-preflight, framebuffer preflight, PMM/VMM regression, effective-memory-permission, framebuffer pixel, and controlled CPU fault suites also passed through `KM:CPU:FAULTTEST:COMPLETE`. This is QEMU/OVMF validation only; do not infer a new real-hardware run.
- The protocol-based PMM under `Kernel/Memory/PhysicalMemoryManager.h/.cpp` is connected to `KernelMainV2`. It initializes directly from `WINOS_BOOT_INFO`, validates the boot-info header, region-array stride and ranges, and uses the producer-supplied bitmap in the bootstrap arena. It consumes only WinOS memory-region classifications. Allocation is currently a simple linear scan and is intended for the early single-core kernel.
- The x86-64 VMM backend under `Kernel/Architecture/x86_64/VirtualMemoryManager.h/.cpp` is connected to `KernelMainV2`. It validates the v3 x86-64 architecture state, accesses existing page-table levels through the recursive mapping, allocates new table pages from the supplied bootstrap pool, and exposes 4 KiB map/unmap/translate operations. Its recursive-address formulas follow the four-level recursive-map layout; the recursive PML4 slot is reserved from ordinary mapping operations and is required to be NX. For ordinary mappings, newly allocated intermediate entries receive the permissions required by the requested leaf mapping. Existing intermediate entries are never widened: `EnsureTable` rejects a mapping if an existing parent lacks a required Writable or User bit, and it never clears inherited NX. Required Writable/User parent permissions are derived from the requested leaf flags, so read-only supervisor leaves can be mapped beneath existing read-only or supervisor-only parents. This fail-closed policy prevents a new mapping from activating dormant Writable/User bits in unrelated descendant leaves. A future user address-space constructor must deliberately establish user-accessible parent levels before adding user leaves. An NX parent rejects executable mappings, while RW+NX mappings remain valid beneath it. A new `RunVmmPermissionRegressionTests` suite now injects an NX bit into the test branch's PML4 entry, verifies executable mappings are rejected without changing that parent, verifies RW+NX mappings remain allowed beneath it, and restores the original entry. It also checks that RW+NX and read-only executable sibling leaves coexist, and that adding a user mapping after a supervisor mapping does not make the earlier leaf user-accessible. Each assertion emits a named PASS/FAIL line through the kernel serial debug-port writer; the suite emits explicit BEFORE/COMPLETE/OK/FAIL markers. The user confirmed the Release x64 build and QEMU/OVMF run pass with the new named assertions enabled. x86-64 combines permissions across the hierarchy: writable and user access require permission at every level, while NX at any level blocks execution. Thus a read-only or supervisor-only leaf remains restrictive even when its parents are permissive. The EFI page-table builder also creates present+writable, supervisor, NX-clear parent entries; its final page-table audit verifies those parent assumptions for each checked mapping as well as the leaf permissions. The VMM now exposes `QueryPageFlags` for raw leaf flags and `QueryEffectivePageFlags` for the effective Present/Writable/User/NoExecute permissions combined across all four levels. The existing leaf-flag self-tests have passed in QEMU/OVMF and on real hardware. New effective-permission assertions cover writable+NX, read-only executable, read-only+NX, user-accessible leaves, and supervisor-only leaves beneath a user-accessible parent; the user confirmed the full VMM test suite passes in QEMU/OVMF. These checks validate page-table bookkeeping and effective permission calculations. Separate QEMU-only controlled tests now also confirm actual CPU enforcement for supervisor write protection and NX instruction fetch; they do not yet exhaustively test every mapping class or aliasing scenario. Both the kernel VMM and EFI mapper reject conflicting duplicate virtual mappings. The EFI mapper permits an exact duplicate only when both the physical address and all non-address flags match; it no longer ORs flags into an existing entry. This preserves legitimate shared pages among EFI pool allocations (BootInfo, the region array, and architecture state are all mapped with the same writable+NX flags) without allowing a later mapping to broaden permissions. Neither mapper tracks physical-frame aliases, so W^X is enforced per virtual mapping rather than globally across all aliases. The VMM does not support large pages or reclaim empty page-table levels, and the early implementation is not synchronized for concurrent callers. Kernel image section permissions are derived from PE characteristics; writable-executable sections are rejected. The kernel VMM accepts read-only executable and read-only NX leaves, and requires NX whenever a leaf is writable.
- `Kernel/Boot/KernelEntryV2.cpp` contains `KernelMainV2(const WINOS_BOOT_INFO*)`, which activates the GDT and IDT, verifies CPU permission prerequisites, initializes the protocol PMM and x86-64 VMM, validates the mapped/writable framebuffer descriptor, and draws staged framebuffer diagnostics plus a center pixel. The current C-01 `KernelStartV2(boot_info, root_physical, kernel_stack_top, recursive_index)` receives the private four-register entry envelope, validates scalar values without dereferencing boot-info, checks supported paging/protection modes, disables interrupts, flushes stale global TLB entries by toggling PGE when needed, and installs the producer CR3 while retaining the firmware stack. It then verifies the recursive root and page-by-page identity mappings/permissions for boot-info, architecture state, firmware stack, dedicated kernel stack, bootstrap arena, memory map, and framebuffer before switching to the dedicated stack and calling `KernelMainV2`. The new C-01 source path is committed but has not yet been built or QEMU-tested by the owner; do not infer validation from the older pre-C-01 boot results. The CPU permission-prerequisite check emits named PASS/FAIL markers and halts if either enforcement prerequisite is absent. The user confirmed the Release x64 build and QEMU/OVMF run pass, with both `CR0.WP` and `EFER.NXE` reported enabled. This confirms configuration only, not actual CPU permission-fault behavior. The controlled QEMU-only fault harness has been validated in Release x64 under QEMU/OVMF. The IDT dispatcher resumes only a page fault whose vector, masked error-code bits, and CR2 address match an explicitly armed expectation. The assembly path restores saved registers and uses IRETQ only for that verified test case; unexpected exceptions still publish the crash record and halt. The kernel test writes through a supervisor read-only mapping (expected page-fault error low bits 0x03), then attempts instruction fetch from an NX mapping (expected low bits 0x11). Both expected faults were observed, recovered through dedicated stubs, and their mappings/allocations were cleaned up. The user confirmed all test markers pass. Keep intentional fault tests QEMU-only; do not run them on real hardware. A follow-on kernel-side effective-permission inventory has been added to `Kernel/Boot/KernelEntryV2.cpp`. It checks every page in the boot-info, memory-map, bootstrap-arena, firmware-stack, dedicated-kernel-stack, and framebuffer ranges, plus representative kernel code, read-only data, writable data, and the active stack page. It expects code to be read-only/executable, const data read-only/NX, and writable regions read/write/NX. The new `KM:MEMPERM:*` assertions passed Release x64 build and QEMU/OVMF validation. The user confirmed all region checks passed, including code, read-only data, writable data, active stack, boot metadata, firmware/kernel stacks, bootstrap arena, and framebuffer.
- The PE entrypoint remains `KernelMain`, but its private call signature now receives four Microsoft x64 arguments: boot-info pointer (RCX), producer root physical address (RDX), dedicated kernel-stack top (R8), and recursive mapping index (R9). It does not dereference the boot-info pointer or inspect its magic before the producer CR3 is installed and the pre-VMM verifier proves the mapping. The v3 in-memory structure remains unchanged; the legacy `BOOT_CONFIG` compatibility path is not part of this four-argument v3 entry.
- The user has confirmed successful QEMU/OVMF and real-hardware boots with the protocol-v3 EFI handoff, CR3 transition, dedicated kernel-stack switch, GDT/IDT activation, PMM/VMM initialization, staged framebuffer markers, and all six framebuffer test pixels. This exercises the active W^X image mappings during boot, but does not constitute exhaustive permission-fault testing or prove hardware enforcement for every mapping class.
- The dedicated kernel stack reserves 18 contiguous EFI pages: 16 usable pages (64 KiB) between one-page lower and upper guard regions. Only the usable stack is mapped RW/NX; the EFI loader verifies both guard virtual pages have no present mapping before handoff. The full allocation remains reserved in the firmware memory map. The user confirmed the EFI build and QEMU/OVMF boot pass with these guard checks enabled.
- Kernel APIs should be implemented in the kernel first. SDK declarations must match real implementations; do not publish speculative interfaces.
- The user intends to implement/expose kernel APIs directly. Do not pre-emptively create an export/import system or broad API framework unless requested.
- Do not add WinOS-Studio to WinOS-Base.
- Avoid broad rewrites and unnecessary infrastructure. Preserve working behavior and make narrow, verifiable changes.

## Current repository layout

```text
WinOS-Base/
|-- EFI/       UEFI loader
|-- Kernel/    freestanding kernel and low-level subsystems
|-- SDK/       public headers
|-- Editor/    framework-authoring IDE
|-- Build/     OVMF and virtual-drive test resources
|-- Shared.h   EFI-to-kernel boot contract
|-- WinOS.sln
```

The repository currently tracks a prepared virtual-drive fixture under `Build/VirtualDrive/`. EFI and kernel post-build events copy build outputs into this directory. Treat these files as test-fixture artifacts until the boot workflow is deliberately changed.

## WinOS-Editor status

WinOS-Editor is a C# WPF application targeting `net10.0-windows`. It uses AvalonEdit and clangd-based C++ language services.

Implemented editor areas include:
- Framework project metadata and project/source-file navigation.
- C++ source editing and syntax highlighting.
- Automatic indentation and bracket/quote pairing.
- Code completion through clangd.
- Live diagnostics and a warnings/errors panel with source navigation.
- Signature-help request integration.
- Framework and project hierarchy views.
- Build/toolchain scaffolding.

The editor's build pipeline is still evolving. Do not claim complete framework linking, WDLL packaging, or a finished end-to-end framework toolchain unless the current code and tests demonstrate it.

Relevant paths include:
- `Editor/MainWindow.xaml` and `Editor/MainWindow.xaml.cs` — main UI and behavior.
- `Editor/Analysis/` — clangd and code-analysis integration.
- `Editor/BuildManager.cs` and `Editor/ToolchainConfig.cs` — current framework build implementation/configuration.
- `Editor/wdfp.cs` — framework project model.
- `Editor/Templates/` — starter source templates.
- `Editor/toolchains/` — toolchain discovery/support.

The user has confirmed earlier editor functionality (including completion and diagnostics) working locally. Do not claim that newly changed code has been built or tested unless the user confirms it or a real build is performed.


## Kernel exception infrastructure

- The active GDT includes a 64-bit TSS descriptor. The TSS IST1 points to a dedicated 16 KiB double-fault stack, and the task register is loaded during `InitGDT()`.
- The active IDT installs exception stubs for vectors 0–31, preserves CPU-pushed error codes where applicable, normalizes the stack frame, saves general-purpose registers, and dispatches to `ExceptionDispatch()`.
- The dispatcher records the exception vector, error code, instruction pointer, code segment, flags, exception name, and saved general-purpose context in `WinOSExceptionCrashRecord`. The crash signature is published last.
- A controlled INT3 test reached the completed crash-record publication point. The temporary test define and exception serial checkpoints have since been removed; the optional guarded INT3 hook remains disabled by default.
- This does not prove every exception vector or actual double-fault recovery. The exception path halts after recording; there is no crash-screen/recovery path, IST guard page, or SIMD/FPU-state capture. A fault while handling a double fault can still lead to a triple fault.

## Kernel and boot status

- WinOS-EFI loads the kernel and prepares the protocol-v3 handoff, including the memory map, bootstrap arena, initial page tables, architecture state, firmware-stack transition window, dedicated kernel-stack mapping, and framebuffer mapping.
- The EFI loader passes `WINOS_BOOT_INFO*` to the existing PE entrypoint. The kernel dispatches to the v3 path by magic; the legacy `BOOT_CONFIG` path remains as a compatibility fallback.
- The v3 kernel path activates GDT/IDT, initializes its protocol PMM/VMM, validates the framebuffer, and draws staged boot markers plus the center pixel. The existing legacy path still initializes its earlier graphics implementation.
- The kernel is still an early foundation, not a complete operating system.
- QEMU with OVMF is the intended safe boot-test environment. A successful Visual Studio build does not prove the image boots.
- Before expanding APIs, establish a reproducible baseline boot and inspect the actual current PMM/VMM and graphics implementation.

Known legacy implementation areas include:
- `Kernel/CrucialInternals/PMM.h` — legacy EFI-map PMM, retained only for the legacy `BOOT_CONFIG` entry path
- `Kernel/Memory/PhysicalMemoryManager.h` and `.cpp` — WinOS-protocol PMM connected to `KernelMainV2`
- `Kernel/CrucialInternals/VMM.h` — legacy x86-64 VMM, retained only for the legacy `BOOT_CONFIG` entry path
- `Kernel/Architecture/x86_64/VirtualMemoryManager.h` and `.cpp` — recursive-map x86-64 backend connected to `KernelMainV2`
- `Boot/WinOSBootProtocol.h` — approved v3 handoff ABI
- `Kernel/Graphics/Graphics.h/.cpp` — legacy framebuffer API accepting `BOOT_CONFIG`; the protocol-v3 path currently performs only direct framebuffer bring-up writes and does not initialize this API.
- `Kernel/main.cpp` — generic PE entrypoint; its legacy `BOOT_CONFIG` branch still uses the legacy PMM/VMM/graphics implementation.

Do not assume these systems are production-ready. Validate them before designing higher-level interfaces.

## Toolchain and build notes

- Visual Studio is the primary solution/project environment.
- WinOS-EFI relies on the external VisualUefi / EDK II setup.
- WinOS-Kernel is built as a freestanding native binary in the Release x64 configuration.
- WinOS-SDK is header-only and should remain a utility project until it has actual buildable source or generated artifacts.
- WinOS-Editor uses .NET 10 Windows and user-installed LLVM/clangd. Do not bundle LLVM.
- The repository's `.gitignore` excludes Visual Studio state, user settings, and generated build/intermediate output.
- The prepared `Build/VirtualDrive/` fixture is currently retained in version control.

## Repository maintenance and workflow

- Fetch the latest remote file contents and blob SHA before every edit.
- Inspect directly related project files, headers, XAML/code-behind, and build configuration before changing code.
- After edits, re-fetch the changed files and perform static consistency checks: solution paths, project references, included source files, XAML event handlers, and stale references.
- Never claim a successful build or boot unless it was actually run.
- Avoid large multi-file rewrites when a targeted correction is sufficient.
- Keep documentation synchronized with implemented behavior; label plans and scaffolding as such.
- The user will perform a human review after the current repository-consistency pass.

## Current priorities

1. Continue permission-focused validation of NX/W^X mappings across code, read-only data, writable data, PMM/VMM, and framebuffer access. The PMM basic allocator self-test and six-pixel framebuffer test now pass on real hardware; controlled QEMU permission-fault validation now passes for CR0.WP and EFER.NXE; broader mapping-class and aliasing coverage remains outstanding.
2. VMM map/unmap/translate coverage now includes independent mappings across all four-level page-table branches; revisit only when new VMM behavior is added or a concrete gap is found.
3. The dedicated 64 KiB kernel stack is surrounded by unmapped one-page guards, with EFI page-table verification for both guards. The user has confirmed the EFI build and QEMU/OVMF boot pass with these checks enabled. Stronger stack isolation remains future hardening.
4. Remove the legacy `BOOT_CONFIG` path only after protocol v3 is considered stable and the compatibility path is no longer needed.
5. Expand the SDK only as real kernel interfaces become available.
6. Continue WinOS-Editor development without conflating it with WinOS-Studio.



## Current duplicate-map permission regression

A review of `VirtualMemoryManager::MapPage()` found that duplicate mappings were detected only after `EnsureTable()` had a chance to promote Writable/User permissions on existing parent entries. This could make an existing sibling user mapping accessible even though the duplicate request itself returned failure. The VMM now checks an already-present path for a mapped leaf before changing any parent entry, so duplicate-map rejection is side-effect free. The permission regression suite also temporarily removes User permission from the shared PML4 parent, attempts a duplicate map with User requested, and verifies the operation is rejected without restoring parent permission or exposing the existing sibling user leaf. The user confirmed the Release x64 build and QEMU/OVMF boot pass. All six duplicate-map assertions passed, including rejection, parent-entry preservation, sibling user-leaf restriction, and parent restoration. The complete VMM permission suite reached `KM:VMMTEST:PERMISSIONS:OK` and `KM:VMMTEST:PERMISSIONS:COMPLETE`.

## Current VMM invalid-input regression

The address-edge suite now additionally checks that a second unmap is rejected and that MapPage rejects unaligned and non-canonical virtual addresses, unaligned and out-of-range physical addresses, missing Present, unknown flag bits, and writable mappings that are not NX. These are negative-path tests. The user confirmed the Release x64 build and QEMU/OVMF run pass; all eight named assertions passed: second unmap rejection, unaligned and non-canonical virtual-address rejection, unaligned and out-of-range physical-address rejection, missing-Present rejection, unknown-flag rejection, and writable-without-NX rejection.

## Current VMM existing-parent permission policy

The dormant-permission diagnostic confirmed that promoting an existing parent Writable/User bit can activate a permission bit already present in a descendant leaf. The VMM policy has therefore changed: `MapPage()` must never widen permissions on an existing page-table hierarchy. `EnsureTable()` now rejects a mapping when an existing parent lacks a required Writable or User bit; it leaves that parent unchanged. Required parent permissions are derived from the requested leaf flags, so read-only supervisor mappings do not require Writable/User permission from existing parents. Newly allocated page-table levels receive the requested permissions when created. NX remains inherited: an NX ancestor rejects executable mappings, and the VMM does not clear NX on an existing entry.

The dormant-permission suite has been converted from a reproduction diagnostic into a regression test. It creates dormant Writable and User leaf bits beneath restricted parents, attempts sibling mappings that would previously have promoted those parents, and now expects both mappings to be rejected while the original leaf remains effectively restricted. It restores the original leaf/parent entries, removes test mappings, and frees both frames.

The parent-permission contract suite now verifies that writable mappings are rejected beneath a read-only existing parent and user mappings are rejected beneath a supervisor-only parent, with no parent mutation. The basic VMM self-test and expanded permission suite likewise treat the loader's supervisor-only kernel hierarchy as non-promotable. This is a fail-closed policy; a future user address-space constructor must establish User permissions deliberately before user mappings are added. The user confirmed the Release x64 build and QEMU/OVMF run pass. The parent-contract suite verified rejection and parent preservation for Writable/User requirements, and the dormant-permission suite verified that restricted sibling leaves remain restricted. The NX-parent checks also passed: executable mappings are rejected, RW+NX mappings remain allowed, and parent NX is preserved. A subsequent complete validation run also passed the full VMM suite (address-edge, alias, large-page, non-present-entry, parent-contract, dormant-permission, and permission regressions), the complete memory-region effective-permission inventory, framebuffer initialization/pixel checkpoints, and the controlled QEMU CPU fault tests for CR0.WP and EFER.NXE. The log reached `KM:CPU:FAULTTEST:COMPLETE` with both expected fault checks passing. This latest confirmation is for the reported test run; do not infer a new real-hardware run from it.

## Current VMM non-present-entry regression

`RunVmmNonPresentEntryTests()` in `Kernel/Boot/KernelEntryV2.cpp` creates one ordinary mapping, then temporarily clears the Present bit in its PML4, PDPT, PD, and PT entries while retaining stale address and permission bits. At each level it checks that `UnmapPage`, `Translate`, `QueryPageFlags`, and `QueryEffectivePageFlags` reject the non-present path; failed translation and flag queries must preserve caller output sentinels. The test verifies the modified entry remains unchanged during the rejected operations, restores each original entry, then confirms the original mapping still translates and cleans up the mapping and physical frame. It emits named assertions between `KM:VMMTEST:NONPRESENT:BEFORE` and `KM:VMMTEST:NONPRESENT:COMPLETE`.

Implementation is committed. The user confirmed the Release x64 build and QEMU/OVMF run pass; all assertions passed at PML4, PDPT, PD, and PT, including rejection by UnmapPage and both query APIs, output-sentinel preservation, entry restoration, original mapping survival, and cleanup. This covers safely constructible non-present entries with stale address/permission bits. It does not manufacture present entries containing arbitrary invalid physical addresses or reserved-bit combinations, because recursive traversal through those entries could fault before the VMM can diagnose them. The suite also exercises `MapPage` against non-present entries carrying stale address/permission bits at all four levels. It verifies that each stale entry is replaced, the replacement frame translates with the requested effective permissions, the replacement can be unmapped, and restoring the original entry makes the original mapping reachable again. Parent-level replacement allocates fresh intermediate tables from the bootstrap page-table pool; because this early allocator is monotonic and has no table-page reclamation, the isolated regression consumes six pool pages across its PML4/PDPT/PD cases. This is a bounded test-only cost, not a claim that intermediate page tables can currently be reclaimed. The first QEMU run exposed a test-harness restoration bug: after `UnmapPage()` invalidated the replacement translation, the helper restored original entries by direct writes but did not invalidate the target translation and recursive table aliases. The remap assertions therefore failed only at original-mapping restoration, while remap/translation/permissions/unmap/frame cleanup passed. The helper now invalidates `Base` and all three recursive table aliases after restoring the original entry. The user subsequently confirmed the updated Release x64 build and QEMU/OVMF run pass: all four remap cases (PML4, PDPT, PD, PT) passed acceptance, translation, effective-flag, unmap, original-mapping restoration, and physical-frame cleanup assertions. The same run also passed the complete VMM address-edge, alias, large-page, non-present-entry, parent-contract, dormant-permission, and permission suites; the full effective-memory-permission inventory; framebuffer initialization and pixel checkpoints; and the controlled QEMU CPU fault tests for CR0.WP and EFER.NXE. The log reached `KM:CPU:FAULTTEST:COMPLETE` with no reported failures. This is QEMU/OVMF validation only; do not infer a new real-hardware run.

## Current VMM large-page rejection test

`RunVmmLargePageRejectionTests()` in `Kernel/Boot/KernelEntryV2.cpp` creates one ordinary 4 KiB mapping, then temporarily injects the x86 page-size bit into its PML4, PDPT, and PD parent entries, one level at a time. For each level it checks that `MapPage`, `UnmapPage`, `Translate`, `QueryPageFlags`, and `QueryEffectivePageFlags` reject the unsupported large-page path; failed query operations must preserve their output sentinels. Each modified entry is restored before the next level, the original mapping is verified afterward, and the physical frame is released only after unmapping. The suite emits named assertions between `KM:VMMTEST:LARGEPAGE:BEFORE` and `KM:VMMTEST:LARGEPAGE:COMPLETE`. Implementation is committed. The user confirmed the Release x64 build and QEMU/OVMF run pass; all named assertions passed, including rejection at PML4, PDPT, and PD, restoration of each modified entry, preservation of the original mapping, and physical-frame cleanup.

This tests explicit rejection of large-page entries at all three parent levels. It does not validate 1 GiB or 2 MiB large-page translation support; large pages remain unsupported. The test deliberately does not manufacture arbitrary invalid physical pointers or reserved-bit combinations, because traversing such entries could fault before the VMM can safely diagnose them.

## Current VMM physical-alias lifetime test

`RunVmmPhysicalAliasTests()` in `Kernel/Boot/KernelEntryV2.cpp` maps one allocated physical frame at two distinct virtual addresses with identical read/write/NX permissions. It checks both translations resolve to the same physical offset, both mappings report the expected effective flags, removing the first alias leaves the second usable, and the frame is freed only after every successfully created alias has been unmapped. The suite emits named `KM:VMMTEST:PASS/FAIL alias-*` assertions between `KM:VMMTEST:ALIAS:BEFORE` and `KM:VMMTEST:ALIAS:COMPLETE`. The user confirmed the Release x64 build and QEMU/OVMF run pass. All emitted alias-lifetime assertions passed: both mappings were created, translations and effective flags matched, the first alias could be removed without affecting the second, both aliases were removed, and the physical frame was freed.

This is a shared-frame lifetime test, not global W^X enforcement. The VMM still does not track all physical-frame aliases, so a writable/NX mapping and an executable/read-only mapping of the same frame may coexist. Do not interpret per-leaf W^X checks as global physical-frame W^X protection. A future alias-policy implementation should be designed alongside PMM frame metadata rather than added as an unbounded page-table scan in this early VMM.

## Current VMM edge-case validation

`Kernel/Boot/KernelEntryV2.cpp` now contains `RunVmmAddressEdgeTests()`, a focused follow-on to the existing VMM mapping and permission suites. It tests mapping and translating an upper-half canonical address, both the first and final byte offsets in that page, unmapping and verifying the translation disappears, preserving the caller's output value when translation fails, and rejecting map/translate/unmap operations in the recursive PML4 slot. The suite emits named `KM:VMMTEST:PASS/FAIL` assertions between `KM:VMMTEST:ADDRESS:BEFORE` and `KM:VMMTEST:ADDRESS:COMPLETE`. The user confirmed the Release x64 build and QEMU/OVMF boot pass. The upper-half canonical mapping, first/last-byte translations, unmap verification, failed-translation output preservation, recursive-slot operation rejection, and physical-page cleanup all passed.

The current VMM parent-entry contract is fail-closed: existing intermediate entries must already provide every permission required by the requested leaf mapping. The VMM never promotes Writable/User bits or clears inherited NX on an existing parent. Newly allocated levels are initialized with the requested permissions. NX at any ancestor blocks execution; a mapping that would require widening an existing parent is rejected without mutating that parent or changing sibling effective permissions. The current EFI handoff supplies writable, supervisor-only, NX-clear ordinary parent entries, while leaf mappings carry the individual code/data permissions. The recursive self-reference is a special case: it is writable, supervisor-only, and NX so the root page is not exposed through a writable-executable recursive alias. A future user address-space constructor must establish user-accessible parent levels deliberately before creating user leaves.


## Early boot-transition contract preflight

`KernelStartV2()` in `Kernel/Boot/KernelEntryV2.cpp` now performs a defensive protocol-v3 preflight before installing the producer's CR3 or switching RSP. It validates boot-info pointer alignment/canonical range before reading it, rechecks the signature/version/header/architecture and reserved flags, validates the architecture-state pointer alignment/canonical range/size before dereferencing it, checks the recursive index and that the passed root physical address matches the state, and validates the firmware and dedicated kernel stack ranges for overflow, page alignment, canonicality, and consistent canonical-half bounds. It also requires the supplied stack top to equal the declared kernel-stack end and be canonical/16-byte aligned. This closes the gap where a malformed stack could be used before the later PMM/VMM initialization checks run. The boot ABI is unchanged. The valid-handoff Release x64 build and QEMU/OVMF run passed before these negative-path tests were added. A new isolated `RunBootTransitionPreflightTests()` suite now exercises the validator with synthetic local protocol structures before the real handoff is evaluated. It covers a valid contract and rejection of null, unaligned, non-canonical, and overflowing boot-info/state pointers; invalid magic/version/header/architecture/reserved fields; invalid architecture-state flags and recursive index; root-address mismatch/alignment/physical-width and virtual-address failures; and malformed firmware/kernel stack bounds, alignment, overflow, canonical-half crossing, and stack-top mismatch/alignment. The tests emit `KM:BOOTPREFLIGHT:PASS/FAIL` markers and halt before CR3/RSP transition if any assertion fails. The user confirmed the Release x64 build and QEMU/OVMF run pass: every emitted boot-preflight assertion passed, including the valid contract and all malformed pointer, metadata, architecture-state, root-address, and stack-descriptor cases. The same run continued through the complete PMM/VMM regression suite, effective-memory-permission inventory, framebuffer checkpoints, and controlled QEMU CPU fault tests, reaching `KM:CPU:FAULTTEST:COMPLETE` without a reported failure. This validates the isolated preflight rejection cases and the normal valid boot path in QEMU/OVMF; it is not a new real-hardware validation
## Framebuffer descriptor preflight

`KernelMainV2()` now validates the framebuffer descriptor before its first framebuffer write. Previously, the early `DrawStatusPixel(..., 0)` call happened before `ValidateFramebuffer()`, so malformed dimensions, ranges, flags, or pixel formats could be used before validation. The validation now runs immediately after the basic boot-info header check and before any framebuffer access; the later framebuffer stage retains its progress marker and drawing checkpoint without repeating the validation. `RunFramebufferDescriptorTests()` exercises the validator with a synthetic valid descriptor and malformed flags, reserved field, zero physical/virtual addresses, non-canonical and overflowing virtual ranges, zero width, undersized stride/buffer, and unknown pixel format. It emits `KM:FBPREFLIGHT:PASS/FAIL` markers. Implementation is committed. The user confirmed a clean Release x64 rebuild and QEMU/OVMF run pass: all 14 named framebuffer descriptor assertions passed, including the valid descriptor and rejection of missing Present/Mapped/Writable flags, unknown flags, nonzero reserved data, zero physical/virtual addresses, non-canonical and overflowing virtual ranges, zero width, short stride, undersized buffer, and unknown pixel format. The full boot-preflight, PMM/VMM, effective-memory-permission, framebuffer initialization/pixel, and controlled CPU fault-test suites also completed without a reported failure, reaching `KM:CPU:FAULTTEST:COMPLETE`. This is QEMU/OVMF validation only; do not infer a new real-hardware run.
.

## Phase 0 architecture-boundary audit finding

The active kernel PMM/VMM sources were checked for direct UEFI dependencies. The protocol-based PMM and x86-64 VMM do not include or reference UEFI types, EFI memory descriptors, or boot-services APIs; firmware translation remains in the EFI producer.

One architecture-boundary issue remains: `Kernel/Memory/PhysicalMemoryManager.cpp` currently defines a fixed `MaxPhysicalAddressExclusive = 0x0010000000000000` (52-bit) ceiling. This is consistent with the current x86-64 physical-address policy but is embedded in the generic PMM implementation. Do not treat it as an architecture-neutral limit or assume it is suitable for AArch64. Before claiming PMM architecture independence, define how the active architecture supplies/validates its supported physical-address range, then keep generic allocation bookkeeping separate from architecture-specific mapping constraints. No code change has been made for this audit finding; avoid changing the boot ABI solely to address it without a broader architecture-contract decision.

## Phase 0 EFI ExitBootServices retry audit

The EFI handoff retry loop previously allowed memory-map buffer growth after an `ExitBootServices()` call had already failed. Firmware may have partially shut down Boot Services after that first attempt; recovery must not depend on allocation/free services in that state.

Updated `EFI/main.c` to track whether `ExitBootServices()` has been attempted. Memory-map buffer growth remains available before the first call. If a later `GetMemoryMap()` reports `EFI_BUFFER_TOO_SMALL`, the loader now halts without attempting pool allocation/free or other recovery services. The flag is set immediately before calling `ExitBootServices()`. This preserves the normal retry path when only the map key is stale and the preallocated buffer remains sufficient.

Implementation commit: `741852042d398f2bddad9e98030d294456d8f9c9`. Source re-fetch verified the guard and flag placement. Release x64 build and QEMU/OVMF validation are pending user confirmation; no runtime success is claimed.

Validation update (Dec 4, 2026): user supplied a clean QEMU/OVMF kernel log after the retry-path hardening. All existing boot preflight, framebuffer descriptor preflight, PMM input preflight, PMM/VMM, permission, memory-region permission, framebuffer pixel, and CPU permission-fault tests passed; the run ended at `KM:CPU:FAULTTEST:COMPLETE`. This confirms the normal EFI-to-kernel boot path still works with the change. The log does not show that an `ExitBootServices()` failure/retry or post-failure `EFI_BUFFER_TOO_SMALL` condition was deliberately induced, so those specific retry branches remain untested. No new real-hardware validation was reported.

Follow-up audit hardening (Dec 4, 2026): the retry path also contained firmware-console logging on some post-attempt error paths and re-read GOP protocol data while rebuilding the framebuffer descriptor on each retry. Updated `EFI/main.c` to snapshot framebuffer data before the first `ExitBootServices()` call, preserve an unavailable framebuffer as `Flags == 0`, avoid firmware logging after any exit attempt, and use local memory operations only between a successful `GetMemoryMap()` and the next `ExitBootServices()` call. The map-growth branch remains available only before the first exit attempt.

Commits:
- `48330fa62263d8774e99c09ff30d1c39c4ca78e4` — keep retry path independent of firmware protocols.
- `b289ee11c6db1995c2565c3be52f0a8e9d669b7a` — preserve unavailable framebuffer state.

Static source review and re-fetch verified the changes. The prior QEMU/OVMF run predates these follow-up edits; rebuild and boot validation are pending. The specific failed-`ExitBootServices()` retry path remains unforced by the available test log.

Validation update (Dec 4, 2026): user supplied the EFI loader log and complete kernel diagnostic output from a QEMU/OVMF run after the retry-path hardening and follow-up snapshot/no-firmware-call changes. The loader completed image loading, PE relocation, memory-map acquisition, bootstrap-arena allocation, handoff preparation, and reached the "Preparing to exit Boot Services..." checkpoint. The kernel then ran the complete boot-protocol preflight, framebuffer descriptor preflight, PMM input preflight, PMM/VMM regression suites, effective-memory-permission inventory, framebuffer initialization/pixel checkpoints, and controlled QEMU CPU fault tests; the final marker was `KM:CPU:FAULTTEST:COMPLETE`. This confirms the normal EFI-to-kernel boot path with the current changes. The supplied log does not show an induced `ExitBootServices()` failure/retry, so the stale-map-key retry branch and the post-failure `EFI_BUFFER_TOO_SMALL` fail-closed branch remain untested. No new real-hardware validation was reported.

## Phase 0 EFI memory-map and bootstrap-arena contract audit

Reviewed the protocol contract and active producer/consumer paths in `Boot/WinOSBootProtocol.h`, `EFI/main.c`, `EFI/X64Paging.h`, `Kernel/Memory/PhysicalMemoryManager.cpp`, and `Kernel/Architecture/x86_64/VirtualMemoryManager.cpp`.

Verified current producer/consumer consistency:
- EFI obtains an initial memory map, sizes the bootstrap bitmap from the highest described physical end, allocates the arena while Boot Services are active, and takes the final map again after that allocation. The arena allocation therefore appears in the final translated map.
- The producer's bitmap byte count `(TotalPages + 7) / 8` matches the PMM's required bitmap calculation from the highest physical address. Both round the backing storage to page boundaries for reservation/overlap checks.
- The arena places bitmap storage and page-table pool in disjoint offsets. The VMM independently validates both ranges, verifies they do not overlap, verifies the root page lies inside the pool, and verifies the root's recursive entry points back to that root.
- The root page is inside the arena pool. The loader's other initial page-table pages are allocated separately with `AllocatePages`, so they are not live pages hidden among the pool's pages that the VMM later treats as free.
- The producer maps the complete arena read/write and NX in the new page tables. The protocol's boot-info, architecture state, region array, firmware stack, dedicated kernel stack, and separate loader page-table allocation are also explicitly mapped for handoff.
- EFI memory-map descriptors are translated using their descriptor stride; physical base/length are preserved, lengths are converted from page counts with overflow checks, and protocol reserved/attribute fields are zeroed. The PMM rejects malformed types/fields, overflow, non-page-aligned or overlapping nonempty regions, insufficient bitmap storage, and bitmap backing not covered by a non-usable region.
- The PMM begins with all pages reserved and frees only regions classified `WINOS_MEMORY_USABLE`. Bootloader-reclaimable, ACPI-reclaimable, MMIO, reserved, and bad regions are not accidentally exposed to the current allocator.

No concrete producer/consumer contract mismatch requiring a runtime patch was found in this audit. No boot ABI or allocator code was changed.

Known limitations / follow-ups:
- The generic PMM still embeds the 52-bit physical ceiling already recorded in the architecture-boundary finding; this is acceptable only as the current x86-64 limit and must be moved behind architecture policy before claiming architecture neutrality.
- EFI's `DescriptorVersion` output is captured but not currently checked against the supported EFI memory-descriptor version. Add explicit version validation before relying on descriptor interpretation across firmware implementations.
- The current PMM does not reclaim `WINOS_MEMORY_BOOTLOADER_RECLAIMABLE` or `WINOS_MEMORY_ACPI_RECLAIMABLE`; this is conservative and safe, but means those classifications are informational for now and memory is intentionally left unused.
- The current audit is static source review plus the previously reported successful QEMU/OVMF normal-path run. It does not add a new build, retry-failure test, or real-hardware validation.

Next Phase 0 audit item: validate EFI descriptor version and the complete set of memory-type translation decisions, then decide whether protocol v3 should define explicit reclaimability/lifetime semantics before any reclaim path is implemented.

## EFI memory descriptor version and type-translation audit

The EFI loader captures `DescriptorVersion` from `GetMemoryMap()`. Previously it did not validate the version before interpreting descriptors. Updated `EFI/main.c` to accept only UEFI memory descriptor version 1 and require `DescriptorSize >= sizeof(EFI_MEMORY_DESCRIPTOR)`:
- After the initial size query, before using the descriptor stride to size protocol storage.
- After the initial populated map query, before scanning descriptors to size the bootstrap arena.
- On each retry `EFI_BUFFER_TOO_SMALL` response, before using the returned descriptor size to grow storage.
- After each successful retry map query, before translating descriptors or attempting `ExitBootServices()`.

Unsupported descriptor versions or undersized descriptors now fail closed. No protocol ABI changes were made.

The memory-type translation was reviewed as a complete switch policy:
- `EfiConventionalMemory` -> `WINOS_MEMORY_USABLE`.
- `EfiBootServicesCode/Data` -> `WINOS_MEMORY_BOOTLOADER_RECLAIMABLE`.
- `EfiACPIReclaimMemory` -> `WINOS_MEMORY_ACPI_RECLAIMABLE`.
- `EfiMemoryMappedIO/PortSpace` -> `WINOS_MEMORY_MMIO`.
- `EfiUnusableMemory` -> `WINOS_MEMORY_BAD`.
- All other EFI memory types (including loader/runtime/persistent/unknown types) -> `WINOS_MEMORY_RESERVED`.

This policy is deliberately conservative: only conventional memory is released to the current PMM. The reclaimable classifications are not currently reclaimed. Runtime, loader, persistent, reserved, and unknown types remain unavailable rather than being incorrectly exposed as ordinary RAM. EFI descriptor attributes are currently not propagated into protocol region attributes; the protocol currently zeroes those attributes, so cacheability/runtime semantic handling remains outside this PMM contract and should be designed before adding device mappings or runtime-service support.

Implementation commit: `e42061bc50feaa7fa6a5d6c315cdb4aa985b5963` (`Validate EFI memory descriptor version`). Source re-fetch verified all four validation points and the version constant. Static review only; Release x64 build and QEMU/OVMF validation are pending user confirmation. No real-hardware validation is claimed.

Next Phase 0 audit item: inspect descriptor attributes and the reserved/reclaimable region lifetime contract, especially whether protocol v3 should preserve EFI attributes and define when loader/ACPI memory may safely be reclaimed.

Validation update: user supplied a clean Release x64 QEMU/OVMF boot log after EFI descriptor-version validation. Firmware reported descriptor version 0x1 and descriptor size 48, and proceeded to handoff. Boot preflight, framebuffer preflight (14 cases), PMM preflight (20 cases), all VMM suites, memory permission audit, framebuffer/pixel initialization, and CPU permission fault tests all passed; final marker was `KM:CPU:FAULTTEST:COMPLETE`. This confirms the normal QEMU/OVMF path. Unsupported descriptor-version rejection and induced `ExitBootServices()` failure/retry paths remain untested; no new real-hardware validation is claimed.

## EFI memory attributes and region-lifetime audit

Reviewed `TranslateEfiMemoryMap()`, `WINOS_MEMORY_REGION`, the PMM, and the x86-64 EFI page-table adapter.

### Attribute handling

- EFI descriptor `Attribute` is currently discarded; the producer writes `WINOS_MEMORY_REGION.Attributes = 0`.
- Protocol v3 explicitly requires `Attributes == 0` and `Reserved == 0`; the PMM rejects nonzero values. This is internally consistent, not a producer/consumer mismatch.
- EFI attribute bits are firmware-specification values, not a portable WinOS attribute contract. Copying them raw into a firmware-independent ABI would couple non-EFI producers and other architectures to EFI definitions.
- The current PMM only frees `WINOS_MEMORY_USABLE` regions and does not use attributes to create mappings. Therefore discarding attributes does not currently make reserved/MMIO/reclaimable memory allocatable.
- The EFI x86-64 handoff maps the framebuffer with the page-table Cache Disable (PCD) bit set and verifies that bit. It does not derive a write-combining or other cache policy from EFI descriptor attributes. This is a conservative current framebuffer policy, not a general device-memory cache policy.
- General MMIO/device mapping and runtime-service support need an architecture-neutral WinOS memory-attribute vocabulary, plus architecture-specific translation to page-table/cache controls. Do not place raw EFI attribute constants in the generic protocol.

### Ownership and reclamation

- `EfiConventionalMemory` is the only EFI type translated to `WINOS_MEMORY_USABLE`; this is the only type the current PMM makes allocatable.
- Boot-services code/data are classified as bootloader-reclaimable, but the PMM does not reclaim that type. Reclaiming requires a producer contract proving the bootloader has stopped using every such allocation and that the kernel has retained/copied all needed handoff data.
- ACPI reclaimable memory remains reserved from the PMM. It must not be released until the kernel has parsed and retained all required ACPI tables and knows the table ranges are no longer needed.
- ACPI NVS, runtime code/data, loader code/data, persistent memory, reserved, unknown, and other unhandled EFI types fall through to reserved. No current kernel reclaim path releases them.
- MMIO and port-space descriptors are classified as MMIO and are not returned by the PMM. A future device manager must separately validate and map device ranges with the appropriate architecture cache policy.
- The PMM's `FreePage()` only accepts pages belonging to `WINOS_MEMORY_USABLE`; there is no generic reclaim API for bootloader- or ACPI-reclaimable ranges.

### Decision

No code or boot-ABI change is warranted in this audit. Keep protocol v3's `Attributes == 0` rule for now. When driver/device mapping and memory reclamation are designed, introduce explicitly defined WinOS attributes and ownership/lifetime transitions in a deliberate protocol revision; translate EFI attributes in the EFI adapter rather than leaking EFI constants into generic kernel code. The current conservative behavior is preferable to prematurely freeing memory or guessing cache modes.

Static source review only. No new build, QEMU test, or real-hardware validation was performed for this audit. Existing QEMU/OVMF validation of the descriptor-version guard remains recorded separately.

## x86-64 physical-address-width boundary audit

Reviewed the generic PMM and x86-64 VMM against the EFI x86-64 paging adapter.

The current implementation repeats a 52-bit exclusive physical-address ceiling in:
- `Kernel/Memory/PhysicalMemoryManager.cpp` as `MaxPhysicalAddressExclusive`.
- `EFI/main.c` when sizing the bootstrap bitmap/arena.
- `EFI/X64Paging.h` as `WINOS_X64_MAX_PHYSICAL_ADDRESS`.
- The x86-64 VMM's PTE address mask in `VirtualMemoryManager.h` (`AddressMask = 0x000FFFFFFFFFF000`).

This is the architectural maximum representable by the current 4-level x86-64 PTE address field, not necessarily the physical-address width implemented by a particular CPU. The current code does not appear to query CPUID leaf `0x80000008` for the processor's supported physical-address width. The fixed 52-bit masks therefore describe a maximum encoding, not verified hardware capability.

The generic PMM's use of that same constant is an architecture-boundary leak. It also conflates allocator input validation with the x86-64 page-table format. A future AArch64 implementation has a different physical-address-size discovery mechanism and must not inherit this x86-64 constant.

### Recommended boundary (not implemented)

- Keep generic PMM bookkeeping generic: validate and allocate within an explicit physical-address limit supplied by the active architecture/platform policy.
- Have the x86-64 architecture layer discover the implemented physical-address width (CPUID extended leaf `0x80000008`, when available), validate it, and derive the supported exclusive limit.
- Keep the x86-64 VMM's physical-address mask/limit architecture-local and ensure mappings cannot exceed the discovered CPU limit.
- Let the EFI producer use the same x86-64 capability policy when validating physical ranges and allocating page-table/arena memory; do not silently assume every x86-64 CPU implements all 52 bits.
- For AArch64, provide a separate architecture-specific discovery/limit implementation. Do not encode x86 CPUID details in the generic boot protocol or PMM.

No constants, ABI fields, or allocator behavior were changed in this audit. Before implementing the boundary, inspect the current project build/link layout and choose a small architecture-policy interface that the generic PMM can consume without depending on x86 headers. The existing QEMU/OVMF runs prove the current tested machine configuration works, not that all x86-64 physical-address widths are supported.

Static source review only; no new build, QEMU test, or real-hardware validation was performed.

Follow-up build-layout inspection: `WinOS.sln` contains separate EFI and Kernel C++ projects. `Kernel/WinOS-Kernel.vcxproj` currently compiles `Memory/PhysicalMemoryManager.cpp`, `Architecture/x86_64/VirtualMemoryManager.cpp`, and `Boot/KernelEntryV2.cpp`; there is no separate generic architecture-policy provider in the current kernel project. Kernel entry initializes the PMM before the x86-64 VMM. A future implementation can therefore have the architecture layer discover/validate the CPU limit before PMM initialization and pass a plain numeric limit into the generic PMM, while the x86-64 VMM independently enforces its own mapping limit. The EFI project needs its own C-compatible capability check or a carefully shared C-compatible policy header; it cannot directly link a kernel C++ helper.

This confirms the recommended boundary is feasible without adding architecture-specific includes to the PMM. It is still a design recommendation only; no project files or source code were changed.

## Explicit x86-64 physical-address limit implementation (Dec 4, 2026)

Implemented the architecture boundary recommended in the preceding audit. The physical-address limit is now discovered from CPUID extended leaf `0x80000008` (EAX[7:0]) and passed explicitly into generic PMM initialization.

### Kernel architecture policy

- Added `Kernel/Architecture/x86_64/PhysicalAddressPolicy.h` with `GetPhysicalAddressLimit()`.
- It first checks the maximum extended CPUID leaf, then reads the implemented physical-address width.
- The current four-level x86-64 implementation accepts widths from 36 through 52 bits and returns the exclusive limit `1ULL << width`. Missing CPUID support or an unsupported width fails closed.
- `KernelStartV2()` validates the supplied page-table root against the detected CPU limit before switching CR3. The boot-transition negative-path suite now includes detection and a root-at-limit rejection case.

### Generic PMM and x86-64 VMM

- Removed the generic PMM's hardcoded 52-bit ceiling.
- Every PMM initialization overload now requires an explicit page-aligned physical-address limit. Region-map end and bitmap backing range must fit below that limit.
- Kernel entry discovers the limit before PMM initialization and passes it to both PMM and VMM.
- The x86-64 VMM stores the limit supplied at initialization, validates that it is a power-of-two limit in the supported 36–52-bit range, validates its page-table pool against it, and rejects mappings whose physical page begins at or above it.
- VMM basic regression now attempts a mapping exactly at the exclusive limit and verifies that it is rejected and remains untranslated.
- The x86-64 PTE address mask remains architecture-local and represents the maximum supported four-level encoding; the detected CPU limit is an additional, stricter runtime bound.

### EFI producer

- The EFI x86-64 adapter independently detects the same CPUID physical-address width before using its paging and memory-map preparation paths.
- The detected exclusive limit now bounds EFI memory-map descriptors, bootstrap-arena sizing, kernel/stack ranges, page-table allocations, and page/range mapping.
- The EFI adapter fails closed if CPUID does not report a supported width. Its global limit starts at zero so no paging helper can accidentally rely on the old 52-bit default before detection.
- No boot protocol fields or ABI layout changed.

### Validation status

Source changes and project references were reviewed and re-fetched. The kernel project explicitly includes the new policy header. No build, QEMU/OVMF run, or real-hardware run has yet been performed for this implementation. Required runtime markers include:
- EFI: detected x86-64 physical-address limit.
- Kernel: `KM:CPU:PHYSADDR:OK`.
- Boot preflight: `physical-address-limit-detected` and `root-at-cpu-physical-limit` PASS.
- PMM preflight: `valid-map-with-reduced-physical-limit`, `zero-physical-address-limit`, and `memory-map-exceeds-physical-address-limit` PASS.
- VMM basic suite: `KM:VMMTEST:PHYSADDR:PASS` confirms a physical mapping at the exclusive limit is rejected.

Do not treat this architecture-boundary implementation as validated until a clean Release|x64 build and QEMU/OVMF boot complete all existing suites. The CPUID-reported limit on the tested virtual machine should be recorded from the EFI log; no fixed width should be assumed in the validation report.


Validation update (Dec 5, 2026): user supplied a clean Release x64 QEMU/OVMF boot log after the explicit x86-64 physical-address-limit implementation. EFI reported the detected exclusive limit as `0x10000000000` (1 TiB). The kernel reported `KM:CPU:PHYSADDR:OK`; boot preflight passed both `physical-address-limit-detected` and `root-at-cpu-physical-limit`; PMM preflight passed `valid-map-with-reduced-physical-limit`, `zero-physical-address-limit`, and `memory-map-exceeds-physical-address-limit`; and VMM passed `KM:VMMTEST:PHYSADDR:PASS`. All boot-protocol and framebuffer preflights, PMM basic/input tests, VMM address/alias/large-page/non-present/remap/parent/dormant/permission suites, effective-memory-permission inventory, framebuffer initialization/pixel checkpoints, and controlled CPU permission-fault tests also passed. The run ended at `KM:CPU:FAULTTEST:COMPLETE`. This validates the normal Release x64 QEMU/OVMF path on the reported virtual CPU. It does not test unsupported CPUID widths, induced EFI `ExitBootServices()` retry failures, or a new real-hardware run.


## Phase 0 project-boundary and boot-entry validation audit

Reviewed `WinOS.sln`, the EFI/Kernel/SDK project files, all translation units listed in `Kernel/WinOS-Kernel.vcxproj`, the legacy PMM/VMM headers, `Kernel/main.cpp`, and `Boot/WinOSBootProtocol.h`.

### Project and dependency boundary

- EFI and Kernel are separate native projects. EFI links the EDK II UEFI entry-point/library dependencies; the kernel project does not link those EFI libraries.
- The active protocol-v3 kernel path includes the WinOS-owned `Boot/WinOSBootProtocol.h`, x86-64 architecture policy, generic PMM, and x86-64 VMM. The inspected active v3 implementation does not include UEFI headers or call UEFI boot services.
- The EFI producer owns firmware descriptor parsing and translates firmware memory information into `WINOS_MEMORY_REGION` entries.
- The legacy `BOOT_CONFIG` fallback remains an explicit compatibility exception: `Kernel/main.cpp` includes `Shared.h`, and `Kernel/CrucialInternals/PMM.h` still interprets the legacy memory map through a UEFI-shaped descriptor prefix. The legacy VMM also depends on that legacy PMM. These headers are not used by the protocol-v3 initialization path, but they remain compiled and the fallback remains reachable. Do not describe the entire kernel project as free of legacy EFI-shaped dependencies until that fallback is retired or redesigned.
- The SDK project remains a utility/header project in the current solution; this audit does not claim a complete public SDK surface.
- No project-reference or linker dependency from Kernel to EFI was found.

### Boot-entry validation gap and correction

The audit found that `KernelMain` previously dereferenced the protocol-v3 architecture-state pointer to obtain the CR3 root and kernel-stack top before calling `KernelStartV2`. That meant the full boot-transition preflight could reject malformed state pointers only after the dispatch code had already dereferenced them.

Updated the entry path:

- `Kernel/main.cpp` now rejects a null, non-8-byte-aligned, noncanonical, or boundary-crossing boot-argument pointer before reading its 64-bit signature.
- The retired protocol-v2 magic is still rejected explicitly.
- For protocol v3, `KernelMain` now passes only the boot-info pointer to `KernelStartV2`; it no longer reads architecture-state fields itself.
- `KernelStartV2` runs the transition preflight and validates the full boot-info and architecture-state ranges, metadata, root physical address, firmware stack, and dedicated kernel stack before reading the state again to derive the CR3 root and stack top.
- The validator retains its argument-comparison mode for existing negative-path tests and adds a derived-values mode for the new entry flow. The suite now includes `valid-contract-derived-transition-values`.

The pointer checks establish alignment, canonical form, and arithmetic safety; they cannot independently prove that a canonical address is mapped and readable. The boot-producer contract must still guarantee that the supplied boot-info and architecture-state ranges are mapped during handoff.

Implementation commits:
- `6f6bf7deaf0588e21b670f0142a87c63a10021e5` — validate boot argument before protocol dispatch.
- `d89fea882b15cc06305253aa0327a7069d879b38` — validate protocol before reading transition state.
- `9ed8425c0739d9f9b39247b11feb2648aba5614a` — validate derived kernel stack top during preflight.
- `a4c4f96a984b66ae19e3d06661f0822f67cee25e` — test validated transition-value extraction.

Static source re-fetch verified the updated dispatch, validator, derived CR3/stack extraction, and new preflight assertion. No build or QEMU/OVMF run has yet been performed for these boot-entry changes; clean Release x64 build and QEMU/OVMF validation are pending. No real-hardware validation is claimed.

Follow-up: decide when to remove the legacy `BOOT_CONFIG` fallback and its EFI-shaped PMM/VMM headers. Keep it intact until the compatibility policy is explicitly changed; it is not part of the current protocol-v3 path.


### Boot-entry dispatch and derived transition-value QEMU validation

User completed a clean Release x64 build and QEMU/OVMF boot after the boot-entry validation changes. The log confirms:
- `KM:BOOTPREFLIGHT:PASS valid-contract-derived-transition-values`.
- All boot protocol and transition preflight negative-path cases passed, ending with `KM:BOOTPREFLIGHT:COMPLETE`.
- CPU physical-address detection, PMM physical-limit tests, and `KM:VMMTEST:PHYSADDR:PASS` passed.
- Framebuffer descriptor preflight, PMM preflight/basic tests, all VMM address/alias/large-page/non-present/parent/dormant/permission suites, memory-region permission checks, framebuffer initialization/pixel checkpoints, and CPU permission fault tests passed.
- Final marker: `KM:CPU:FAULTTEST:COMPLETE`.

This validates the recent boot-entry dispatch and preflight changes on the normal Release x64 QEMU/OVMF path. It does not validate malformed unmapped-but-canonical boot pointers, an induced EFI `ExitBootServices()` retry failure, or real hardware. No real-hardware result is claimed.


## Protocol v3 ABI layout guards

Reviewed all protocol-v3 structure definitions and their active producer/consumer uses. Added C/C++-compatible compile-time layout guards to `Boot/WinOSBootProtocol.h` using `offsetof` and fixed-width size checks.

Pinned layouts:
- `WINOS_MEMORY_REGION`: 32 bytes; `Attributes` offset 24.
- `WINOS_FRAMEBUFFER`: 64 bytes; `Flags` offset 40; channel masks begin at offset 48.
- `WINOS_BOOTSTRAP_MEMORY`: 56 bytes.
- `WINOS_BOOT_X86_64_STATE`: 56 bytes; recursive index offset 48.
- `WINOS_BOOT_INFO`: 184 bytes; framebuffer offset 48, bootstrap arena offset 112, architecture-state address offset 168.

These assertions make unexpected compiler packing/alignment changes fail at compile time rather than silently changing the handoff ABI. They do not change any structure fields, offsets, or the protocol version.

Implementation:
- `972eb17e5b22ab3eafb71ff716941770997c594c` — `Lock protocol v3 ABI layouts`.

Clean Release x64 build and QEMU/OVMF validation update (Dec 5, 2026): user supplied the successful boot log after the ABI-guard change. The compile-time layout guards therefore compiled successfully in the Release x64 build. The QEMU/OVMF run passed the full boot-protocol preflight (including derived transition-value extraction and all negative-path cases), framebuffer descriptor preflight, CPU physical-address policy checks, PMM input/basic tests, all VMM address/alias/large-page/non-present/remap/parent/dormant/permission suites, effective-memory-permission inventory, framebuffer initialization and pixel checkpoints, and controlled CPU permission-fault tests. The final marker was `KM:CPU:FAULTTEST:COMPLETE`. This validates the normal Release x64 QEMU/OVMF path with the ABI guards present; it does not establish real-hardware validation or test every malformed pointer/firmware failure scenario.

Next Phase 0 item: continue the protocol-v3 producer/consumer contract audit at the EFI adapter boundary. Verify that every field and range promised by `WINOS_BOOT_INFO` is populated consistently, every required range is mapped with the permissions expected by the kernel, and no firmware-only assumptions leak into the generic protocol. Keep this as a source audit first; only make narrow changes where a concrete mismatch is found.


## Protocol v3 EFI producer/consumer contract audit

Reviewed `Boot/WinOSBootProtocol.h`, the EFI translation and handoff path in `EFI/main.c`, the x86-64 page-table builder in `EFI/X64Paging.h`, the protocol PMM initialization path, and the kernel's boot-transition/framebuffer validation.

### Producer population and mapping

- EFI initializes the protocol header with the v3 magic/version, full header size, x86-64 architecture, and zeroed reserved fields.
- The translated memory-region array is populated from the final EFI memory map. Each entry receives a WinOS memory classification, zero reserved/attribute fields, and physical base/length values. The kernel consumes this WinOS array; it does not need the raw EFI descriptor buffer after `ExitBootServices()`.
- The producer fills the bootstrap arena descriptor, x86-64 state, and framebuffer descriptor. The active root is the first page of the page-table pool; its virtual address points to the arena mapping of that same page. The recursive mapping index is supplied.
- Before handoff, the EFI mapper establishes and audits mappings for the kernel image, complete bootstrap arena, boot-info structure, architecture state, translated region-array capacity, firmware-stack transition range, dedicated kernel stack, external page-table allocation, and framebuffer. The dedicated kernel stack is RW/NX, and its adjacent guard pages are checked unmapped. The framebuffer mapping is writable and cache-disabled.
- The raw EFI memory-map buffer is used by the producer to translate the map and complete `ExitBootServices()`; it is not exposed as the protocol's memory map. The protocol points to the separate translated `WINOS_MEMORY_REGION` array, which is explicitly mapped for the kernel.
- The kernel PMM validates the protocol header, memory-map address/count/stride arithmetic, region metadata and ranges, bootstrap bitmap backing, and physical-address limit before adopting the supplied bitmap. The x86-64 transition validator checks the architecture-state range and stack/root contract before reading transition values.

### Contract limitation found: framebuffer is mandatory today

The protocol header says `Framebuffer.Flags == 0` means unavailable, which leaves room in the ABI for a producer without a framebuffer. The current x86-64 implementation does not yet support that case:
- `PrepareWinOSX64Handoff()` rejects the handoff if GOP is absent or its pixel format is unsupported.
- The kernel's `KernelMainV2()` unconditionally validates the framebuffer and uses it for staged diagnostics.
- The memory-permission audit also expects the framebuffer mapping to exist.

This is a current implementation limitation, not an ABI layout defect. Do not silently treat the framebuffer as optional in the current x86-64 boot path. A future headless-capable revision must coordinate the EFI producer, kernel initialization, diagnostics, and tests before allowing the unavailable descriptor.

### Audit result

No producer/consumer field-population or required-range mapping mismatch was found in the inspected protocol-v3 path. No code or ABI change was made. Keep the current framebuffer-required behavior explicit until headless boot is implemented deliberately.

Source audit only; the user's latest Release x64 QEMU/OVMF run validates the normal GOP-present path, but does not test missing GOP or unsupported pixel formats. No new build or runtime test was performed for this documentation-only audit.


## Phase 0 — P0.3 architecture-boundary audit (source review)

Reviewed the kernel entry dispatcher, legacy shared contract, legacy PMM/VMM, graphics and HID implementations, PCI/audio headers, and both native project files.

### Confirmed separation

- The EFI project is a separate native project and links EDK II libraries. The kernel project does not list EFI libraries or an EFI project dependency.
- The active protocol-v3 initialization path uses `Boot/WinOSBootProtocol.h`, the WinOS generic PMM, and the x86-64 VMM backend. The v3 kernel path does not parse EFI memory descriptors or call UEFI boot services.
- The EFI producer remains responsible for translating firmware memory descriptors into WinOS memory-region records.
- The protocol-v3 PMM is generic with respect to the bootloader's source memory-map format. The x86-64 page-table implementation and CPU-specific transition code are explicitly architecture-specific in behavior, although some architecture-specific files remain under the legacy `CrucialInternals` directory.

### Remaining legacy coupling and architectural placement

1. **Reachable legacy boot path:** `Kernel/main.cpp` still includes `Shared.h`, the legacy PMM/VMM, and legacy graphics API. If the boot magic is not v3, it dispatches to the legacy `BOOT_CONFIG` path. This keeps the old path reachable and makes the kernel's public entry contract broader than the new WinOS protocol.
2. **EFI-shaped memory model:** `Kernel/CrucialInternals/PMM.h` defines and parses a UEFI memory-descriptor prefix, assumes conventional memory is identity-mapped, and allocates its bitmap from that identity mapping. `Kernel/CrucialInternals/VMM.h` takes the active CR3 directly and uses identity-mapped page-table pointers. These are legacy assumptions and must not be reused as generic kernel interfaces.
3. **Mixed-purpose shared header:** root `Shared.h` contains legacy `BOOT_CONFIG`/GOP/mouse/assets/font structures and WDLL format declarations. These are unrelated contracts and should not remain bundled in the long-term kernel/EFI boundary.
4. **Legacy graphics dependency:** `Kernel/Graphics/Graphics.h/.cpp` accepts `BOOT_CONFIG` and translates its GOP-shaped fields into the SDK framebuffer structure. The protocol-v3 path currently bypasses this API and performs direct framebuffer writes.
5. **Hardware-specific drivers:** `Kernel/HIDs/Drivers.cpp` uses x86 port I/O for the legacy PS/2 controller and synchronizes mouse state through `GlobalConfig`/ `BOOT_CONFIG`. `Kernel/CrucialInternals/PCI.h` uses legacy x86 PCI configuration ports. The Intel HDA header builds on those interfaces and assumes identity-mapped MMIO. These are hardware/architecture backends, not portable kernel interfaces.
6. **Architecture code placement:** GDT/IDT implementation and assembly still live under `CrucialInternals`; they are x86-64 mechanisms and belong behind an architecture-owned boundary. Their current location is organizational debt, not evidence of an EFI dependency.
7. **Build inclusion:** the kernel project compiles legacy graphics and HID translation units and lists the legacy PMM/VMM and PCI headers. The fallback path in `main.cpp` instantiates the legacy PMM/VMM and invokes legacy graphics initialization. Thus these are not merely abandoned files sitting outside the build.

### Recommended migration order

- Keep the working protocol-v3 path unchanged while retiring the legacy boot fallback deliberately; do not delete `BOOT_CONFIG` while compiled consumers still reference it.
- Split the old boot payload from WDLL declarations before removing the legacy header, so the two contracts can evolve independently.
- Remove or redesign the legacy PMM/VMM and graphics consumers as part of retiring the fallback; do not adapt their EFI-shaped assumptions into the v3 interfaces.
- Separate generic device-facing interfaces from x86-64 implementations for PS/2, PCI configuration access, and MMIO mapping. Keep hardware drivers out of the boot protocol.
- Relocate GDT/IDT and their assembly into the x86-64 architecture area only when project-file paths and all references can be updated atomically.

### P0.3 audit result

The active v3 boot path has a meaningful bootloader-independent contract, but the complete kernel project is not yet architecturally clean: the reachable legacy entry path and compiled legacy subsystems remain. No source code was changed during this audit. The next safe implementation step is to make the v3 entry contract exclusive and retire the legacy fallback together with its dependent code, but that is a coordinated change requiring a clean Release x64 build and QEMU/OVMF validation. This source review does not claim that change has been implemented or tested.


### EFI adapter audit — current-source re-verification (Dec 5, 2026)

Re-fetched the current `main` sources and rechecked the producer path in `EFI/main.c` against the v3 ABI and kernel consumers:

- The producer queries and validates the EFI descriptor version/stride, allocates the translated region array before the final map query, and translates the refreshed map into fixed-layout `WINOS_MEMORY_REGION` records. Firmware descriptor fields are not copied into the protocol beyond the WinOS classification and physical range.
- The `ExitBootServices()` loop refreshes the map key on each attempt. Between a successful `GetMemoryMap()` and the corresponding exit call, it performs only local translation/structure writes and the exit call; it does not log or allocate. If the map buffer is too small before the first exit attempt, it grows both buffers and maps the replacement region array. If growth is needed after an exit attempt, it fails closed rather than calling other Boot Services.
- The final boot-info fields are populated from the refreshed map and preallocated storage immediately before `ExitBootServices()`. The framebuffer descriptor is snapshotted before the retry loop, and the current handoff advertises it as present, mapped, and writable only when GOP data is supported.
- `PrepareWinOSX64Handoff()` maps and verifies the image, arena, boot-info, architecture state, translated region-array capacity, firmware transition stack, dedicated kernel stack, external page-table pages, and framebuffer. It verifies the dedicated stack as writable/non-executable and checks the adjacent guard pages are unmapped. The framebuffer mapping is writable and uses the cache-disable page attribute.
- The kernel PMM consumes only the translated WinOS region array and producer-supplied bitmap backing; the x86-64 transition path consumes the architecture-specific state. This preserves the intended split between generic protocol data and architecture-specific transition data.

Current-source references re-fetched:
- `EFI/main.c` blob SHA: `accdfb1c7d9507b154f4dcb6f2154d938c52a7a4`.
- `Boot/WinOSBootProtocol.h` blob SHA: `e4eb38a7b200f7fa66013a53c54ddf6f06f3a57e`.
- `Kernel/Memory/PhysicalMemoryManager.cpp` blob SHA: `0f9d65c10e35b28eb15b436c46311357b580466c`.

No producer/consumer mismatch requiring a code change was found in this re-verification. The earlier limitation remains: framebuffer-less handoff is represented in the ABI but is not supported by the current x86-64 boot path. The audit also does not prove behavior under an induced `ExitBootServices()` retry failure, buffer-growth failure, unsupported firmware descriptor version, or unsupported GOP format. This is source review only; it is not a new build or runtime validation.


## Phase 0 — non-EFI bootloader readiness audit (source review)

Reviewed the v3 protocol header, x86-64 transition validator/entry path, protocol PMM consumer, and EFI page-table handoff implementation. This audit asks whether a second, non-EFI producer could implement the existing contract without relying on undocumented EFI behavior.

### What is already producer-neutral

- The protocol header explicitly describes a WinOS-owned handoff ABI; its addresses are fixed-width 64-bit values rather than native pointer-sized fields.
- The memory map uses WinOS memory classifications and a declared entry stride. The PMM validates the stride, count arithmetic, virtual range, region metadata, alignment, overlap, and physical-address limit rather than parsing EFI descriptors.
- Bootstrap bitmap and page-table storage are supplied by the producer. The kernel does not select arbitrary physical addresses and cast them into pointers.
- The x86-64 state describes the active page-table root, its virtual access address, recursive mapping index, retained transition stack, and dedicated kernel stack. The VMM accesses page-table levels through the recursive mapping rather than assuming arbitrary physical memory is identity-mapped.
- The handoff has no EFI handle, system-table pointer, memory-descriptor type, or Boot Services dependency in the v3 structures or active v3 initialization path.

### Gaps before calling the contract a complete external-loader specification

1. **Entry CPU state and calling convention are not fully specified.** The current kernel PE entry is reached through the EFI application's x86-64 function-call environment. The protocol header does not define the required entry register state, stack alignment/shadow-space rules, preserved registers, or whether interrupts must be disabled before entering the kernel. A non-EFI loader must not guess these from the current EFI implementation.
2. **Paging-mode requirements are partly implicit.** The kernel rejects LA57 and PCID in CR4 and expects four-level paging plus a valid recursive PML4 slot. These are implementation requirements, but the public x86-64 state comments do not yet define the complete required CR0/CR3/CR4/EFER state, canonical-address width, or page-size assumptions as a normative checklist.
3. **The transition-stack semantics need sharper wording.** StackBase/StackSize describe a retained firmware stack range, but a non-EFI producer has no firmware stack. The ABI should describe this as a producer/loader transition stack (or explicitly define whether it is optional) in a future version. Do not reinterpret or rename fields in v3 because that would alter the approved contract.
4. **Architecture extensibility is declared ahead of implementation.** WINOS_BOOT_ARCH_AARCH64 exists, but v3 only defines WINOS_BOOT_X86_64_STATE, and the current kernel entry rejects every architecture other than x86-64. The enum value is not evidence that AArch64 boot is implemented.
5. **Memory-region policy is not yet a full loader conformance spec.** The kernel enforces important structural constraints, but the protocol documentation should eventually define producer obligations for complete physical coverage, treatment of unclassified/reserved ranges, reclaim timing for bootloader-owned memory, ordering expectations, and which allocations must remain reserved after handoff.
6. **Framebuffer is currently mandatory in practice.** Although the descriptor can encode unavailable, PrepareWinOSX64Handoff() rejects absent/unsupported GOP and KernelMainV2() unconditionally validates and uses the framebuffer. A non-EFI producer must currently provide a supported mapped, writable framebuffer or it cannot use this kernel path.

### Readiness verdict

A non-EFI x86-64 loader can target the existing v3 data structures in principle, provided it reproduces the current x86-64 handoff mappings and transition state. However, v3 is currently a working internal ABI, not yet a sufficiently precise, independently implementable loader specification. The largest blocker is the undocumented machine-entry contract, followed by implicit paging requirements and the firmware-specific wording of the transition stack.

### Recommended follow-up (no ABI change now)

- Keep protocol v3 frozen while writing a separate x86-64 producer-conformance document that records the exact current entry contract from the assembly transition stub and kernel checks.
- Define explicit requirements for CPU mode, paging, CR4/EFER features, interrupt state, stack/calling convention, mapped ranges, and framebuffer availability.
- In a future protocol revision, replace firmware-specific terminology with producer-neutral terminology and add an architecture-specific state definition only when that architecture's kernel entry is implemented.
- Do not add an AArch64 producer or change the architecture enum merely to make the header appear more complete.

Source audit only. No code, ABI, or project-file changes were made, and no new build or runtime test was performed.


### x86-64 boot producer conformance document — Dec 5, 2026

Inspected the actual kernel transition assembly and entry path before documenting the external-loader contract:
- `Kernel/Architecture/x86_64/Stack.asm` receives the boot-info pointer in RCX and exclusive dedicated-stack top in RDX, aligns RSP to 16 bytes, reserves 32-byte Microsoft x64 shadow space, calls `KernelMainV2`, and halts permanently if it returns.
- The PE entry symbol is `KernelMain`; `Kernel/main.cpp` dispatches protocol v3 to `KernelStartV2`.
- `KernelStartV2` rejects CR4.LA57 and CR4.PCIDE, temporarily clears CR4.PGE around CR3 installation when necessary, and disables maskable interrupts immediately before the CR3 transition.
- The later CPU permission prerequisite requires CR0.WP and EFER.NXE. The source does not enable those features for the producer.
- The post-switch kernel path checks effective mappings for image sections, handoff structures, bootstrap arena, transition stack, dedicated stack, and framebuffer. The current initialization path requires a supported mapped/writable framebuffer despite the ABI's unavailable-framebuffer representation.

Created `WINOS_BOOTLOADER_CONFORMANCE_X64.md` as a separate source-derived contract. It documents the current PE entry calling convention, paging/CPU prerequisites, mapping obligations, x86-64 architecture-state requirements, stack-switch behavior, framebuffer requirement, and current limitations. It distinguishes observed kernel checks from conservative producer-side recommendations.

No protocol-v3 fields, layouts, magic, or version were changed. No kernel code or project files were changed. This was source inspection and documentation only; no build, QEMU run, or non-EFI boot test was performed.

Verified document blob SHA: `5e9212cb89383503f02a26c3e814ec34e53c5c53`.


### x86-64 producer conformance — memory-map and paging-pool refinement (Dec 5, 2026)

Rechecked the new conformance document against the current PMM and VMM implementations and the EFI page-table builder. Expanded `WINOS_BOOTLOADER_CONFORMANCE_X64.md` with implementation-backed requirements:
- The recursive PML4 entry must be present, writable, NX, non-large-page, and point back to the active root.
- The root physical address must be inside the declared page-table pool; its virtual address must match the corresponding offset in the arena mapping. The pool and bitmap backing cannot overlap.
- The PMM requires a nonempty, aligned, canonical memory-region array with a valid stride; defined memory types; zero reserved/attribute fields; nonempty ranges with page-aligned, non-overlapping extents; and a highest physical end within the CPU limit.
- The map need not be sorted or gap-free. Uncovered pages remain reserved because the bitmap starts fully allocated and only explicitly USABLE ranges are freed.
- Bitmap backing must be large enough for the map's highest physical end and lie wholly inside one non-USABLE region. Only USABLE memory is currently allocatable; BOOTLOADER_RECLAIMABLE and ACPI_RECLAIMABLE are not automatically reclaimed.

The current EFI translation maps conventional memory to USABLE, boot-services code/data to BOOTLOADER_RECLAIMABLE, ACPI reclaim memory to ACPI_RECLAIMABLE, MMIO to MMIO, unusable memory to BAD, and remaining types to RESERVED.

No code or ABI changes. Source review and documentation only; no build or runtime test. Conformance document re-fetched and verified at blob SHA `5108ecd2bde35ce74e451acfbc83e27f38f8758f`.


### Legacy boot-payload dependency recheck — Dec 5, 2026

Re-searched current source references and re-fetched the shared header and compiled consumers. The legacy fallback removal boundary is confirmed:
- `Kernel/main.cpp` owns the v2/legacy dispatch and defines `GlobalConfig`; its fallback branch instantiates legacy PMM/VMM, calls legacy graphics initialization, and reads GOP fields.
- `Kernel/Graphics/Graphics.cpp` and its header expose initialization from `BOOT_CONFIG`; the active v3 path bypasses this API.
- `Kernel/HIDs/Drivers.cpp` is the only other live `GlobalConfig` consumer found. It writes legacy mouse coordinates/buttons through `GlobalConfig->Mouse` and clamps coordinates using GOP resolution. The PS/2 input implementation itself is separate from the boot-payload coupling.
- Root `Shared.h` currently combines legacy asset/font/mouse/GOP/BOOT_CONFIG definitions with WDLL format declarations. Removing its legacy payload definitions before splitting WDLL declarations would break unrelated WDLL consumers.
- Legacy `Kernel/CrucialInternals/PMM.h` parses the UEFI memory-descriptor prefix and identity-maps bitmap/page-table physical addresses. Legacy `VMM.h` reads CR3 directly and assumes identity-mapped page-table pointers. These must not be retained as protocol-v3 generic memory managers.

Safe removal order remains: first separate WDLL declarations from the legacy shared payload header; then decouple or retire HID mouse-state synchronization and legacy graphics; then remove the BOOT_CONFIG fallback from Kernel/main.cpp together with legacy PMM/VMM consumers; finally remove stale project includes/compilation entries and validate a clean Release x64 build plus QEMU/OVMF protocol-v3 tests. This is a dependency audit only; no source code was changed.


### WDLL / Shared.h separation audit — Dec 5, 2026

Re-fetched `Shared.h`, searched the repository for every WDLL symbol and legacy payload type, and inspected the WDLL specification, editor build manager, and direct `Shared.h` consumers.

Findings:
- `WDLL_HEADER`, `WDLL_MAGIC`, `WDLL_FORMAT_VERSION`, and `WDLL_ARCHITECTURE` have no code consumers anywhere in the current repository. Their only occurrences are the preliminary declarations in `Shared.h` and explanatory text in `docs/architecture/WDLL-Specification.md`.
- The WDLL specification is explicitly a draft proposal / not implemented. It describes the current compiler output as an ELF64 shared object (ET_DYN), while `Editor/BuildManager.cs` confirms the editor currently emits a `.elf` and explicitly says packaging into `.wdll` is a later stage. The kernel has no WDLL loader, relocation/linking, symbol resolution, or lifecycle implementation.
- Therefore the current `WDLL_HEADER` is not yet a stable producer/consumer ABI. Moving it unchanged into a public SDK header would prematurely imply a finalized binary contract. Preserve it as preliminary design material until the container format and package layout are finalized; then publish a versioned SDK format header with explicit size/offset assertions and documented endianness/alignment rules.
- `Shared.h` itself is a legacy cross-boundary payload header: EFI owns a global `BOOT_CONFIG`; the legacy kernel fallback consumes it; graphics exposes `Initialize(const BOOT_CONFIG*)`; HID mouse synchronization writes the old mouse object and clamps against GOP dimensions.
- Other current `Shared.h` includes are transitive integer-type dependencies in HID, PCI, VMM/PMM, and audio headers. They should use the appropriate standard fixed-width integer include or their actual owning interface rather than retaining the entire legacy payload header.
- The asset/font/GOP/mouse declarations are currently only materially consumed by the EFI producer and legacy fallback paths. Repository search found no code use of the WDLL declarations outside their own header.

Recommended split, without changing behavior:
1. Keep the old payload declarations in a clearly named temporary compatibility header (for example `Boot/LegacyBootConfig.h`) while the fallback exists.
2. Update EFI and the legacy kernel/graphics/HID consumers to include that header explicitly.
3. Replace incidental `Shared.h` includes used only for integer types with `<stdint.h>` (and `<stdbool.h>` only where C needs it).
4. Remove root `Shared.h` after all references are gone; do not move the current WDLL header definition into the SDK yet.
5. When WDLL packaging becomes real, define the stable file/container ABI in a dedicated SDK-owned header and add compile-time layout guards plus producer/loader conformance tests.

No code was changed. This is a source/reference audit only; no build or runtime test was performed.


### WDLL declaration removal — Dec 5, 2026

Following the consumer audit, removed the unused preliminary `WDLL_HEADER`, `WDLL_MAGIC`, `WDLL_FORMAT_VERSION`, and `WDLL_ARCHITECTURE` declarations from root `Shared.h`. Repository-wide code search found no consumers; only the header and WDLL draft documentation referenced them. The declarations were deliberately not moved into the SDK because the container ABI is not finalized.

Updated `docs/architecture/WDLL-Specification.md` to reflect that no stable WDLL container header is currently published and that the future format must define its complete header, manifest/payload layout, alignment, bounds, architecture identifiers, and compatibility rules.

Verified:
- `Shared.h` blob SHA: `23fa6196f486300ab76904cf4114a661a5ff252b`
- `docs/architecture/WDLL-Specification.md` blob SHA: `070f388b2add260ab2f137bacb4c67b448d63bb8`

Commits: `125ff183` (remove unused declaration), `0a1d493e` (document format status). This was a declaration/documentation cleanup only; no build or runtime test was performed. The remaining `Shared.h` content is still the legacy EFI/BOOT_CONFIG payload and its consumers have not yet been migrated.


### Legacy payload header isolation — Dec 5, 2026

Migrated the legacy cross-boundary payload definitions out of root `Shared.h` into `Boot/LegacyBootConfig.h`. Updated the actual EFI and legacy-kernel consumers to include the new path:
- `EFI/main.c`
- `Kernel/main.cpp`
- `Kernel/Graphics/Graphics.h`
- `Kernel/HIDs/Drivers.cpp`

Removed incidental dependencies on the legacy payload header from files that only needed fixed-width integer/size types:
- `Kernel/HIDs/HIDs.h`
- `Kernel/CrucialInternals/PCI.h`
- `Kernel/CrucialInternals/PMM.h`
- `Kernel/CrucialInternals/VMM.h`
- `Kernel/Drivers/Audio/AudioDriver.h`

Added `Boot/LegacyBootConfig.h` to both EFI and Kernel Visual Studio project header lists. Removed the root `Shared.h` entry from README's repository tree and removed stale `Shared.h` references from SDK framebuffer comments. Root `Shared.h` is now deleted.

Direct re-fetch verification confirmed all migrated source files include the intended replacement and no longer include `Shared.h`. The repository code-search index still returned stale pre-migration matches, so verification relied on direct current-branch file fetches rather than those cached search excerpts.

Important boundary: this is a header ownership cleanup, not retirement of the legacy boot path. `BOOT_CONFIG`, legacy PMM/VMM, old graphics initialization, and HID mouse synchronization still exist; they now depend on an explicitly named compatibility header. Protocol-v3 structures and initialization are unchanged.

No build or runtime test was performed. The user must run Release x64 build before treating the include migration as compile-validated.


### HID mouse / legacy payload decoupling — Dec 5, 2026

Removed the HID driver's direct dependency on `GlobalConfig` and `BOOT_CONFIG`:
- Deleted the legacy mouse-state synchronization helper that wrote coordinates/buttons into `BOOT_CONFIG::Mouse`.
- Mouse screen-bound clamping now reads dimensions from the public `WinOS::Graphics::GetFramebuffer()` interface when a framebuffer is available. Without an initialized framebuffer, the handler leaves coordinates unclamped rather than consulting the legacy GOP snapshot.
- `Kernel/HIDs/Drivers.cpp` now includes the public SDK graphics interface directly, not the legacy internal graphics header, so it does not transitively include `Boot/LegacyBootConfig.h`.

The legacy `MOUSE_STATE` type and `BOOT_CONFIG::Mouse` field remain in the compatibility header for now; they are no longer synchronized by the HID driver and can be considered for removal when the legacy fallback is retired. `GlobalConfig` remains in `Kernel/main.cpp` solely for the legacy fallback path.

Verified current `Drivers.cpp` blob SHA: `6a9db604fd9061a1da0fb65a51cad3d79f3b7ed2`. No build or runtime test was performed.


### Graphics / protocol-v3 integration boundary recheck — Dec 5, 2026

Inspected the current graphics implementation and protocol-v3 kernel entry after removing HID's `GlobalConfig` dependency:
- `Kernel/Graphics/Graphics.cpp::Initialize(const BOOT_CONFIG*)` is called only by the legacy fallback in `Kernel/main.cpp`.
- The public SDK `WinOS::Graphics::GetFramebuffer()` / `WritePixel()` API is backed by the static framebuffer initialized by that legacy `Initialize` function.
- The active protocol-v3 `KernelMainV2` validates `WINOS_FRAMEBUFFER` and draws its diagnostic pixels directly from the boot-info descriptor. It does not initialize the SDK graphics framebuffer object.
- `WritePixel()` has no production kernel call site in the current source; its only separate call site found is the SDK graphics header test.
- `InitMouse()` likewise has no current call site. The HID driver is compiled, but this audit found no active initialization path for it.

Implication: the HID driver's new bounds lookup is safe when the legacy graphics object has been initialized; on the active v3 path the SDK framebuffer object remains empty. Before enabling HID under v3, add a protocol-neutral graphics initialization path that consumes the validated WinOS framebuffer descriptor, then route both legacy and v3 initialization through the same SDK framebuffer state. Do not reintroduce a dependency on `BOOT_CONFIG`.

No further code change was made for this finding. Source inspection only; no build or runtime test.


### Protocol-neutral graphics initialization — Dec 5, 2026

Implemented a single SDK framebuffer initializer that consumes the producer-neutral `WINOS_FRAMEBUFFER` descriptor rather than the legacy `BOOT_CONFIG` / GOP-shaped structure.

Changes:
- `Kernel/Graphics/Graphics.h` now depends on `Boot/WinOSBootProtocol.h` and declares `Initialize(const WINOS_FRAMEBUFFER&)`; it no longer includes `LegacyBootConfig.h`.
- `Kernel/Graphics/Graphics.cpp` validates the descriptor flags/reserved field, nonzero and aligned physical/virtual addresses, nonzero dimensions, pixel stride, physical/virtual range overflow, required buffer size, supported pixel format, and bitmask consistency before publishing the static SDK framebuffer state.
- Active protocol-v3 `KernelMainV2` initializes the SDK graphics state immediately after framebuffer descriptor preflight and emits `KM:GRAPHICS:SDK:OK` on success. This happens before HID can rely on `GetFramebuffer()`.
- The legacy `BOOT_CONFIG` fallback now converts its GOP snapshot into a `WINOS_FRAMEBUFFER` descriptor in `Kernel/main.cpp` and calls the same initializer. EFI-specific field translation remains isolated in that compatibility adapter.
- The graphics implementation and internal header no longer depend on `LegacyBootConfig.h`.

Commits:
- `4939170` — neutral graphics initializer
- `d0ae575` — remove legacy payload from graphics interface
- `4a2f27e` — initialize graphics on protocol-v3 path
- `c972900` — adapt legacy fallback to neutral descriptor
- `3f76dcd` — correct graphics debug marker newline
- `46784b7` — harden descriptor address/range validation

Direct re-fetch verified the updated files and confirmed the v3 initializer call and legacy adapter are present. This is source-level verification only: no Visual Studio build or QEMU/OVMF runtime test has yet been performed for these graphics changes. The previous successful QEMU log predates this change and must not be treated as validation of it.

Remaining graphics follow-up: consider routing the initial diagnostic pixel writes through the SDK `WritePixel()` API and add focused validation tests for the neutral initializer. The current v3 descriptor preflight remains the primary runtime validation gate. HID initialization itself is still not active.


Graphics follow-up appended to the same integration work:
- Added boot-time SDK graphics API checks in `Kernel/Boot/KernelEntryV2.cpp`: the active framebuffer state must match the validated descriptor, and `WritePixel()` must reject coordinates exactly at the width and height boundaries.
- Changed the center diagnostic white pixel to use `WinOS::Graphics::WritePixel()` rather than writing the framebuffer directly. This exercises the SDK pixel conversion/write path on the v3 boot route.
- Debug markers: `KM:GRAPHICS:PASS descriptor-state`, `KM:GRAPHICS:PASS x-boundary`, `KM:GRAPHICS:PASS y-boundary`; a failed check halts boot. The marker newline escapes were re-fetched and corrected to single C escape sequences.
- Latest `Kernel/Boot/KernelEntryV2.cpp` SHA: `f8f644c3a9b8c76cdf3d26269d49383b5161d725`.
- This remains unbuilt/unrun until the user performs a fresh Release x64 build and QEMU/OVMF boot.


Graphics validation refinement:
- `Kernel/Graphics/Graphics.cpp` now requires each RGB channel mask, and any nonzero reserved mask, to be contiguous in addition to being non-overlapping. This matches the current `PackChannel()` conversion algorithm, which scales a contiguous field after shifting it to bit zero; accepting sparse masks would have produced incorrect colors.
- Commit `8a0d781` — `Validate contiguous framebuffer channel masks`; verified source SHA `8197be957b6e848172bb52892465c67731199f78`.
- Still awaiting user-side Release x64 build and QEMU/OVMF validation for all graphics integration changes.


### Legacy BOOT_CONFIG fallback retirement — Dec 5, 2026

The legacy boot payload and kernel fallback have now been removed. This supersedes earlier context entries that described the fallback as still reachable.

Changes committed:
- `2efa044` — `Kernel/main.cpp` now accepts only `WINOS_BOOT_PROTOCOL_MAGIC`; unknown signatures halt. Removed the legacy `BOOT_CONFIG*` cast, `GlobalConfig`, old PMM/VMM initialization, legacy graphics adapter, and old logo/MTRR/cache-remapping path. The v3 pointer validation, relocation-anchor read, and `KernelStartV2()` handoff remain.
- `33432fc` — EFI no longer constructs `BOOT_CONFIG`. Removed `BuildBootConfig()`, deprecated PSF font loading, and legacy memory-map fields; EFI continues to prepare and pass `WINOS_BOOT_INFO` after `ExitBootServices()`.
- `216f56c` and `a6f5f2c` — removed the legacy header from both Visual Studio project files.
- `dde36a2` — deleted `Boot/LegacyBootConfig.h`.

Direct current-branch fetch verification:
- `Kernel/main.cpp`, `EFI/main.c`, `Kernel/Graphics/Graphics.h`, `Kernel/Graphics/Graphics.cpp`, and both project files contain no `BOOT_CONFIG`, `BootConfig`, `LegacyBootConfig`, `GlobalConfig`, or `GOPExports` references.
- `Boot/LegacyBootConfig.h` returns 404 (deleted).
- The active protocol-v3 path remains the sole kernel entry route.

Important: this is source-level verification only. The user's supplied QEMU/OVMF log validates the graphics integration immediately before this removal, not these new edits. A fresh Release x64 build and QEMU/OVMF boot are required before considering fallback retirement runtime-validated. Expected existing v3 and graphics test markers should remain, including `KM:GRAPHICS:PASS descriptor-state`, `x-boundary`, and `y-boundary`.

The legacy `Kernel/CrucialInternals/PMM.h` and `VMM.h` files may now be dead code; audit their remaining references and project exposure separately before deleting or migrating them. Do not remove them in this change without confirming all consumers.


### Legacy PMM/VMM retirement — Dec 5, 2026

This supersedes earlier context statements that the `CrucialInternals` PMM/VMM remained reachable through the legacy boot fallback.

Changes committed:
- `5c93377` — migrated the dormant HDA driver header away from `CrucialInternals/VMM.h` to the active `WinOS::Architecture::X86_64::VirtualMemoryManager` API. Its MMIO mapping now requests Present + Writable + CacheDisable + NoExecute and rejects an unaligned BAR base. The HDA driver still has no active initialization/call site; this is interface migration, not hardware validation.
- `963f111` — removed legacy PMM/VMM header entries from `Kernel/WinOS-Kernel.vcxproj`.
- `2814c83` — deleted `Kernel/CrucialInternals/PMM.h`, which parsed UEFI memory descriptor prefixes and used an identity-mapped bitmap.
- `18f1855` — deleted `Kernel/CrucialInternals/VMM.h`, which assumed identity-mapped page-table pointers and used the legacy PMM.

Current boundary:
- The only active PMM implementation is `Kernel/Memory/PhysicalMemoryManager.h/.cpp`, consuming WinOS protocol memory-region records.
- The active x86-64 VMM is `Kernel/Architecture/x86_64/VirtualMemoryManager.h/.cpp`, using the protocol's recursive mapping and bootstrap page-table pool.
- The audio driver header now names the active VMM type and no longer includes the retired header. The HDA implementation is still draft/inactive and needs a separate hardware-driver review before activation.
- Direct current-branch fetches verified the two deleted headers return 404, the audio header has no legacy VMM include or `MapMemory()` call, the project file no longer lists the deleted headers, and the active PMM/VMM sources contain no legacy boot-payload references.

No build or runtime validation has been performed for these changes. In particular, the HDA mapping adaptation is source-only and must not be interpreted as tested hardware support. Next validation remains a fresh Release x64 build and QEMU/OVMF boot. Continue with the remaining repository-wide Phase 0 source/project/documentation audit after that validation.


### Post-retirement source boundary audit — Dec 5, 2026

After retiring the legacy payload and PMM/VMM headers, a current-branch source/project check found:
- The kernel entry file and both kernel graphics files contain no `BOOT_CONFIG`, `LegacyBootConfig`, `Shared.h`, or old GOP payload references.
- Both Visual Studio project files no longer list `LegacyBootConfig.h`, `CrucialInternals/PMM.h`, or `CrucialInternals/VMM.h`.
- The active protocol header and protocol PMM/VMM files contain no EFI/UEFI type references.
- Repository search for UEFI headers and protocol includes finds UEFI headers only in `EFI/main.c`; firmware service-table access is confined to EFI loader/support files (`EFI/main.c`, `EFI/X64Paging.h`, `EFI/Debug.h`). No `Uefi.h` include was found.
- `README.md` contains no references to the deleted legacy payload or PMM/VMM headers.

GitHub's code-search index still returns stale excerpts from earlier revisions for some queries. All conclusions above were checked against direct current-branch file fetches where applicable; do not treat cached search excerpts as current source.

This is a source-boundary audit, not a build. The next gate is still a fresh Visual Studio 2026 Release x64 build and QEMU/OVMF run after the legacy PMM/VMM and HDA-header migration.

### Phase 0 validation and project-baseline follow-up — Dec 5, 2026

This entry supersedes the earlier pending-validation notes in the preceding audit sections.

#### Post-retirement Release x64 QEMU/OVMF validation

The user supplied a fresh Release x64 QEMU/OVMF boot log after removal of the legacy `BOOT_CONFIG` entry path and legacy PMM/VMM headers.

The log reaches `KM:CPU:FAULTTEST:COMPLETE` and confirms:
- Protocol-v3 boot preflight suite complete, including derived transition-value extraction.
- Framebuffer descriptor preflight complete.
- SDK graphics initialization and descriptor/bounds tests pass.
- GDT, IDT, CR0.WP and EFER.NXE prerequisites pass.
- PMM initialization, PMM preflight and PMM self-test pass.
- VMM initialization and address, alias, large-page, non-present, parent, dormant-permission and permission suites pass.
- Memory-permission audit passes for all listed ranges.
- Framebuffer and pixel checks pass.
- Controlled CPU permission-fault tests pass in QEMU/OVMF.

This validates the Release x64 build and current logged kernel path after the legacy fallback and PMM/VMM retirement. It is a VM result, not a real-hardware result.

Important qualification: `Kernel/Drivers/Audio/AudioDriver.h` is listed as a project header but no current translation unit includes it. Therefore the successful kernel build does **not** prove that the dormant HDA header compiles or that HDA hardware works. Its VMM API migration remains source-level only and must be separately reviewed before activation.

#### Solution and project configuration audit

Re-fetched `WinOS.sln`, EFI, kernel, SDK and editor project files, shared property sheets, and the kernel compile-flags file.

- The solution contains WinOS-EFI, WinOS-Kernel, WinOS-SDK and WinOS-Editor. WinOS-Studio is not present, as intended.
- Release|x64 maps all four projects to their Release|x64 / Release|Any CPU configurations and is the validated OS boot configuration.
- The solution's Debug configurations are not a coherent boot-validation configuration: EFI maps to Release|x64, while the kernel maps to Debug|x64. The Debug kernel configuration does not define the Release PE entrypoint/link settings or the post-build copy of the kernel into `Build/VirtualDrive/KERNEL`. A Debug solution build can therefore leave a stale Release kernel in the virtual-drive fixture. Do not use Debug builds to claim a fresh OS boot.
- WinOS-SDK is a header-only Visual C++ utility project.
- WinOS-Editor is a WPF `net10.0-windows` project. Its framework build path currently emits an ELF64 ET_DYN intermediate; it does not package .wdll files or provide a runtime loader.
- Every source, header, assembly and compile-flags path listed in the current kernel project file was directly fetched and verified to exist.
- `WinOS.props` retains the QEMU debug-port output argument and does not add a `-serial` argument.
- The repository tracks a prepared `Build/VirtualDrive/` test fixture. Do not blanket-ignore or delete it as generated output.

#### Documentation and repository hygiene

- Commit `4565843` corrected README claims about the legacy boot configuration and WDLL packaging/runtime status.
- Commit `ce109bd` corrected the Getting Started toolchain requirement so it no longer claims that .wdll building is implemented.
- Commit `46e93c1` added `Boot/WinOSBootProtocol.h` to the documented repository layout.
- Commit `4389004` added exact ignore rules for the local `Build/OVMF_X64.fd` firmware image and `Build/VirtualDrive/kernel-debug.log`, without ignoring the tracked virtual-drive fixture.
- These README and ignore changes were re-fetched after commit.

#### Remaining Phase 0 work

- Finish the source/project boundary audit and reconcile any remaining stale architecture documentation.
- Review dormant driver headers separately; do not treat project header listing as compilation or hardware validation.
- Prepare the final Phase 0 audit/release-baseline summary.
- Schedule one bundled real-machine validation session only after the remaining source-level work is complete. QEMU remains the routine regression environment.

No real-machine reboot is requested at this point.

#### Remaining dormant-driver and source-layout observations

- `Kernel/CrucialInternals/GDT.*` and `IDT.*` were actively used x86-64 architecture mechanisms stored under a generic directory. This organizational debt was resolved on 2026-12-05 by moving their C++, headers, and MASM sources into `Kernel/Architecture/x86_64/` and updating all active includes and project entries. A subsequent user-supplied fresh Release x64 QEMU/OVMF log confirmed both `KM:GDT:OK` and `KM:IDT:OK`; see the post-relocation validation section below.
- `Kernel/CrucialInternals/PCI.h` is currently included only by the dormant HDA header. No active PCI scanner call site was found. Its port-I/O implementation is an x86-specific hardware backend, not a generic PCI subsystem contract.
- `Kernel/HIDs/Drivers.cpp` is compiled, but `InitMouse()` has no current call site. The active entry path initializes GDT and IDT, but does not initialize the PS/2 mouse driver. Do not describe mouse hardware support as active runtime functionality yet.
- `Kernel/Drivers/Audio/AudioDriver.h` remains listed in the project but is not included by a translation unit. The HDA driver and PCI header therefore remain dormant declarations, not validated active drivers.
- These are recorded as Phase 0 source-boundary findings. No driver activation or source relocation was performed.

### Phase 0 architecture-target and PMM policy reconciliation — Dec 5, 2026

#### WDLL target roadmap correction

Reconciled `docs/architecture/WDLL-Specification.md` with the current WinOS-Base roadmap:
- x86-64 is the initial implementation target.
- AArch64 / ARM64 is a planned future target, not an initial implemented or runtime-supported target.
- The proposed initial WDLL executable representation is x86-64 ELF64 ET_DYN. AArch64 will need a separately defined ABI profile, ELF machine/feature subset, and relocation support before enablement.
- The draft remains a proposal. No WDLL package builder, loader, or runtime is implemented.

Commit: `d21f365` — `Align WDLL target roadmap with x86-64-first implementation`.

This corrects the earlier draft wording that described both x86-64 and AArch64 as initial supported targets. It does not remove the architecture-neutral design goal.

#### Physical-address audit reconciliation

Earlier Phase 0 entries described a fixed 52-bit ceiling embedded in the generic PMM. That finding is superseded by the Dec 4 architecture-policy implementation:
- `Kernel/Architecture/x86_64/PhysicalAddressPolicy.h` queries CPUID extended leaf `0x80000008`, validates the reported width (36–52 bits), and returns an exclusive physical-address limit.
- `Kernel/Boot/KernelEntryV2.cpp` obtains this limit before PMM initialization and passes it into the PMM and VMM.
- `EFI/X64Paging.h` has a corresponding EFI-side CPUID policy because EFI is a separate C project.
- The generic PMM no longer owns a fixed 52-bit physical-address ceiling.

A remaining architecture-boundary limitation is that `PhysicalMemoryManager.cpp` still implements `IsCanonicalVirtualRange()` using 48-bit x86-64 canonical-address rules. The PMM also assumes 4 KiB pages. This is acceptable for the only current kernel target, x86-64 four-level paging, but means the PMM is not yet architecture-neutral for a future AArch64 port. Keep this explicitly tracked; do not claim full architecture independence based only on removal of the physical-address constant.

No code change was made for this reconciliation. The current x86-64 Release QEMU/OVMF validation remains the relevant verified target.

#### Editor host platform versus framework target clarification

Re-fetched `Editor/WinOS-Editor.csproj`, `Editor/ToolchainConfig.cs`, and `Editor/BuildManager.cs`.

- `Platforms>AnyCPU;ARM64</Platforms>` in the WPF editor project describes the editor application's .NET build platforms / host architecture configuration. It does not establish an ARM64 WinOS kernel or WDLL target.
- The framework compiler target remains explicitly `x86_64-unknown-none-elf` in `ToolchainConfig.Target`.
- The current build manager compiles supported C/C++ translation units, skips assembly files, links an ELF64 shared-object intermediate, and explicitly leaves .wdll packaging as a later stage.
- Therefore, ARM64 appearing in the editor project configuration must not be cited as evidence of ARM64 framework support. The WDLL draft was corrected to state x86-64 first and AArch64 as a future target.

No project configuration or build behavior was changed.


## x86-64 descriptor-table source placement — 2026-12-05

- Moved `GDT.cpp`, `GDT.h`, and `GDT-assembly.asm` from `Kernel/CrucialInternals/` to `Kernel/Architecture/x86_64/`.
- Moved `IDT.cpp`, `IDT.h`, and `IDT-assembly.asm` to the same architecture-owned directory.
- Updated `Kernel/Boot/KernelEntryV2.cpp` includes and all six corresponding entries in `Kernel/WinOS-Kernel.vcxproj`.
- Verified each new file byte-for-byte against its old path before deleting the old path; verified all old paths return not found.
- Updated README repository tree to show `Kernel/Architecture/x86_64/`.
- This is an organizational move only. No GDT/IDT behavior, descriptors, interrupt vectors, assembly logic, or ABI was intentionally changed. A fresh Release x64 build and QEMU/OVMF run are still required to validate the updated project paths.


## Post-relocation Release x64 QEMU validation — 2026-12-05

- The user supplied a fresh Release | x64 QEMU/OVMF boot log after the GDT/IDT source relocation into `Kernel/Architecture/x86_64/`.
- The relocated descriptor-table code initialized successfully: `KM:GDT:OK` and `KM:IDT:OK`.
- Boot protocol preflight and framebuffer preflight suites completed. Graphics SDK descriptor and bounds tests passed.
- CPU permission prerequisites passed (`CR0.WP`, `EFER.NXE`). PMM initialization and all PMM preflight checks passed.
- VMM initialization and address, alias, large-page, non-present, parent-contract, dormant-permission, and permission regression suites passed.
- Memory permission audit passed for kernel code/data, active stack, boot info, memory map, architecture state, bootstrap arena, firmware stack, dedicated kernel stack, and framebuffer.
- Framebuffer initialization and pixel write completed. QEMU-only controlled CPU permission-fault tests passed for CR0.WP and EFER.NXE; final marker was `KM:CPU:FAULTTEST:COMPLETE`.
- This is user-supplied Release x64 QEMU/OVMF validation of the relocated source paths and current kernel test suite. It is not a new real-hardware validation and does not validate dormant HDA/PCI functionality or a non-EFI bootloader.


## Final Phase 0 source/project consistency reconciliation — 2026-12-05

- Repository-wide GitHub code searches for `BOOT_CONFIG`, `LegacyBootConfig`, `Shared.h`, the retired `CrucialInternals/PMM.h` and `VMM.h`, and old GDT/IDT paths found stale historical descriptions only in this development-context document. No active source/project dependency was found by those searches.
- The stale findings earlier in this document describing the reachable BOOT_CONFIG fallback, legacy EFI-shaped PMM/VMM, and Shared.h as active dependencies are historical audit snapshots. They were superseded by the Dec 5 removals. Current main-branch `Kernel/main.cpp`, `EFI/main.c`, active protocol header, PMM/VMM sources, and project files are the current authority.
- Search for UEFI boot-services table access found the UEFI service dependency in `EFI/main.c` and its configured EFI support libraries in `WinOS.props`; no kernel source match was returned. This is consistent with the intended EFI-producer / WinOS-protocol-kernel boundary.
- Re-verified the solution configuration mapping: Release | x64 maps EFI, kernel, and SDK to Release configurations and the editor to Release | Any CPU. The EFI Release post-build copies `WinOS-EFI.efi` to `Build/VirtualDrive/EFI/BOOT/BOOTX64.EFI`; the kernel Release post-build copies `WinOS-Kernel.bin` to `Build/VirtualDrive/KERNEL`.
- Debug solution mappings are not a fresh-boot validation path: EFI maps to Release | x64 while the kernel maps to Debug | x64, and the kernel Debug configuration has no post-build copy step. A stale Release kernel can remain in the virtual-drive fixture after Debug builds.
- `WinOS.props` launches QEMU/OVMF with the debug-port logfile at `Build/VirtualDrive/kernel-debug.log`; it does not include a `-serial` argument. README now documents Release | x64 as the validated boot configuration and explains the Debug caveat.
- The README still correctly identifies WinOS-Base as early alpha 1.0.0a, distinguishes WinOS-Editor from future WinOS-Studio, and states that WDLL packaging/runtime loading are not implemented. No release version bump is appropriate during this audit.
- The WDLL specification remains a draft proposal. The x86-64 bootloader conformance document remains source-derived and does not claim an implemented external loader or AArch64 entry path.
- No kernel behavior, protocol ABI, or project configuration was changed in this reconciliation. The user-supplied Release x64 QEMU/OVMF log validates the descriptor-table relocation and current test suite; physical-hardware validation remains outstanding.


## Physical-validation safety gate — 2026-12-05

- Source review found that `RunCpuPermissionFaultTests()` was called unconditionally at the end of kernel initialization. It deliberately triggers a supervisor write-protection page fault and an NX instruction-fetch page fault. These tests are appropriate for QEMU/OVMF regression testing but must not run during the planned physical-machine validation.
- Commit `66cd612` wraps both the test function and its invocation in `#if defined(WINOS_ENABLE_CPU_FAULT_TESTS)`. The default path emits `KM:CPU:FAULTTEST:SKIPPED:NOT_ENABLED`; enabling the macro runs the intentional fault tests. The macro must only be enabled for QEMU/OVMF, never for a physical machine.
- README documents this restriction. At the time of the original guard commit, no project configuration defined the macro by default; the current shared build setup now enables it automatically for Debug|x64 only, which is reserved for QEMU/OVMF.
- This source change has not yet been compiled or boot-tested. Before any physical-machine test, the user must build Release | x64 and confirm in QEMU/OVMF that the boot completes with `KM:CPU:FAULTTEST:SKIPPED:NOT_ENABLED` and no `KM:CPU:FAULTTEST:BEFORE` marker.
- The previously reported QEMU log validates the pre-guard implementation's fault-test behavior. It does not validate this new opt-in guard or the default skip path.

## Phase 0 closure — repository audit and release baseline — 2026-12-05

Phase 0 is closed. This section supersedes earlier "Remaining Phase 0 work" and "physical validation outstanding" notes above; those entries are historical snapshots from before the final validation.

### Final committed build fixture

- Commit `183f4a34310df334d0309873981a0d810e2c8395` (`debug`) is the current tip of `main`.
- It commits the refreshed EFI application at `Build/VirtualDrive/EFI/BOOT/BOOTX64.EFI` (40,224 bytes), the refreshed kernel at `Build/VirtualDrive/KERNEL` (76,288 bytes), and `Build/VirtualDrive/kernel-serial.log` (17,150 bytes).
- The serial log records the kernel image load as 76,288 bytes, matching the committed kernel fixture size.
- The committed QEMU/OVMF log completes boot preflight, framebuffer preflight, graphics SDK, GDT, IDT, CPU permission prerequisites, PMM, VMM, memory-permission audit, and framebuffer pixel-write checkpoints. It contains no failure marker.
- The final `KM:CPU:FAULTTEST:SKIPPED:NOT_ENABLED` marker is expected. This confirms the deliberate CPU fault tests are disabled in the default build used for physical validation.

### Final physical-machine check

- After the refreshed EFI and kernel were boot-tested on physical hardware, the user confirmed that the machine booted far enough to display all six framebuffer test pixels.
- The physical machine did not provide additional serial/debug diagnostics. Therefore, the physical result verifies the boot-to-framebuffer path and all six visible pixel writes, but does not independently verify every internal PMM/VMM/permission test. Those detailed suites are covered by the committed QEMU/OVMF log.
- No deliberate CPU fault tests were enabled or run on physical hardware.
- No further hardware reboot is required to close Phase 0.

### Phase 0 exit assessment

Completed:
- Repository and project-boundary audit.
- Removal of the legacy `BOOT_CONFIG` fallback and legacy shared-header dependency.
- Retirement of the obsolete EFI-shaped PMM/VMM headers.
- Protocol-v3 ABI layout guards and boot-entry/preflight validation.
- EFI producer and non-EFI consumer-boundary audit, with current x86-64 conformance requirements documented.
- Graphics SDK integration and framebuffer descriptor validation.
- x86-64 GDT/IDT source placement and project-file consistency.
- Release | x64 project/solution configuration review and tracked boot-fixture reconciliation.
- README, WDLL-status, architecture-target, and repository-hygiene corrections.
- Fresh Release x64 QEMU/OVMF validation after source relocation and the CPU fault-test safety gate.
- Physical boot-to-framebuffer validation with all six pixels visible.

### Explicit carry-forward items for later phases

These are known scope limitations, not Phase 0 blockers:
- A non-EFI bootloader has not been implemented or tested; the x64 conformance document is source-derived and is not yet a complete normative third-party loader specification.
- The current kernel boot path is x86-64, four-level paging, 48-bit canonical virtual addressing, 4 KiB pages, and requires a supported mapped writable framebuffer. AArch64 and headless boot are not implemented.
- Memory-map policy details needed for a fully portable external-loader contract remain future specification work.
- PCI/HDA and mouse paths remain dormant or uninitialized; their presence in project files does not establish working hardware drivers.
- WDLL packaging, loading, linking, and runtime execution remain unimplemented; the WDLL document is a draft.
- WinOS-Editor framework build workflow and SDK interfaces remain under development.
- The solution Debug configuration is not a valid fresh-boot validation configuration. Use Release | x64 and verify the resulting boot/log.

**Disposition:** Phase 0 — Repository audit and release baseline — complete. Proceed to Phase 1 — Bootloader-independent architecture — without claiming that future-phase capabilities above are already implemented.


## Phase 2 architecture rule — no in-kernel device drivers — 2026-12-21

- WinOS-Kernel must not contain device-specific driver implementations. All device drivers are separate WDLL modules managed through the kernel's Driver Manager and the WDLL runtime.
- Kernel-resident code may provide hardware-independent infrastructure required by drivers, including memory mapping, interrupt infrastructure, bus/device enumeration, resource arbitration, and authorization. Such infrastructure must not implement a specific device driver.
- Removed the dormant `Kernel/Drivers/Audio/AudioDriver.h` HDA driver header and its `Kernel/WinOS-Kernel.vcxproj` project entry. The header was not included by any translation unit and was not validated as a working driver.
- `Kernel/CrucialInternals/PCI.h` was referenced only by the removed HDA header in the audited source search. Its remaining status and whether PCI enumeration belongs in a generic kernel hardware service are Phase 2 audit items; do not silently classify it as a device driver or remove it without reviewing consumers.
- Historical Phase 0 notes describing the dormant HDA header are retained as historical audit records; this entry supersedes their statements about current repository state.


## Phase 2 architecture rule — no in-kernel device drivers — 2026-12-21 (expanded cleanup)

- WinOS-Kernel must not contain device-specific driver implementations. All device drivers are separate WDLL modules managed through the kernel's Driver Manager and WDLL runtime.
- Kernel-resident code may provide hardware-independent infrastructure required by drivers, including memory mapping, interrupt infrastructure, bus/device enumeration, resource arbitration, and authorization. Such infrastructure must not implement a specific device driver.
- Removed `Kernel/Drivers/Audio/AudioDriver.h` and its project entry. The dormant HDA header was not included by a translation unit and was not validated as a working driver.
- Removed the in-kernel PS/2 keyboard/mouse implementation `Kernel/HIDs/Drivers.cpp` and its public declarations `Kernel/HIDs/HIDs.h`, plus both project entries. Removed the dedicated keyboard/mouse IRQ stubs and IDT gates; CPU exception entry/dispatch remains intact.
- `Kernel/CrucialInternals/PCI.h` remains pending a separate infrastructure review. PCI enumeration/configuration access may belong to a generic kernel bus service, but it must not be coupled to any device-specific driver.
- Historical Phase 0 notes describing these dormant driver implementations are retained as historical audit records; this entry supersedes their statements about current repository state.
- Build and QEMU/OVMF validation are required after this cleanup; no successful build or runtime validation is claimed by this documentation update.
