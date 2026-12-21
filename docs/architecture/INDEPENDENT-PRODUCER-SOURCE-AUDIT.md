# Independent Producer — Source and Build Isolation Audit

Status: initial source/build audit complete against the tracked `main` snapshot. No `EFI-Alt/` source, project, build script, or runtime behavior has been added. No existing producer or kernel source was modified.

Audit basis:
- Repository: `amalangelo9137/WinOS-Base`
- Branch: `main`
- Audited commit: `fea0ac39d21810f9bb41e9d6d9ddf4a2f09c88ae`
- Design authorization: Claude APPROVE for the same design commit.
- Protocol: v3 remains active; v4 remains validation-only.

## 1. Tracked binary baselines

The following are SHA-256 values calculated from the exact binary bytes returned by GitHub for the tracked files on `main`. The SHA-256 implementation was checked against the standard SHA-256 test vector for `abc`.

| Artifact | Repository path | Bytes | SHA-256 | Git blob SHA |
|---|---|---:|---|---|
| Current EFI producer | `Build/VirtualDrive/EFI/BOOT/BOOTX64.EFI` | 74,720 | `33dd7104b1d2da32f76c5e45eb169cb283eb24121eebebf4f3ee09564f15dc0a` | `9bc45be2c9fd6ed020e9f67196f54d48304dd7c5` |
| Kernel PE image | `Build/VirtualDrive/KERNEL` | 135,680 | `af27d0065ea27d2c9c61d6e5e791eda180a9ade5750e6d0428c95e740862a5c1` | `c6a17811011f45bb0f919e8f9da21fe7c25701c7` |

PE header inspection of those same bytes:

| Field | EFI artifact | Kernel artifact |
|---|---:|---:|
| Machine | AMD64 (`0x8664`) | AMD64 (`0x8664`) |
| Optional-header magic | PE32+ (`0x20B`) | PE32+ (`0x20B`) |
| Sections | 6 | 6 |
| Entry RVA | `0x2F0` | `0x1ADE0` |
| ImageBase | `0` | `0x140000000` |
| SizeOfImage | 74,720 | 241,664 |

These are **repository baselines**, not a claim that the owner's current local working directory has byte-identical files. Before the first local alternate build, the owner must verify the local default EFI artifact and kernel PE hashes and preserve the pre-build values. The alternate build must leave the default EFI artifact hash unchanged. Both producer comparisons must use the same kernel PE hash.

## 2. Existing EFI project dependency and output audit

Inspected:
- `EFI/WinOS-EFI.vcxproj`
- `WinOS.default.props`
- `WinOS.props`
- `WinOS.DebugFlags.props`
- `EFI/Debug.h`

Observed project composition:
- The EFI project compiles `EFI/main.c` and includes `EFI/Debug.h`, `EFI/X64Paging.h`, and `Boot/WinOSBootProtocol.h`.
- It imports `WinOS.default.props`, then `WinOS.props`, then `WinOS.DebugFlags.props` for Debug.
- Its local linker additions include `UefiApplicationEntryPoint.lib`, `UefiLib.lib`, and `BaseLib.lib`; inherited EFI settings contribute the existing EDK-II library set.
- The project selects the EFI Application subsystem and uses the `EfiMain` entry point through the shared EFI property configuration.
- Its post-build command copies `$(OutDir)WinOS-EFI.efi` directly to `Build/VirtualDrive/EFI/BOOT/BOOTX64.EFI`.

Critical isolation consequence:
- `WinOS.props` sets shared `OutDir` and `IntDir` under `$(SolutionDir)$(Platform)\\$(Configuration)`, sets the EFI target extension, injects the forced include `..\\EDK-II\\BaseLib\\vshacks.h`, and adds the broad existing EFI library list.
- The existing EFI project's post-build command overwrites the default boot path.
- Therefore the alternate project **must not import `WinOS.props`**, must not reuse the existing EFI project, and must not use the existing post-build command. It requires explicit alternate `OutDir`, `IntDir`, target/package paths, and a separate build command.

EDK-II path configuration in `WinOS.default.props`:
- Header source path is based on `$(SolutionDir)..\\edk2` (MdePkg, X64, ShellPkg, CryptoPkg include roots).
- Prebuilt library path is based on `$(SolutionDir)..\\EDK-II\\$(Platform)\\Release`.
- The forced include `vshacks.h` is introduced by `WinOS.props`, not by `WinOS.default.props`. A minimal test project can avoid that forced include by not importing `WinOS.props`, but it still depends on correctly configured EDK-II headers and libraries.
- Existing project status records a local missing-`vshacks.h` dependency-path issue for the existing EFI build. This audit does not claim that the owner's local EDK-II installation is repaired or that any project has been built here.

`EFI/Debug.h` routes its debug output through `gST->ConOut->OutputString`. Any such output is firmware console activity and must be excluded from the post-first-`ExitBootServices` retry window. The alternate producer must use quiet-window-safe state recording and must not call this helper after its attempt latch is set.

## 3. Kernel project and entry contract audit

Inspected:
- `Kernel/WinOS-Kernel.vcxproj`
- `Kernel/main.cpp`
- `Kernel/Architecture/x86_64/Stack.asm`
- `Boot/WinOSBootProtocol.h`

