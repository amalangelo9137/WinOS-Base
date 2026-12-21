# Hydrogen Phase 1 — Evidence Index

**Status:** QEMU/OVMF acceptance CLOSED; architecture review APPROVED. This index is a navigation aid, not a replacement for the underlying reports or raw artifacts.

## Architecture and scope

| Evidence | Location | What it establishes |
|---|---|---|
| Approved independent-producer design | `docs/architecture/INDEPENDENT-BOOT-PRODUCER-DESIGN.md` | Intended producer independence boundary, v3 handoff contract, transition requirements, and acceptance scope. |
| Earlier second-architect review report | `docs/architecture/PHASE1-SECOND-ARCHITECT-REVIEW.md` | Historical review report; its earlier APPROVE WITH CONDITIONS verdict is not the final Phase 1 verdict. The final 2026-12-21 APPROVE / zero-blocker disposition and non-blocking observations are summarized in `docs/agent-coordination/CURRENT-TASK.md`. |
| Review follow-up and source cross-check | `docs/architecture/PHASE1-REVIEW-FOLLOWUP.md` | Historical review reconciliation and source-level clarifications. |
| Independent source audit | `docs/architecture/INDEPENDENT-PRODUCER-SOURCE-AUDIT.md` | Evidence for implementation independence and preserved boundaries. |
| Current closeout tracker | `docs/agent-coordination/CURRENT-TASK.md` | Authoritative gate status, artifact hashes, owner-reported results, limitations, and authorization boundary. |

## Runtime and focused validation

| Evidence | Location | What it establishes / limitation |
|---|---|---|
| Controlled pre-EBS map growth | `docs/architecture/PHASE1-MEMORY-MAP-GROWTH-VALIDATION.md` | Debug/Release owner-reported QEMU validation of the injected `EFI_BUFFER_TOO_SMALL` buffer-growth and fresh-map path. This is controlled injection, not cross-firmware compatibility proof. |
| Live stale-key retry | `docs/architecture/PHASE1-EBS-STALE-KEY-RETRY-VALIDATION.md` | Debug/Release owner-reported QEMU validation that real OVMF rejected the injected invalid key and the fresh-key retry succeeded. This does not claim spontaneous firmware map mutation. |
| Page-table capacity and reserve correction | `docs/architecture/PHASE1-PAGE-TABLE-CAPACITY-WORKSHEETS.md` | Final source-derived bootstrap/external-store formulas, self-mapping convergence, ownership, and fail-closed limits. |
| Earlier reserve investigation | `docs/architecture/PHASE1-CAPACITY-RESERVE-AUDIT.md` | Historical staged reasoning only; its provisional 64-page-retention and pending-validation conclusions are superseded by the final worksheet and closeout tracker. |

## Retained QEMU artifacts

| Artifact | Location | Evidence type |
|---|---|---|
| Debug framebuffer capture | `Build/AltEFI/VisualEvidence/Debug.ppm` | Committed P6 1280×800 framebuffer capture; pixel content was inspected. |
| Release framebuffer capture | `Build/AltEFI/VisualEvidence/Release.ppm` | Committed P6 1280×800 framebuffer capture; pixel content was inspected. |
| QEMU serial/debugcon logs | `Build/AltEFI/QemuRun/` | Retained runtime logs; see closeout gates 1, 3, 4, and 5 in CURRENT-TASK.md for the exact claims and scope. |
| OVMF test firmware | `Build/AltEFI/OVMF-Test.fd`, `Build/AltEFI/QemuRun/OVMF_X64.fd`, `Build/OVMF_X64.fd` | The three tracked images were established byte-identical (Git blob SHA `221d3e5e04c7fcd159843f3cc41d830305c9327e`, 1,966,080 bytes); upstream release/version provenance remains unknown. |

## Evidence interpretation

- Owner-reported build and runtime results are labelled as such in the closeout tracker and validation reports. A committed log or capture is distinguished from a result reported by the owner.
- The growth and stale-key tests use controlled fault injection. Their documented conclusions are limited to the tested branches and OVMF image.
- The retained framebuffer captures provide pixel-content evidence; serial markers alone are not treated as visual proof.
- The numeric nonpreferred-load/negative-relocation trace is from the retained Debug QEMU log. Do not imply an independently retained matching numeric Release trace.
- QEMU/OVMF acceptance does not establish universal firmware compatibility or physical-machine qualification.
- Physical-machine validation has not been performed or authorized. This index does not authorize it.

For current status and the exact closeout gate wording, use `docs/agent-coordination/CURRENT-TASK.md`.
