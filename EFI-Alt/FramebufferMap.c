#include "FramebufferMap.h"
#include <Pi/PiDxeCis.h>

#define WINOS_ALT_FB_PAGE_SIZE 4096ULL

static BOOLEAN WinOSAltFramebufferAdd(
    UINT64 Base, UINT64 Length, UINT64* End)
{
    if (End == NULL || Length == 0 || Base > (~0ULL - Length))
        return FALSE;
    *End = Base + Length;
    return TRUE;
}

static BOOLEAN WinOSAltFramebufferOverlap(
    UINT64 ABase, UINT64 AEnd, UINT64 BBase, UINT64 BEnd)
{
    return ABase < BEnd && BBase < AEnd;
}

EFI_STATUS EFIAPI WinOSAltValidateFramebufferMemoryMapEx(
    const VOID* MemoryMap,
    UINTN MemoryMapSize,
    UINTN DescriptorSize,
    const WINOS_ALT_GOP_SNAPSHOT* Snapshot,
    const WINOS_ALT_PHYSICAL_RANGE* ForbiddenRanges,
    UINTN ForbiddenRangeCount,
    UINT64* UncoveredAddress)
{
    const UINT8* bytes = (const UINT8*)MemoryMap;
    if (UncoveredAddress != NULL)
        *UncoveredAddress = 0;
    UINT64 framebuffer_end;
    UINT64 cursor;
    UINTN descriptor_count;
    UINTN index;

    if (MemoryMap == NULL || Snapshot == NULL ||
        !Snapshot->Valid || Snapshot->PhysicalBase == 0 ||
        Snapshot->Size == 0 || Snapshot->MappingSize == 0 ||
        (Snapshot->PhysicalBase & (WINOS_ALT_FB_PAGE_SIZE - 1ULL)) != 0 ||
        (Snapshot->MappingSize & (WINOS_ALT_FB_PAGE_SIZE - 1ULL)) != 0 ||
        (ForbiddenRangeCount != 0 && ForbiddenRanges == NULL) ||
        DescriptorSize < sizeof(EFI_MEMORY_DESCRIPTOR) ||
        (DescriptorSize % sizeof(UINT64)) != 0 ||
        MemoryMapSize == 0 || MemoryMapSize % DescriptorSize != 0 ||
        !WinOSAltFramebufferAdd(
            Snapshot->PhysicalBase, Snapshot->MappingSize, &framebuffer_end))
        return EFI_INVALID_PARAMETER;

    for (index = 0; index < ForbiddenRangeCount; ++index) {
        UINT64 forbidden_end;
        if ((ForbiddenRanges[index].Base &
                (WINOS_ALT_FB_PAGE_SIZE - 1ULL)) != 0 ||
            (ForbiddenRanges[index].Length &
                (WINOS_ALT_FB_PAGE_SIZE - 1ULL)) != 0 ||
            !WinOSAltFramebufferAdd(
                ForbiddenRanges[index].Base,
                ForbiddenRanges[index].Length, &forbidden_end) ||
            WinOSAltFramebufferOverlap(
                Snapshot->PhysicalBase, framebuffer_end,
                ForbiddenRanges[index].Base, forbidden_end))
            return EFI_COMPROMISED_DATA;
    }

    descriptor_count = MemoryMapSize / DescriptorSize;
    for (index = 0; index < descriptor_count; ++index) {
        const EFI_MEMORY_DESCRIPTOR* descriptor =
            (const EFI_MEMORY_DESCRIPTOR*)(
                bytes + index * DescriptorSize);
        UINT64 descriptor_size;
        UINT64 descriptor_end;

        if (descriptor->NumberOfPages == 0 ||
            descriptor->NumberOfPages >
                (~0ULL / WINOS_ALT_FB_PAGE_SIZE))
            return EFI_COMPROMISED_DATA;
        descriptor_size =
            descriptor->NumberOfPages * WINOS_ALT_FB_PAGE_SIZE;
        if (!WinOSAltFramebufferAdd(
                descriptor->PhysicalStart, descriptor_size,
                &descriptor_end))
            return EFI_COMPROMISED_DATA;
        if (WinOSAltFramebufferOverlap(
                Snapshot->PhysicalBase, framebuffer_end,
                descriptor->PhysicalStart, descriptor_end) &&
            (UINT32)descriptor->Type != (UINT32)EfiMemoryMappedIO)
            return EFI_UNSUPPORTED;
    }

    cursor = Snapshot->PhysicalBase;

    while (cursor < framebuffer_end) {
        UINT64 best_end = cursor;

        for (index = 0; index < descriptor_count; ++index) {
            const EFI_MEMORY_DESCRIPTOR* descriptor =
                (const EFI_MEMORY_DESCRIPTOR*)(
                    bytes + index * DescriptorSize);
            UINT64 descriptor_size;
            UINT64 descriptor_end;

            if (descriptor->NumberOfPages == 0 ||
                descriptor->NumberOfPages >
                    (~0ULL / WINOS_ALT_FB_PAGE_SIZE))
                return EFI_COMPROMISED_DATA;

            descriptor_size =
                descriptor->NumberOfPages * WINOS_ALT_FB_PAGE_SIZE;
            if (!WinOSAltFramebufferAdd(
                    descriptor->PhysicalStart, descriptor_size,
                    &descriptor_end))
                return EFI_COMPROMISED_DATA;

            if (descriptor->PhysicalStart > cursor ||
                descriptor_end <= cursor)
                continue;

            if ((UINT32)descriptor->Type != (UINT32)EfiMemoryMappedIO)
                return EFI_UNSUPPORTED;

            if (descriptor_end > best_end)
                best_end = descriptor_end;
        }

        if (best_end == cursor) {
            if (UncoveredAddress != NULL)
                *UncoveredAddress = cursor;
            return EFI_NOT_FOUND;
        }
        cursor = best_end < framebuffer_end ? best_end : framebuffer_end;
    }

    return EFI_SUCCESS;
}