Observed:
- The kernel project does not import `WinOS.props` and does not inherit the EFI forced include or EFI library dependencies.
- It builds a PE `.bin` target with `KernelMain` as the PE entry point, `/DYNAMICBASE`, and `/FIXED:NO`.
- The project uses the SDK include root and MASM for the x86-64 assembly files.
- `KernelMain` forwards the four private entry arguments to `KernelStartV2` without dereferencing the boot-info pointer.
- The four arguments remain RCX = v3 boot-info pointer, RDX = producer root physical address, R8 = dedicated kernel-stack exclusive top, R9 = recursive index.
- The kernel assembly later switches one-way to the dedicated kernel stack and does not return to the producer stack.
- v3 ABI sizes/offsets are guarded in `Boot/WinOSBootProtocol.h`; no v3 layout change is authorized.

## 4. Kernel dependency headers and source checks

Inspected the implementation dependencies listed in the design:
- `Kernel/Architecture/x86_64/VirtualMemoryManager.h`: page size is 4096; exposes page mapping, translation, page-flag/effective-flag queries, initialization, address-space build/validate/activate, and root/recursive-index queries. The producer must not treat these kernel methods as linkable EFI APIs.
- `Kernel/Architecture/x86_64/PhysicalAddressPolicy.h`: `GetPhysicalAddressLimit` uses CPUID extended leaf `0x80000008`, requires 36–52 physical-address bits, and returns the exclusive limit.
- `Kernel/Memory/PhysicalMemoryManager.h`: PMM consumes the v3 region array and producer-supplied bitmap backing; its allocation API does not imply that non-USABLE EFI regions may be reclaimed.
- `Kernel/Memory/BootstrapMemoryLayout.h`: validates arena/bitmap/pool structure and overlap; mapping identity and permissions remain caller responsibilities.
- `Kernel/Graphics/Graphics.h`: exposes the framebuffer descriptor initialization interface; producer mapping policy is independently constrained by the early-boot verifier.
- `Boot/WinOSBootProtocol.h`: v3 structures, enums, sizes, and reserved-field requirements remain authoritative.

Direct `Kernel/Boot/KernelEntryV2.cpp` source checks on this snapshot:
- `ValidateTransitionScalars` checks CR0.PG and CR0.WP, rejects CR4.LA57/PCIDE/PKE/CET/PKS, and requires EFER.LMA and EFER.NXE.
- `AreBootHandoffRangesDisjoint` rounds every logical range outward to inclusive 4 KiB page boundaries and rejects any pair sharing a backing page.
- The pre-VMM framebuffer verifier requires the cache-disable bit as well as the expected writable/supervisor/NX policy.
- The producer must match those effective kernel checks; a logical byte-range audit alone is insufficient.

## 5. Existing producer independence reference points

The current implementation files were inspected only to identify prohibited reuse and compare the design's independence boundary:
- `EFI/main.c`
- `EFI/X64Paging.h`

Current producer-specific choices include recursive index 510 and a fixed initial table-page count of 128 in `EFI/X64Paging.h`. The alternate implementation must independently derive its recursive-index policy and table capacity as approved in the design; it must not copy those constants or the existing producer's helper algorithms.

This source audit is a dependency and baseline inventory, not permission to reuse the current producer's PE loader, descriptor translator, mapping builder, allocation tracking, or handoff helpers.

## 6. Audit result and next gate

Source/build audit: **COMPLETE for the tracked repository snapshot**.

Not yet demonstrated:
- Local artifact hashes on the owner's machine.
- Local EDK-II header/library availability and exact MSVC/EDK-II toolchain versions.
- Integrated producer compiler stack-usage and complete preflight call-path bounds.
- Any alternate producer code, build, or runtime behavior.

The isolated trampoline harness has now been built and executed under QEMU/OVMF. The owner supplied output showing successful `AllocatePages`, the expected `EFI_BUFFER_TOO_SMALL` sizing response, successful final `GetMemoryMap`, all four sentinel masks at `0xFF`, and the harness's PASS lines for call-site alignment/shadow space, nonvolatile preservation, and the 256 KiB owned stack. The app was temporarily launched as the default `BOOTX64.EFI` test application rather than through the UEFI Shell path; it was restored afterward. This validates the tested firmware-call stack/ABI path, while the exact shell-launch procedure remains a launch-method deviation rather than a producer implementation.

Next task, per §6 step 3: implement the alternate producer's owned transition-stack allocation and one-way stack-switch path, keeping it separate from the existing EFI producer. Integrated stack-usage/call-path analysis remains required before implementation review.

No current EFI producer, kernel, v3 ABI, PMM policy, or v4 activation changes are part of this audit.

## 7. Current implementation follow-up — 2026-12-21

The earlier statement that integrated stack sizing was not demonstrated is superseded by task 11F-3I-2 in `CURRENT-TASK.md`: owner-reported Debug/Release linked disassembly review found approximately 10 KiB / 9.3 KiB deepest known internal paths, and an integrated runtime watermark fails closed above 128 KiB on the 256 KiB usable stack. Treat this as owner-reported integrated evidence, not a universal bound on every firmware implementation.

The current implementation still has separate design-review gaps: the bootstrap pool's extra 64 pages are a fixed constant without a committed derivation from kernel VMM growth requirements; the two §7.3 capacity worksheets are not present in this audit; and the isolated trampoline test was launched as a temporary default boot application rather than via UEFI Shell. The final second-architect review must explicitly address these items. The full Release runtime, six-pixel visual readback, live forced map-buffer growth, live stale-key EBS retry, explicit relocation trace, and toolchain/version/hash evidence also remain required as listed in the current task.
