#ifndef WINOS_ALT_MAP_BUFFER_PREPARATION_H
#define WINOS_ALT_MAP_BUFFER_PREPARATION_H

#include <Uefi.h>

/*
 * Pure capacity plan for a stable GetMemoryMap buffer. The caller must
 * complete all ordinary allocations before measuring the map and preparing
 * this buffer. Descriptor headroom accounts for bounded map growth.
 */
typedef struct {
    UINTN RequiredBytes;
    UINTN DescriptorSize;
    UINTN RequiredDescriptors;
    UINTN HeadroomDescriptors;
    UINTN CapacityBytes;
    UINTN AllocationPages;
} WINOS_ALT_MAP_BUFFER_PLAN;

/*
 * Ownership record for a caller-allocated, page-backed memory-map buffer.
 * This module does not allocate or free firmware memory.
 */
typedef struct {
    EFI_PHYSICAL_ADDRESS PhysicalBase;
    UINTN AllocationPages;
    UINTN CapacityBytes;
    UINTN DescriptorSize;
    BOOLEAN ExitBootServicesAttempted;
    BOOLEAN Owned;
} WINOS_ALT_MAP_BUFFER;

EFI_STATUS EFIAPI WinOSAltCalculateMapBufferPlan(
    UINTN RequiredBytes,
    UINTN DescriptorSize,
    UINTN HeadroomDescriptors,
    WINOS_ALT_MAP_BUFFER_PLAN* Plan);

/* Initialize an empty ownership record before first adoption. */
VOID EFIAPI WinOSAltMapBufferInitialize(
    WINOS_ALT_MAP_BUFFER* Buffer);

/* Adopt a successful pre-EBS allocation into an empty ownership record. */
EFI_STATUS EFIAPI WinOSAltAdoptMapBuffer(
    EFI_PHYSICAL_ADDRESS PhysicalBase,
    UINTN AllocationPages,
    const WINOS_ALT_MAP_BUFFER_PLAN* Plan,
    WINOS_ALT_MAP_BUFFER* Buffer);

/* A replacement/growth allocation is permitted only before the EBS latch. */
BOOLEAN EFIAPI WinOSAltMapBufferCanReplace(
    const WINOS_ALT_MAP_BUFFER* Buffer);

/*
 * Validate a GetMemoryMap result against the fixed buffer. Descriptor stride
 * must remain identical to the prepared stride; insufficient capacity fails
 * closed and never authorizes replacement after the latch.
 */
EFI_STATUS EFIAPI WinOSAltValidateMapBufferResult(
    const WINOS_ALT_MAP_BUFFER* Buffer,
    UINTN ReturnedBytes,
    UINTN DescriptorSize);

/* Monotonic freeze immediately before the first ExitBootServices attempt. */
BOOLEAN EFIAPI WinOSAltMapBufferMarkExitAttempted(
    WINOS_ALT_MAP_BUFFER* Buffer);

/* Release is a policy check only; caller invokes FreePages before the latch. */
BOOLEAN EFIAPI WinOSAltMapBufferCanRelease(
    const WINOS_ALT_MAP_BUFFER* Buffer);

/* Clear ownership only after the caller confirms FreePages succeeded. */
BOOLEAN EFIAPI WinOSAltMapBufferRecordReleased(
    WINOS_ALT_MAP_BUFFER* Buffer);

#endif
