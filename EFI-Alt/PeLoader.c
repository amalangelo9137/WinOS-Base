#include "PeLoader.h"

#define WINOS_ALT_PE_CANONICAL_LIMIT 0x0000800000000000ULL
#define WINOS_ALT_PE_PAGE_MASK       (WINOS_ALT_PE_PAGE_SIZE - 1U)

static VOID WinOSAltClearLoadedImage(WINOS_ALT_PE_LOADED_IMAGE* Image)
{
    volatile UINT8* bytes = (volatile UINT8*)Image;
    UINTN remaining = sizeof(*Image);
    while (remaining != 0) {
        *bytes++ = 0;
        --remaining;
    }
}

static BOOLEAN WinOSAltRangeFits(UINTN Total, UINTN Offset, UINTN Length)
{
    return Offset <= Total && Length <= Total - Offset;
}

static VOID WinOSAltZeroBytes(volatile UINT8* Destination, UINTN Length)
{
    while (Length != 0) {
        *Destination++ = 0;
        --Length;
    }
}

static VOID WinOSAltCopyBytes(
    volatile UINT8* Destination,
    const UINT8* Source,
    UINTN Length)
{
    while (Length != 0) {
        *Destination++ = *Source++;
        --Length;
    }
}

static BOOLEAN WinOSAltGetPhysicalLimit(
    UINT8 PhysicalAddressBits,
    UINT64* LimitExclusive)
{
    if (LimitExclusive == NULL ||
        PhysicalAddressBits < 36U ||
        PhysicalAddressBits > 52U)
        return FALSE;

    *LimitExclusive = 1ULL << PhysicalAddressBits;
    if (*LimitExclusive > WINOS_ALT_PE_CANONICAL_LIMIT)
        *LimitExclusive = WINOS_ALT_PE_CANONICAL_LIMIT;
    return TRUE;
}

static BOOLEAN WinOSAltValidateCopyPlan(
    const UINT8* FileBytes,
    UINTN FileSize,
    const WINOS_ALT_PE_IMAGE_PLAN* Plan)
{
    if (FileBytes == NULL || Plan == NULL ||
        Plan->SectionCount == 0 ||
        Plan->SectionCount > WINOS_ALT_PE_MAX_SECTIONS ||
        Plan->SizeOfImage == 0 ||
        Plan->SizeOfHeaders == 0 ||
        Plan->SizeOfHeaders > Plan->SizeOfImage ||
        !WinOSAltRangeFits(FileSize, 0, Plan->SizeOfHeaders))
        return FALSE;

    for (UINT16 Index = 0; Index < Plan->SectionCount; ++Index) {
        const WINOS_ALT_PE_SECTION* Section = &Plan->Sections[Index];

        if (Section->MappedSize == 0 ||
            Section->VirtualAddress > Plan->SizeOfImage ||
            Section->MappedSize > Plan->SizeOfImage - Section->VirtualAddress ||
            Section->RawSize > Section->MappedSize)
            return FALSE;

        if (Section->RawSize != 0) {
            const UINT64 RawVirtualEnd =
                (UINT64)Section->VirtualAddress + (UINT64)Section->RawSize;

            if (!WinOSAltRangeFits(
                    FileSize, (UINTN)Section->RawOffset, (UINTN)Section->RawSize) ||
                RawVirtualEnd > Plan->SizeOfImage)
                return FALSE;
        }
    }

    return Plan->EntryPointRva < Plan->SizeOfImage;
}

