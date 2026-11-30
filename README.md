
<p align="center">
  <strong>WinOS-Base</strong>
  <br>
  An independent foundation for a new computing ecosystem.
</p>

---

**WinOS-Base** is an open-source foundation project focused on developing the core technologies behind the future WINDROID ecosystem.

It brings together a UEFI bootloader, a freestanding kernel, and a dedicated development environment into one interconnected development platform.

The objective isn't simply to create another operating system. It's to establish a foundation upon which an entirely new software and hardware ecosystem can eventually be built.

WinOS-Base is designed around modularity, independence, and long-term extensibility.

## The Architecture

WinOS-Base consists of three primary subprojects.

### 1. WinOS-EFI

**The boot infrastructure for UEFI based systems**

WinOS-EFI is the UEFI-based bootloader responsible for preparing the environment and transferring control to WinOS-Kernel. More bootloaders may be eventually added.

Its responsibilities include:

- UEFI initialization and boot services interaction.
- Graphics Output Protocol (GOP) information retrieval.
- Boot configuration preparation.
- System information transfer to the kernel.
- Kernel handoff infrastructure.

WinOS-EFI acts as the bridge between the machine's firmware and the WinOS kernel.

### 2. WinOS-Kernel

**The core system layer.**

WinOS-Kernel is the freestanding C++ kernel at the heart of WinOS-Base.

It is responsible for establishing the low-level functionality that higher-level software will eventually depend on.

Its development focuses on:

- Memory management.
- Graphics infrastructure.
- Hardware interaction.
- Interrupt and exception handling.
- Input infrastructure.
- Core system interfaces.

The kernel is intended to provide foundational APIs that can be consumed by higher-level components.

### 3. WinOS-Editor

**The development environment.**

WinOS-Editor is a dedicated C#-based development environment for authoring and working with WinOS frameworks.

It is designed to provide the tooling necessary for developing software within the future WinOS development ecosystem.

Current capabilities include:

- C++ source editing.
- Syntax highlighting.
- Automatic indentation and bracket pairing.
- Code completion through clangd.
- Live diagnostics.
- Warnings and errors navigation.
- Project and source-file management.

WinOS-Editor is not the application-building Studio. Its role is to provide the development environment and framework-authoring tools.

---

## How the Components Work Together

The three components have distinct responsibilities, but they are designed to operate as parts of one foundation.

```text
             UEFI FIRMWARE
                   v
              WinOS-EFI
                   |
             BOOT_CONFIG
                   v
             WinOS-Kernel
                   |
          Foundational APIs
                   v
             WinOS-Editor
          Framework Development
```

The boot process begins with WinOS-EFI, which prepares the boot configuration and hands control to WinOS-Kernel.

WinOS-Kernel provides the underlying system functionality, while WinOS-Editor provides the environment for developing higher-level WinOS frameworks.

## Languages used

| Component | Languages |
|---|---|
| WinOS-EFI | C (ionescu007/VisualUefi) |
| WinOS-Kernel | C++, Assembly |
| WinOS-Editor | C#, WPF |

## Project Structure

```text
WinOS-Base/
│
├── EFI/
│   └── UEFI bootloader source
│
├── Kernel/
│   └── Kernel source
│
├── Editor/
│   └── WinOS Framework Studio
│
├── Build/
│   └── Builds and virtual-machine resources
│
└── WinOS.sln
```

*The exact internal directory structure may evolve as development progresses.*

## Development Status

<details>
<summary><strong>WinOS-EFI</strong></summary>

UEFI bootloader foundation established, development focused on refining the bootconfig, system handoff, and firmware interaction.
</details>

<details>
<summary><strong>WinOS-Kernel</strong></summary>

Kernel foundation under active development, Foundational APIs and core subsystems are the next major development milestones.
</details>

<details>
<summary><strong>WinOS-Editor</strong></summary>

Operational foundation with source editing, project navigation, code completion, and live diagnostics. Further development will expand its framework-authoring capabilities.
</details>

## Roadmap

The development of WinOS-Base follows a foundation-first approach.

**Phase 1 — Foundation**

- Establish the UEFI bootloader.
- Establish the freestanding kernel.
- Develop the framework-authoring environment.

**Phase 2 — Core APIs**

- Develop memory-management APIs.
- Expand graphics functionality.
- Implement interrupt and input infrastructure.
- Establish foundational kernel interfaces.

**Phase 3 — Development Infrastructure**

- Improve the editor's framework-authoring capabilities.
- Develop the required SDK interfaces.
- Establish the framework build pipeline.

**Phase 4 — Stabilization**

- Improve boot reliability.
- Validate core subsystems.
- Establish repeatable testing procedures.
- Prepare the foundation for the next stage of development.

The roadmap is evolutionary; priorities may change as the architecture matures.

## Relationship with WinOS

WinOS-Base and WinOS are separate projects.

WinOS-Base provides the foundational technologies, while the future full WinOS platform will build upon this foundation and introduce additional proprietary components.

The planned relationship is:

```text
              WinOS
                |
       +--------+--------+
       |                 |
   WinOS-Base       WinOS-Studio
       |
   +---+---+
   |   |   |
  EFI Kernel Editor
```

WinOS-Studio is intentionally not part of WinOS-Base.

This separation allows the foundational project to remain independent while the broader WinOS platform develops its own higher-level technologies.

## Getting Started

### Requirements

Development currently targets a Windows-based development environment.

You will need:

- Visual Studio with C++ and .NET development workloads
- VisualUefi by ionescu007
- LLVM
- QEMU 

### Building WinOS-Base

1. Clone ionescu007/VisualUefi and build the EDKII environment. Steps for that are listed in the repo.
2. Clone this repository under the VisualUefi clone
3. Open `WinOS.sln` in Visual Studio after installing required workloads
4. Build Solution

The EFI and kernel components have different build requirements. Make sure their respective toolchains are configured before building.

### Testing

WinOS-Base is intended to be tested in a virtualized UEFI environment.

QEMU with OVMF provides a way to test the bootloader and kernel without modifying the host machine's boot configuration.

Detailed build and boot instructions will evolve alongside the project.

## Contributing

Contributions, technical discussions, and suggestions are welcome.

Before proposing substantial architectural changes, please consider the separation of responsibilities between WinOS-EFI, WinOS-Kernel, and WinOS-Editor.

The project is still in an early development stage, so interfaces and internal structures may change.

## License

WinOS-Base is distributed under the **MIT License**.

See [LICENSE](LICENSE) for the complete license text.

---

## The WINDROID Project

WinOS-Base is one of the foundational steps toward a much larger vision: **The WINDROID Project**.

The long-term goal is to develop an interconnected ecosystem of software and hardware, built around technologies designed to work together.

WinOS-Base is where that foundation begins.

<p align="center">
  <strong>WinOS-Base</strong>
  <br>
  <em>One foundation. An entire ecosystem ahead.</em>
</p>
