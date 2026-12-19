#include "MemoryMapSizing.h"

#define WINOS_ALT_SIZING_PAGE_SIZE 4096ULL
#define WINOS_ALT_SIZING_PAGE_MASK (WINOS_ALT_SIZING_PAGE_SIZE - 1ULL)

static BOOLEAN WinOSAltSizingGetExtent(
    const EFI_MEMORY_DESCRIPTOR* Descriptor,
    UINT64 PhysicalLimit,
    UINT64* End)
{
    UINT64 bytes;

    if (Descriptor == NULL || End == NULL ||
        Descriptor->NumberOfPages == 0 ||
        (Descriptor->PhysicalStart & WINOS_ALT_SIZING_PAGE_MASK) != 0 ||
        Descriptor->NumberOfPages >
            (~0ULL / WINOS_ALT_SIZING_PAGE_SIZE))
        return FALSE;

    bytes = Descriptor->NumberOfPages * WINOS_ALT_SIZING_PAGE_SIZE;
    if (bytes > (~0ULL - Descriptor->PhysicalStart))
        return FALSE;

    *End = Descriptor->PhysicalStart + bytes;
    return *End <= PhysicalLimit;
}

EFI_STATUS EFIAPI WinOSAltCalculateMemoryMapSizing(
    const VOID* MemoryMap,
    UINTN MemoryMapSize,
    UINTN DescriptorSize,
    UINT64 PhysicalAddressLimitExclusive,
    WINOS_ALT_MEMORY_MAP_SIZING* Sizing)
{
    const UINT8* bytes = (const UINT8*)MemoryMap;
    UINTN descriptor_count;
    UINTN index;
    UINT64 highest_end = 0;

    if (Sizing == NULL)
        return EFI_INVALID_PARAMETER;

    Sizing->DescriptorCount = 0;
    Sizing->HighestAddressExclusive = 0;
    Sizing->BitmapLogicalSize = 0;

    if (MemoryMap == NULL || MemoryMapSize == 0 ||
        DescriptorSize < sizeof(EFI_MEMORY_DESCRIPTOR) ||
        (DescriptorSize % sizeof(UINT64)) != 0 ||
        (((UINTN)MemoryMap) & (sizeof(UINT64) - 1)) != 0 ||
        MemoryMapSize % DescriptorSize != 0 ||
        PhysicalAddressLimitExclusive < WINOS_ALT_SIZING_PAGE_SIZE ||
        (PhysicalAddressLimitExclusive & WINOS_ALT_SIZING_PAGE_MASK) != 0)
        return EFI_INVALID_PARAMETER;

    descriptor_count = MemoryMapSize / DescriptorSize;
    if (descriptor_count == 0)
        return EFI_COMPROMISED_DATA;

    for (index = 0; index < descriptor_count; ++index) {
        const EFI_MEMORY_DESCRIPTOR* current =
            (const EFI_MEMORY_DESCRIPTOR*)(bytes + index * DescriptorSize);
        UINT64 current_end;
        UINTN other_index;

        if (!WinOSAltSizingGetExtent(
                current, PhysicalAddressLimitExclusive, &current_end))
            return EFI_COMPROMISED_DATA;

        if (current_end > highest_end)
            highest_end = current_end;

        /* Reject overlapping descriptors rather than double-count ambiguity. */
        for (other_index = 0; other_index < index; ++other_index) {
            const EFI_MEMORY_DESCRIPTOR* previous =
                (const EFI_MEMORY_DESCRIPTOR*)(
                    bytes + other_index * DescriptorSize);
            UINT64 previous_end;

            if (!WinOSAltSizingGetExtent(
                    previous, PhysicalAddressLimitExclusive, &previous_end))
                return EFI_COMPROMISED_DATA;

            if (current->PhysicalStart < previous_end &&
                previous->PhysicalStart < current_end)
                return EFI_COMPROMISED_DATA;
        }
    }

    if (highest_end == 0)
        return EFI_COMPROMISED_DATA;

    {
        UINT64 total_pages = highest_end / WINOS_ALT_SIZING_PAGE_SIZE;
        UINT64 bitmap_size;

        if (total_pages > (~0ULL - 7ULL))
            return EFI_OUT_OF_RESOURCES;

        bitmap_size = (total_pages + 7ULL) / 8ULL;
        if (bitmap_size == 0 || bitmap_size > (UINT64)(~(UINTN)0))
            return EFI_OUT_OF_RESOURCES;

        Sizing->DescriptorCount = descriptor_count;
        Sizing->HighestAddressExclusive = highest_end;
        Sizing->BitmapLogicalSize = bitmap_size;
    }

    return EFI_SUCCESS;
}
