# Second-Architect Assignment — C-01 Trusted Entry Transition

**Status:** review requested; no implementation authorized by this assignment.
**Target:** current `main` HEAD.
**Reviewers:** independent second architect (Claude), with project owner retaining architecture decisions.
**Purpose:** resolve the confirmed C-01 early boot-metadata dereference gap without expanding Phase 1 scope.

## Project-direction guardrails

WinOS-Base Phase 1 is about stabilizing the EFI-to-kernel handoff and establishing a kernel that takes ownership of its execution environment. The bootloader prepares the environment; the kernel becomes the authority.

This assignment is directly in scope because the current kernel reads boot metadata before independently establishing that the relevant mappings are valid. Do not turn this into a general v4 activation project.

Hard constraints:
- Keep Boot Protocol v3 as the only active handoff.
- Keep v4 declarations, validation, and resource inventory validation-only.
- Do not enable v4 dispatch, PMM integration, bootloader-resource reclamation, or automatic release.
- Do not force separately allocated metadata buffers inside BootstrapMemory; inspect the actual EFI producer contract.
- No unrelated refactors, new subsystems, driver work, or editor work.
- Reviewer must not edit source files. Return findings and a recommendation only.

## Confirmed issue

The current entry path receives the boot-info pointer, checks/dereferences its magic, and later dereferences ArchitectureDataAddress to obtain the page-table root and kernel stack before proving those pointers against the active hierarchy. This is the C-01 trust gap.

EFI already has producer-side values for:
- boot-info virtual pointer;
- page-table root physical address;
- dedicated kernel stack top;
- recursive mapping index (currently 510).

The candidate design extends the private EFI-to-kernel entry call to pass these as the first four Microsoft x64 integer/pointer arguments (RCX, RDX, R8, R9), without changing the v3 in-memory structure. The kernel entry shim would avoid dereferencing boot metadata, activate the producer root/stack, then run a small pre-VMM verifier before consuming boot metadata.

This is a candidate, not an approved implementation.

## Required review questions

1. **Calling convention and image entry:** Verify the actual EFI function-pointer declaration, PE entry symbol, compiler target/options, and assembly transition. Is the proposed four-argument call valid end-to-end, including stack alignment, shadow space, and any fifth/later arguments? Identify any compiler/linker assumptions that need proof.
2. **Transition safety:** Is it safe to load the producer CR3 and switch stacks before metadata verification? What exact scalar preconditions can be checked without dereferencing metadata? Is the supplied kernel stack sufficiently trusted/mapped for the first instructions and verifier execution?
3. **Non-circular verification:** After activating CR3, can a minimal recursive walker safely verify the boot-info pointer itself and every nested buffer before dereference? Explain how it proves physical backing, permissions, page-table-page access, recursive-slot correctness, and range coverage without using initialized VMM/PMM.
4. **Producer contract:** Verify the actual EFI mapping behavior for boot info, architecture state, memory map, resource array, framebuffer, page-table pool, and kernel stack. Distinguish producer-side checks from independent kernel-side proof. Do not assume all allocations belong to BootstrapMemory.
5. **Compatibility:** Can the private entry-call ABI change while keeping the v3 in-memory ABI and active v3 semantics intact? Identify any other bootloader or test entry points affected.
6. **Failure behavior:** Specify fail-closed behavior for invalid root, stack, recursive index, unsupported paging mode, unmapped metadata, wrong backing, or permission mismatch. Avoid unsafe diagnostics that themselves dereference unverified data.
7. **Phase 1 alignment:** Is this the smallest direct fix for C-01 and the handoff-stability milestone? Identify scope creep, unnecessary work, or a simpler alternative. State what should explicitly remain deferred.

## Expected response

Return:
- Verdict: APPROVE / APPROVE WITH CONDITIONS / REJECT.
- A short verified call-chain and ABI trace with file/symbol references.
- Blocking issues and concrete required changes, if any.
- A recommended minimal implementation sequence and focused tests.
- A clear scope statement confirming whether this remains Phase 1 handoff work.
- Explicitly state which assumptions could not be verified from source.

Do not implement changes. Do not recommend enabling v4 dispatch or reclamation as part of this fix.
