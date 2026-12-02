# WinOS-Base Development Context

Last updated: 2026-12-02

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
- Boot protocol v2 is approved and committed. It includes generic WinOS memory regions, a supplied bootstrap-memory arena (including bitmap and page-table-pool ranges), and an architecture-data pointer. The x86-64 architecture state describes the active page-table root, recursive mapping index, and live stack range.
- The boot producer must map the complete bootstrap arena read/write and keep the memory map, boot info, architecture data, kernel image, and active stack accessible at handoff. The framebuffer is usable only when its mapped and writable flags are both set.
- EFI now reserves the protocol-v2 bootstrap arena before the final memory-map query. Its bitmap size is derived from the highest physical address in the current EFI map; the arena contains page-aligned bitmap storage and a 128-page page-table pool. The arena is recorded in `WINOS_BOOT_INFO`, but initial page tables, architecture state, and the CR3 handoff are not yet implemented or active.
- The x86-64 producer must establish a recursive page-table mapping and make the root page accessible through its reported virtual address. The kernel must not assume arbitrary physical RAM is identity-mapped.
- The kernel must consume only WinOS protocol structures and must not include or parse EFI/UEFI types. The EFI adapter translates firmware data into this ABI.
- A protocol-based PMM implementation exists under `Kernel/Memory/PhysicalMemoryManager.h/.cpp`. It can initialize directly from `WINOS_BOOT_INFO`, validates the boot-info header, region-array stride and ranges, and uses the producer-supplied bitmap in the bootstrap arena. It consumes only WinOS memory-region classifications; the legacy `Kernel/CrucialInternals/PMM.h` remains active until the kernel entry and boot handoff are migrated. The new PMM is compiled into the project but is not yet wired into `Kernel/main.cpp`.
- An initial x86-64 VMM backend now exists under `Kernel/Architecture/x86_64/VirtualMemoryManager.h/.cpp`. It validates the v2 architecture state, accesses existing page-table levels through the recursive mapping, allocates new table pages from the supplied bootstrap page-table pool, and exposes 4 KiB map/unmap/translate operations. It is not yet connected to kernel entry or runtime-tested. The producer must place the active root page in the pool and keep all other live page-table pages outside the pool; remaining pool pages are reserved for kernel-created tables.
- `Kernel/Boot/KernelEntryV2.cpp` adds a separate `KernelMainV2(const WINOS_BOOT_INFO*)` entry path. It initializes the protocol PMM and x86-64 VMM, validates the mapped/writable framebuffer descriptor, and writes one initial pixel. It also contains the kernel-resident `KernelStartV2(boot_info, root_physical)` trampoline, which disables interrupts, loads the producer's CR3, and calls `KernelMainV2`. The trampoline is compiled but is not yet the linker entry point; the legacy `KernelMain(BOOT_CONFIG*)` remains active until EFI constructs and passes the complete v2 handoff. No build or boot test has been run for this path.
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

## Kernel and boot status

- WinOS-EFI loads the kernel and prepares a `BOOT_CONFIG` containing GOP/framebuffer and memory-map information.
- WinOS-Kernel currently initializes early memory-management and graphics code and draws the WinOS logo.
- The kernel is still an early foundation, not a complete operating system.
- QEMU with OVMF is the intended safe boot-test environment. A successful Visual Studio build does not prove the image boots.
- Before expanding APIs, establish a reproducible baseline boot and inspect the actual current PMM/VMM and graphics implementation.

Known legacy implementation areas include:
- `Kernel/CrucialInternals/PMM.h` — legacy EFI-map PMM, pending replacement
- `Kernel/Memory/PhysicalMemoryManager.h` and `.cpp` — new WinOS-protocol PMM, not yet connected to kernel entry
- `Kernel/CrucialInternals/VMM.h` — legacy x86-64 VMM, pending architecture-boundary refactor
- `Kernel/Architecture/x86_64/VirtualMemoryManager.h` and `.cpp` — new recursive-map x86-64 backend, not yet connected to kernel entry
- `Boot/WinOSBootProtocol.h` — approved v2 handoff ABI
- `Kernel/Graphics/Graphics.h`
- `Kernel/Graphics/Graphics.cpp`
- `Kernel/main.cpp`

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

1. Complete the protocol-v2 EFI producer, bootstrap arena, and initial x86-64 page tables.
2. Refactor PMM/VMM so the kernel consumes only WinOS-defined boot data and never EFI descriptors.
3. Switch kernel entry to `WINOS_BOOT_INFO*` and remove the legacy `BOOT_CONFIG` handoff.
4. Verify EFI build, kernel build, and QEMU/OVMF boot and first framebuffer output.
5. Expand the SDK only as real kernel interfaces become available.
6. Continue WinOS-Editor development without conflating it with WinOS-Studio.

