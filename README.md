# WinOS-Base

### The foundation of the WINDROID ecosystem.

**WinOS-Base 1.0.0a — Hydrogen**

WinOS-Base is an open-source foundation project developing the core operating system foundation intended to support the future WINDROID ecosystem.

The repository brings together UEFI boot infrastructure, a freestanding kernel, public SDK headers, and a dedicated framework-authoring environment. These components have separate responsibilities and are developed together as the foundation for the broader WinOS platform.

> **Build the foundation. Create the ecosystem.**

---

## Architecture

WinOS-Base currently contains four subprojects.

### 1. WinOS-EFI

**UEFI boot infrastructure**

WinOS-EFI is the UEFI application responsible for preparing the boot environment and transferring control to WinOS-Kernel.

Current implementation includes:

- UEFI application entry point and firmware interaction.
- Graphics Output Protocol (GOP) information retrieval.
- WinOS Boot Protocol v3 handoff preparation.
- File-loading infrastructure.
- Kernel handoff work.

The bootloader is the bridge between system firmware and the kernel.

### 2. WinOS-Kernel

**The core system layer**

WinOS-Kernel is a freestanding C++ kernel with supporting assembly.

Its implementation and development areas include:

- Physical and virtual memory management.
- Graphics and framebuffer infrastructure.
- CPU descriptor tables and interrupt handling.
- Hardware and input infrastructure.
- Foundational low-level system functionality.

These subsystems are at different stages of development. The kernel's public and internal interfaces will evolve as the foundation is implemented and validated.

### 3. WinOS-SDK

**Public interface headers**

WinOS-SDK is a separate project in the solution. Its current contents include public WinOS headers, including the graphics framebuffer definitions under `SDK/Include/WinOS/Graphics/`.

The SDK is currently a header-only Visual C++ utility project, not a standalone executable or a complete binary SDK. Its interface surface will expand as the kernel APIs mature.

### 4. WinOS-Editor

**The framework-authoring environment**

WinOS-Editor is a C# and WPF development environment for authoring and working with WinOS frameworks.

Current editor capabilities include:

- C++ source editing.
- Syntax highlighting.
- Automatic indentation and bracket pairing.
- Code completion through clangd.
- Live diagnostics.
- A warnings and errors panel with source navigation.
- Project and source-file management.

WinOS-Editor is the framework-authoring environment. It is not WinOS-Studio, the separate proprietary application-building product planned for the full WinOS platform.

---

## How the components relate

The boot path and development workflow are separate relationships:

```text

BOOT PATH

UEFI Firmware
     |
     v
 WinOS-EFI (one boot-protocol producer)
     |
     | WinOS Boot Protocol v3
     v
 WinOS-Kernel
     |
     v
 Kernel subsystems and APIs


DEVELOPMENT WORKFLOW

 WinOS-Kernel APIs
        |
        v
    WinOS-SDK
        |
        v
   WinOS-Editor
        |
        v
 Framework authoring

```

The diagram describes the intended relationship between the components; it does not imply that every API or workflow is complete in this alpha.

## Technology

| Project | Primary technologies |
|---|---|
| WinOS-EFI | C, UEFI, VisualUefi / EDK II environment |
| WinOS-Kernel | C++, x86-64 assembly |
| WinOS-SDK | C++ public headers |
| WinOS-Editor | C#, WPF, AvalonEdit, clangd |

LLVM/clangd is used for C++ language analysis. The editor's current framework build path emits an ELF64 shared-object intermediate; `.wdll` packaging and runtime loading are not implemented yet. Visual Studio is the primary solution and project environment.

## Repository layout

```text

WinOS-Base/
|
|-- Boot/
|   |-- WinOSBootProtocol.h
|
|-- EFI/
|   |-- WinOS-EFI.vcxproj
|   |-- main.c
|   |-- Debug.h
|
|-- Kernel/
|   |-- WinOS-Kernel.vcxproj
|   |-- main.cpp
|   |-- Architecture/
|   |   |-- x86_64/
|   |-- CrucialInternals/
|   |-- Graphics/
|   |-- AJXS/
|   |-- HIDs/
|   |-- Drivers/
|
|-- SDK/
|   |-- WinOS-SDK.vcxproj
|   |-- Include/
|       |-- WinOS/
|
|-- Editor/
|   |-- WinOS-Editor.csproj
|   |-- Analysis/
|   |-- Templates/
|   |-- toolchains/
|
|-- Build/
|   |-- VirtualDrive/
|
|-- WinOS.sln

```

The SDK project is header-only at this stage. Visual Studio user settings, IDE caches, and compiler intermediate/output directories are intentionally excluded from version control. This is a high-level view, not an exhaustive file listing.

## Development status

**WinOS-Base 1.0.0a — Hydrogen is an early alpha.**