static EFI_STATUS WinOSAltAllocateImage(
    EFI_BOOT_SERVICES* BootServices,
    const WINOS_ALT_PE_IMAGE_PLAN* Plan,
    UINT8 PhysicalAddressBits,
    EFI_PHYSICAL_ADDRESS* AllocationBase,
    UINTN* AllocationPages,
    UINT64* AllocationSize)
{
    EFI_STATUS status;
    EFI_PHYSICAL_ADDRESS address;
    UINT64 physical_limit;
    UINT64 rounded_size;
    UINT64 pages64;

    if (BootServices == NULL || BootServices->AllocatePages == NULL ||
        Plan == NULL || AllocationBase == NULL ||
        AllocationPages == NULL || AllocationSize == NULL ||
        !WinOSAltGetPhysicalLimit(PhysicalAddressBits, &physical_limit))
        return EFI_INVALID_PARAMETER;

    if ((UINT64)Plan->SizeOfImage > (~0ULL - WINOS_ALT_PE_PAGE_MASK))
        return EFI_BAD_BUFFER_SIZE;

    rounded_size = ((UINT64)Plan->SizeOfImage + WINOS_ALT_PE_PAGE_MASK) &
        ~((UINT64)WINOS_ALT_PE_PAGE_MASK);
    pages64 = rounded_size / WINOS_ALT_PE_PAGE_SIZE;
    if (pages64 == 0 || pages64 > (UINT64)(~(UINTN)0) ||
        rounded_size > physical_limit)
        return EFI_OUT_OF_RESOURCES;

    *AllocationPages = (UINTN)pages64;
    *AllocationSize = rounded_size;

    /* First try the exact PE preferred base, if the full allocation fits. */
    if ((Plan->PreferredImageBase & WINOS_ALT_PE_PAGE_MASK) == 0 &&
        Plan->PreferredImageBase < physical_limit &&
        rounded_size <= physical_limit - Plan->PreferredImageBase) {
        address = Plan->PreferredImageBase;
        status = BootServices->AllocatePages(
            AllocateAddress, EfiLoaderData, *AllocationPages, &address);

        if (!EFI_ERROR(status)) {
            if (address != Plan->PreferredImageBase ||
                (address & WINOS_ALT_PE_PAGE_MASK) != 0 ||
                address > physical_limit - rounded_size) {
                if (BootServices->FreePages != NULL)
                    (void)BootServices->FreePages(address, *AllocationPages);
                return EFI_COMPROMISED_DATA;
            }

            *AllocationBase = address;
            return EFI_SUCCESS;
        }

        if (status != EFI_NOT_FOUND && status != EFI_OUT_OF_RESOURCES)
            return status;
    }

    /*
     * Fallback is bounded below both the detected physical-address limit and
     * the lower canonical boundary because the producer identity-maps this
     * image into the kernel's lower canonical address space.
     */
    if (physical_limit == 0 || rounded_size > physical_limit)
        return EFI_OUT_OF_RESOURCES;

    /*
     * UEFI AllocateMaxAddress bounds the uppermost byte of the complete
     * allocated range, not its base. physical_limit is exclusive, so
     * physical_limit - 1 is the exact inclusive ceiling. The firmware
     * searches for a contiguous range satisfying that bound; AllocateAnyPages
     * would discard the bound and could return an unusable high allocation.
     */
    address = physical_limit - 1ULL;
    status = BootServices->AllocatePages(
        AllocateMaxAddress, EfiLoaderData, *AllocationPages, &address);
    if (EFI_ERROR(status))
        return status;

    if ((address & WINOS_ALT_PE_PAGE_MASK) != 0 ||
        address >= physical_limit ||
        rounded_size > physical_limit - address ||
        address >= WINOS_ALT_PE_CANONICAL_LIMIT ||
        rounded_size > WINOS_ALT_PE_CANONICAL_LIMIT - address) {
        if (BootServices->FreePages != NULL)
            (void)BootServices->FreePages(address, *AllocationPages);
        return EFI_COMPROMISED_DATA;
    }

    *AllocationBase = address;
    return EFI_SUCCESS;
}