EFI_STATUS EFIAPI WinOSAltValidateFramebufferMemoryMapWithGcdEx(
    const VOID* MemoryMap,
    UINTN MemoryMapSize,
    UINTN DescriptorSize,
    const WINOS_ALT_GOP_SNAPSHOT* Snapshot,
    const WINOS_ALT_GCD_MMIO_SNAPSHOT* GcdSnapshot,
    const WINOS_ALT_PHYSICAL_RANGE* ForbiddenRanges,
    UINTN ForbiddenRangeCount,
    UINT64* UncoveredAddress)
{
    const UINT8* bytes = (const UINT8*)MemoryMap;
    UINT64 framebuffer_end;
    UINT64 gcd_end;
    UINTN descriptor_count;
    UINTN index;

    if (UncoveredAddress != NULL)
        *UncoveredAddress = 0;

    if (MemoryMap == NULL || Snapshot == NULL || GcdSnapshot == NULL ||
        !Snapshot->Valid || Snapshot->PhysicalBase == 0 ||
        Snapshot->Size == 0 || Snapshot->MappingSize == 0 ||
        (Snapshot->PhysicalBase & (WINOS_ALT_FB_PAGE_SIZE - 1ULL)) != 0 ||
        (Snapshot->MappingSize & (WINOS_ALT_FB_PAGE_SIZE - 1ULL)) != 0 ||
        !GcdSnapshot->Valid ||
        GcdSnapshot->MemoryType != (UINT32)EfiGcdMemoryTypeMemoryMappedIo ||
        (GcdSnapshot->Base & (WINOS_ALT_FB_PAGE_SIZE - 1ULL)) != 0 ||
        (GcdSnapshot->Length & (WINOS_ALT_FB_PAGE_SIZE - 1ULL)) != 0 ||
        (ForbiddenRangeCount != 0 && ForbiddenRanges == NULL) ||
        DescriptorSize < sizeof(EFI_MEMORY_DESCRIPTOR) ||
        (DescriptorSize % sizeof(UINT64)) != 0 ||
        MemoryMapSize == 0 || MemoryMapSize % DescriptorSize != 0 ||
        !WinOSAltFramebufferAdd(
            Snapshot->PhysicalBase, Snapshot->MappingSize, &framebuffer_end) ||
        !WinOSAltFramebufferAdd(
            GcdSnapshot->Base, GcdSnapshot->Length, &gcd_end))
        return EFI_INVALID_PARAMETER;

    if (GcdSnapshot->Base > Snapshot->PhysicalBase ||
        gcd_end < framebuffer_end)
        return EFI_NOT_FOUND;

    for (index = 0; index < ForbiddenRangeCount; ++index) {
        UINT64 forbidden_end;
        if ((ForbiddenRanges[index].Base &
                (WINOS_ALT_FB_PAGE_SIZE - 1ULL)) != 0 ||
            (ForbiddenRanges[index].Length &
                (WINOS_ALT_FB_PAGE_SIZE - 1ULL)) != 0 ||
            !WinOSAltFramebufferAdd(
                ForbiddenRanges[index].Base,
                ForbiddenRanges[index].Length, &forbidden_end) ||
            WinOSAltFramebufferOverlap(
                Snapshot->PhysicalBase, framebuffer_end,
                ForbiddenRanges[index].Base, forbidden_end))
            return EFI_COMPROMISED_DATA;
    }

    /*
     * GCD proves the device resource is MMIO. The UEFI memory map remains
     * authoritative for conflicts: any overlapping non-MMIO descriptor is
     * rejected, while omission of the PCI resource is permitted.
     */
    descriptor_count = MemoryMapSize / DescriptorSize;
    for (index = 0; index < descriptor_count; ++index) {
        const EFI_MEMORY_DESCRIPTOR* descriptor =
            (const EFI_MEMORY_DESCRIPTOR*)(
                bytes + index * DescriptorSize);
        UINT64 descriptor_size;
        UINT64 descriptor_end;

        if (descriptor->NumberOfPages == 0 ||
            descriptor->NumberOfPages >
                (~0ULL / WINOS_ALT_FB_PAGE_SIZE))
            return EFI_COMPROMISED_DATA;
        descriptor_size =
            descriptor->NumberOfPages * WINOS_ALT_FB_PAGE_SIZE;
        if (!WinOSAltFramebufferAdd(
                descriptor->PhysicalStart, descriptor_size,
                &descriptor_end))
            return EFI_COMPROMISED_DATA;
        if (WinOSAltFramebufferOverlap(
                Snapshot->PhysicalBase, framebuffer_end,
                descriptor->PhysicalStart, descriptor_end) &&
            (UINT32)descriptor->Type != (UINT32)EfiMemoryMappedIO)
            return EFI_UNSUPPORTED;
    }

    return EFI_SUCCESS;
}

EFI_STATUS EFIAPI WinOSAltValidateFramebufferMemoryMap(
    const VOID* MemoryMap,
    UINTN MemoryMapSize,
    UINTN DescriptorSize,
    const WINOS_ALT_GOP_SNAPSHOT* Snapshot,
    const WINOS_ALT_PHYSICAL_RANGE* ForbiddenRanges,
    UINTN ForbiddenRangeCount)
{
    return WinOSAltValidateFramebufferMemoryMapEx(
        MemoryMap, MemoryMapSize, DescriptorSize, Snapshot,
        ForbiddenRanges, ForbiddenRangeCount, NULL);
}