| Project | Current status |
|---|---|
| WinOS-EFI | Bootloader foundation implemented; boot flow continues to evolve |
| WinOS-Kernel | Freestanding kernel foundation under active development |
| WinOS-SDK | Initial public-header scaffold |
| WinOS-Editor | Operational editing and language-tooling foundation |

Subsystem presence does not mean production readiness. Interfaces, implementation details, and build procedures may change between releases.

## Roadmap

The project follows a foundation-first development approach.

### Core foundation
- Refine the UEFI-to-kernel handoff.
- Stabilize the kernel entry and initialization path.
- Establish reliable virtual-machine boot testing.

### Kernel APIs
- Develop and validate memory-management functionality.
- Expand graphics functionality.
- Advance interrupt, exception, and input infrastructure.
- Establish stable foundational interfaces.

### SDK and editor
- Keep SDK declarations aligned with implemented kernel interfaces.
- Expand framework-authoring capabilities in WinOS-Editor.
- Develop the required framework build workflow.

### Stabilization
- Validate core subsystems.
- Improve boot reliability and diagnostics.
- Document supported configurations and known limitations.

The roadmap is evolutionary. Priorities may change as the architecture matures.

## Relationship with WinOS

**WinOS-Base and WinOS are distinct projects.**

WinOS-Base is the foundational layer. The future full WinOS product is planned to build upon WinOS-Base and add WinOS-Studio, a separate proprietary application-building component.

```text
              WinOS
                |
       +--------+--------+
       |                 |
   WinOS-Base       WinOS-Studio
       |
   +---+---+---+---+
   |   |   |   |
  EFI Kernel SDK Editor
```

WinOS-Studio is intentionally not included in WinOS-Base.

## Getting started

### Development requirements

The current development setup targets Windows and uses:

- Visual Studio with the C++ and .NET desktop development components required by the solution.
- The [VisualUefi](https://github.com/ionescu007/VisualUefi) environment for UEFI development.
- LLVM / clangd for C++ language analysis and the editor's current ELF64 framework-build intermediate.
- QEMU and OVMF for virtual-machine testing.

Exact workload and toolchain requirements may vary with the selected project and configuration.

### Building

1. Clone and configure the [VisualUefi](https://github.com/ionescu007/VisualUefi) environment according to its documentation.
2. Clone WinOS-Base into the location expected by the repository's VisualUefi build configuration.
3. Open `WinOS.sln` in Visual Studio.
4. Select the appropriate configuration and platform.
5. Build the required projects.

The EFI, kernel, SDK, and editor projects have different build requirements. A successful solution build should not be treated as proof that the resulting OS boots correctly.

### Testing

The intended OS test environment is a virtualized UEFI machine using QEMU and OVMF. This allows boot experiments without changing the host machine's boot configuration.

#### Currently validated boot configuration

For a fresh bootable kernel image, select **Release | x64** in Visual Studio. The EFI and kernel projects both have Release | x64 configurations, and their post-build steps copy the EFI application and kernel image into the tracked `Build/VirtualDrive` fixture.

Do not use a Debug solution configuration as evidence of a fresh boot. The current solution maps Debug configurations differently across projects, and the kernel Debug configuration does not perform the Release kernel-image copy step. A QEMU boot after a Debug build could therefore load an older kernel image left in the virtual drive.

The repository's current Visual Studio debugger launch configuration uses QEMU with OVMF and writes kernel debug-port output to `Build/VirtualDrive/kernel-debug.log`. It does not require a separate serial-console argument.

A successful build is not proof of a successful boot. Confirm the debug log and visible QEMU result when validating a change.

The deliberate CR0.WP and NX page-fault tests are enabled automatically in the Debug|x64 configuration through the shared WinOS Debug Flags. **Debug builds containing these tests are for QEMU/OVMF only; never boot them on physical hardware.** Release builds do not define `WINOS_ENABLE_CPU_FAULT_TESTS`, so the tests remain skipped.

## Contributing

Contributions, technical discussions, and suggestions are welcome.

Please preserve the separation of responsibilities between WinOS-EFI, WinOS-Kernel, WinOS-SDK, and WinOS-Editor when proposing changes. Keep public SDK declarations aligned with actual kernel implementations, and avoid documenting planned functionality as already implemented.

The project is in an early development stage, so interfaces and internal structures may change.

## License

WinOS-Base is distributed under the **MIT License**.

See [LICENSE](LICENSE) for the complete license text.

---

## The WINDROID Project

WinOS-Base is one of the foundational steps toward a larger vision: **The WINDROID Project**.

The long-term goal is to develop an interconnected ecosystem of software and hardware built around technologies designed to work together.

WinOS-Base is where that foundation begins.

<p align="center">
  <strong>WinOS-Base</strong>
  <br>
  <em>One foundation. An entire ecosystem ahead.</em>
</p>