EFI_STATUS EFIAPI WinOSAltPeLoadImage(
    EFI_BOOT_SERVICES* BootServices,
    const UINT8* FileBytes,
    UINTN FileSize,
    UINT8 PhysicalAddressBits,
    WINOS_ALT_PE_LOADED_IMAGE* LoadedImage)
{
    WINOS_ALT_PE_IMAGE_PLAN plan;
    WINOS_ALT_PE_RESULT pe_result;
    EFI_PHYSICAL_ADDRESS allocation_base = 0;
    UINTN allocation_pages = 0;
    UINT64 allocation_size = 0;
    UINT8* image;
    EFI_STATUS status;

    if (LoadedImage == NULL)
        return EFI_INVALID_PARAMETER;
    WinOSAltClearLoadedImage(LoadedImage);

    if (BootServices == NULL || BootServices->AllocatePages == NULL ||
        BootServices->FreePages == NULL || FileBytes == NULL || FileSize == 0)
        return EFI_INVALID_PARAMETER;

    pe_result = WinOSAltPeInspectFile(FileBytes, FileSize, &plan);
    if (pe_result != WINOS_ALT_PE_OK)
        return EFI_LOAD_ERROR;

    if (!WinOSAltValidateCopyPlan(FileBytes, FileSize, &plan))
        return EFI_COMPROMISED_DATA;

    status = WinOSAltAllocateImage(
        BootServices, &plan, PhysicalAddressBits,
        &allocation_base, &allocation_pages, &allocation_size);
    if (EFI_ERROR(status))
        return status;

    /*
     * This x64 UEFI loader relies on the firmware boot-services mapping
     * exposing AllocatePages memory at its returned physical address. This
     * access occurs before ExitBootServices; it does not establish the
     * identity mapping required later in the producer-owned page tables.
     * Verify this assumption on each supported firmware target.
     */
    image = (UINT8*)(UINTN)allocation_base;

    /*
     * Clear the complete mapped image first. This establishes zeroed
     * uninitialized data, section virtual tails, and inter-section gaps.
     */
    WinOSAltZeroBytes(image, (UINTN)plan.SizeOfImage);
    WinOSAltCopyBytes(image, FileBytes, (UINTN)plan.SizeOfHeaders);

    for (UINT16 Index = 0; Index < plan.SectionCount; ++Index) {
        const WINOS_ALT_PE_SECTION* section = &plan.Sections[Index];
        if (section->RawSize != 0) {
            WinOSAltCopyBytes(
                image + section->VirtualAddress,
                FileBytes + section->RawOffset,
                (UINTN)section->RawSize);
        }
    }

    pe_result = WinOSAltPeApplyRelocations(
        image, (UINTN)plan.SizeOfImage, &plan, (UINT64)allocation_base);
    if (pe_result != WINOS_ALT_PE_OK) {
        if (BootServices->FreePages != NULL)
            (void)BootServices->FreePages(allocation_base, allocation_pages);
        return EFI_LOAD_ERROR;
    }

    if (plan.EntryPointRva >= plan.SizeOfImage ||
        allocation_base > (~0ULL - plan.EntryPointRva)) {
        if (BootServices->FreePages != NULL)
            (void)BootServices->FreePages(allocation_base, allocation_pages);
        return EFI_COMPROMISED_DATA;
    }

    LoadedImage->AllocationBase = allocation_base;
    LoadedImage->AllocationPages = allocation_pages;
    LoadedImage->AllocationSize = allocation_size;
    LoadedImage->ImageSize = plan.SizeOfImage;
    LoadedImage->EntryPoint = (UINT64)allocation_base + plan.EntryPointRva;
    LoadedImage->PreferredImageBase = plan.PreferredImageBase;
    return EFI_SUCCESS;
}

EFI_STATUS EFIAPI WinOSAltPeReleaseImage(
    EFI_BOOT_SERVICES* BootServices,
    WINOS_ALT_PE_LOADED_IMAGE* LoadedImage)
{
    EFI_STATUS status;

    if (BootServices == NULL || BootServices->FreePages == NULL ||
        LoadedImage == NULL || LoadedImage->AllocationPages == 0)
        return EFI_INVALID_PARAMETER;

    status = BootServices->FreePages(
        LoadedImage->AllocationBase, LoadedImage->AllocationPages);
    if (!EFI_ERROR(status))
        WinOSAltClearLoadedImage(LoadedImage);
    return status;
}
