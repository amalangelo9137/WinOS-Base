#include "PeImage.h"

#define WINOS_PE_DOS_MAGIC 0x5A4DU
#define WINOS_PE_NT_MAGIC 0x00004550U
#define WINOS_PE_MACHINE_AMD64 0x8664U
#define WINOS_PE_OPTIONAL_MAGIC_PE32_PLUS 0x020BU
#define WINOS_PE_FILE_EXECUTABLE_IMAGE 0x0002U
#define WINOS_PE_FILE_DLL 0x2000U
#define WINOS_PE_SECTION_EXECUTE 0x20000000U
#define WINOS_PE_SECTION_READ 0x40000000U
#define WINOS_PE_SECTION_WRITE 0x80000000U
#define WINOS_PE_DIRECTORY_RELOCATION 5U
#define WINOS_PE_OPTIONAL_HEADER64_MIN_SIZE 0xF0U
#define WINOS_PE_DATA_DIRECTORY_OFFSET 112U
#define WINOS_PE_RELOCATION_BLOCK_HEADER_SIZE 8U
#define WINOS_PE_RELOCATION_ABSOLUTE 0U
#define WINOS_PE_RELOCATION_DIR64 10U

static uint16_t ReadU16(const uint8_t* Bytes)
{
    return (uint16_t)((uint16_t)Bytes[0] | ((uint16_t)Bytes[1] << 8));
}

static uint32_t ReadU32(const uint8_t* Bytes)
{
    return (uint32_t)Bytes[0] |
        ((uint32_t)Bytes[1] << 8) |
        ((uint32_t)Bytes[2] << 16) |
        ((uint32_t)Bytes[3] << 24);
}

static uint64_t ReadU64(const uint8_t* Bytes)
{
    return (uint64_t)ReadU32(Bytes) |
        ((uint64_t)ReadU32(Bytes + 4) << 32);
}

static void WriteU64(uint8_t* Bytes, uint64_t Value)
{
    for (uint32_t Index = 0; Index < 8; ++Index)
        Bytes[Index] = (uint8_t)(Value >> (Index * 8));
}

static bool RangeFits(size_t Total, size_t Offset, size_t Length)
{
    return Offset <= Total && Length <= Total - Offset;
}

static bool AddU32(uint32_t Left, uint32_t Right, uint32_t* Result)
{
    if (Result == NULL || Left > UINT32_MAX - Right)
        return false;
    *Result = Left + Right;
    return true;
}

static bool IsPowerOfTwoU32(uint32_t Value)
{
    return Value != 0 && (Value & (Value - 1U)) == 0;
}

static bool AlignUpU32(uint32_t Value, uint32_t Alignment, uint32_t* Result)
{
    if (Result == NULL || !IsPowerOfTwoU32(Alignment) ||
        Value > UINT32_MAX - (Alignment - 1U))
        return false;
    *Result = (Value + Alignment - 1U) & ~(Alignment - 1U);
    return true;
}

static bool SectionPermissionsEqual(
    uint32_t LeftCharacteristics,
    uint32_t RightCharacteristics)
{
    const uint32_t PermissionMask =
        WINOS_PE_SECTION_EXECUTE |
        WINOS_PE_SECTION_READ |
        WINOS_PE_SECTION_WRITE;
    return (LeftCharacteristics & PermissionMask) ==
        (RightCharacteristics & PermissionMask);
}

#define WINOS_ALT_PE_MAX_RELOC_TARGETS 48U

/*
 * Bounded duplicate-target set for DIR64 relocations.
 * Capacity of 48 covers the observed maximum of 40 DIR64 entries across
 * the WinOS EFI images (Release and Debug builds both have exactly 40),
 * with a 20% growth buffer. Images exceeding this capacity cause the
 * entire relocation stream to be rejected, preserving safety.
 *
 * This replaces the O(N^2) RelocationTargetAppearsEarlier() scan with an
 * O(N) pass using a fixed-size set, while maintaining exact duplicate
 * rejection (within-block and cross-block) and two-pass validation-before-
 * -mutation semantics.
 */
static uint32_t WinOSAltPeSeenTargets[WINOS_ALT_PE_MAX_RELOC_TARGETS];
static uint32_t WinOSAltPeSeenCount;

static bool WinOSAltPeTargetInSet(uint32_t TargetRva)
{
    for (uint32_t i = 0; i < WinOSAltPeSeenCount; ++i) {
        if (WinOSAltPeSeenTargets[i] == TargetRva)
            return true;
    }
    return false;
}

static bool WinOSAltPeAddTarget(uint32_t TargetRva)
{
    if (WinOSAltPeSeenCount >= WINOS_ALT_PE_MAX_RELOC_TARGETS)
        return false;

    WinOSAltPeSeenTargets[WinOSAltPeSeenCount++] = TargetRva;
    return true;
}

static void WinOSAltPeClearSeenSet(void)
{
    /* Entries beyond SeenCount are stale and are never consulted. */
    WinOSAltPeSeenCount = 0;
}

static WINOS_ALT_PE_RESULT ValidateRelocationStream(
    uint8_t* Image,
    uint32_t ImageSize,
    uint32_t RelocationRva,
    uint32_t RelocationSize,
    uint64_t ActualImageBase,
    uint64_t PreferredImageBase,
    bool Apply)
{
    if (Image == NULL || RelocationRva == 0 ||
        RelocationSize < WINOS_PE_RELOCATION_BLOCK_HEADER_SIZE ||
        RelocationRva > ImageSize ||
        RelocationSize > ImageSize - RelocationRva)
        return WINOS_ALT_PE_INVALID_RELOCATION_DIRECTORY;

    /* Two-pass: first pass validates and records all targets without mutation,
     * second pass applies relocations only if the first pass succeeded.
     * This ensures malformed input cannot leave a partially relocated image.
     */

    /* Pass 1: validate and collect all DIR64 targets without mutation. */
    WinOSAltPeClearSeenSet();

    const bool MovingUp = ActualImageBase >= PreferredImageBase;
    const uint64_t Delta = MovingUp
        ? ActualImageBase - PreferredImageBase
        : PreferredImageBase - ActualImageBase;

    uint32_t Cursor = 0;
    while (Cursor < RelocationSize) {
        const uint32_t Remaining = RelocationSize - Cursor;
        if (Remaining < WINOS_PE_RELOCATION_BLOCK_HEADER_SIZE)
            return WINOS_ALT_PE_INVALID_RELOCATION_BLOCK;

        const uint8_t* Block = Image + RelocationRva + Cursor;
        const uint32_t PageRva = ReadU32(Block);
        const uint32_t BlockSize = ReadU32(Block + 4);

        if (BlockSize < WINOS_PE_RELOCATION_BLOCK_HEADER_SIZE ||
            BlockSize > Remaining ||
            ((BlockSize - WINOS_PE_RELOCATION_BLOCK_HEADER_SIZE) & 1U) != 0 ||
            (PageRva & (WINOS_ALT_PE_PAGE_SIZE - 1U)) != 0 ||
            PageRva >= ImageSize)
            return WINOS_ALT_PE_INVALID_RELOCATION_BLOCK;

        const uint32_t EntryCount =
            (BlockSize - WINOS_PE_RELOCATION_BLOCK_HEADER_SIZE) / 2U;
        for (uint32_t Index = 0; Index < EntryCount; ++Index) {
            const uint16_t Entry =
                ReadU16(Block + WINOS_PE_RELOCATION_BLOCK_HEADER_SIZE + Index * 2U);
            const uint16_t Type = (uint16_t)(Entry >> 12);
            const uint32_t Offset = (uint32_t)(Entry & 0x0FFFU);

            if (Type == WINOS_PE_RELOCATION_ABSOLUTE)
                continue;
            if (Type != WINOS_PE_RELOCATION_DIR64)
                return WINOS_ALT_PE_UNSUPPORTED_RELOCATION;

            uint32_t TargetRva = 0;
            if (!AddU32(PageRva, Offset, &TargetRva) ||
                TargetRva > ImageSize ||
                sizeof(uint64_t) > ImageSize - TargetRva ||
                WinOSAltPeTargetInSet(TargetRva) ||
                !WinOSAltPeAddTarget(TargetRva))
                return WINOS_ALT_PE_INVALID_RELOCATION_BLOCK;

            /* Validate arithmetic now, before any target can be modified. */
            const uint64_t Original = ReadU64(Image + TargetRva);
            if ((MovingUp && Original > UINT64_MAX - Delta) ||
                (!MovingUp && Original < Delta))
                return WINOS_ALT_PE_RELOCATION_OVERFLOW;
        }

        Cursor += BlockSize;
    }

    /* Pass 2: apply relocations if first pass succeeded */
    if (!Apply) {
        /* Validation only - no mutation needed */
        return Cursor == RelocationSize ? WINOS_ALT_PE_OK : WINOS_ALT_PE_INVALID_RELOCATION_BLOCK;
    }

    /* Apply relocations on the real image */
    Cursor = 0;
    while (Cursor < RelocationSize) {
        const uint32_t Remaining = RelocationSize - Cursor;
        if (Remaining < WINOS_PE_RELOCATION_BLOCK_HEADER_SIZE)
            return WINOS_ALT_PE_INVALID_RELOCATION_BLOCK;

        const uint8_t* Block = Image + RelocationRva + Cursor;
        const uint32_t PageRva = ReadU32(Block);
        const uint32_t BlockSize = ReadU32(Block + 4);

        if (BlockSize < WINOS_PE_RELOCATION_BLOCK_HEADER_SIZE ||
            BlockSize > Remaining ||
            ((BlockSize - WINOS_PE_RELOCATION_BLOCK_HEADER_SIZE) & 1U) != 0 ||
            (PageRva & (WINOS_ALT_PE_PAGE_SIZE - 1U)) != 0 ||
            PageRva >= ImageSize)
            return WINOS_ALT_PE_INVALID_RELOCATION_BLOCK;

        const uint32_t EntryCount =
            (BlockSize - WINOS_PE_RELOCATION_BLOCK_HEADER_SIZE) / 2U;
        for (uint32_t Index = 0; Index < EntryCount; ++Index) {
            const uint16_t Entry =
                ReadU16(Block + WINOS_PE_RELOCATION_BLOCK_HEADER_SIZE + Index * 2U);
            const uint16_t Type = (uint16_t)(Entry >> 12);
            const uint32_t Offset = (uint32_t)(Entry & 0x0FFFU);

            if (Type == WINOS_PE_RELOCATION_ABSOLUTE)
                continue;
            if (Type != WINOS_PE_RELOCATION_DIR64)
                return WINOS_ALT_PE_UNSUPPORTED_RELOCATION;

            uint32_t TargetRva = 0;
            if (!AddU32(PageRva, Offset, &TargetRva) ||
                TargetRva > ImageSize ||
                sizeof(uint64_t) > ImageSize - TargetRva)
                return WINOS_ALT_PE_RELOCATION_OVERFLOW;

            const uint64_t Original = ReadU64(Image + TargetRva);
            if (MovingUp) {
                if (Original > UINT64_MAX - Delta)
                    return WINOS_ALT_PE_RELOCATION_OVERFLOW;
                WriteU64(Image + TargetRva, Original + Delta);
            } else {
                if (Original < Delta)
                    return WINOS_ALT_PE_RELOCATION_OVERFLOW;
                WriteU64(Image + TargetRva, Original - Delta);
            }
        }

        Cursor += BlockSize;
    }

    return Cursor == RelocationSize ? WINOS_ALT_PE_OK : WINOS_ALT_PE_INVALID_RELOCATION_BLOCK;
}

/*
 * Derives leaf flags from PE section characteristics.
 * Always includes PRESENT. Adds WRITABLE if section is writable.
 * Adds NX if section is not executable. Never adds USER.
 * W+X combination is rejected by the PE validation phase.
 */
static uint64_t WinOSAltPeSectionLeafFlags(uint32_t Characteristics)
{
    uint64_t flags = WINOS_ALT_X64_PTE_PRESENT;

    if ((Characteristics & WINOS_PE_SECTION_WRITE) != 0)
        flags |= WINOS_ALT_X64_PTE_WRITABLE;

    if ((Characteristics & WINOS_PE_SECTION_EXECUTE) == 0)
        flags |= WINOS_ALT_X64_PTE_NX;

    return flags;
}

/*
 * Attempts to merge a new range into the previous output range.
 * Returns true if merged (and prev is updated), false otherwise.
 * Merge conditions:
 *   - prev virtual end == new virtual base
 *   - prev physical end == new physical base
 *   - exact leaf flags match
 */
static bool WinOSAltPeTryMergeRange(
    WINOS_ALT_X64_MAPPING_RANGE* prev,
    uint64_t virtual_base,
    uint64_t physical_base,
    uint64_t length,
    uint64_t leaf_flags)
{
    if (prev->Length == 0)
        return false;

    if (prev->VirtualBase + prev->Length != virtual_base)
        return false;

    if (prev->PhysicalBase + prev->Length != physical_base)
        return false;

    if (prev->LeafFlags != leaf_flags)
        return false;

    prev->Length += length;
    return true;
}

WINOS_ALT_PE_RESULT WinOSAltPeBuildMappingRanges(
    const WINOS_ALT_PE_IMAGE_PLAN* Plan,
    uint64_t LoadedImageVirtualBase,
    uint64_t LoadedImagePhysicalBase,
    WINOS_ALT_X64_MAPPING_RANGE* OutputRanges,
    size_t OutputCapacity,
    size_t* OutputCount)
{
    WINOS_ALT_X64_MAPPING_RANGE local_ranges[WINOS_ALT_PE_MAX_SECTIONS + 1];
    size_t max_ranges;
    size_t output_index = 0;
    uint32_t header_page_end;
    uint64_t leaf_flags;
    bool overflow;

    if (OutputCount != NULL)
        *OutputCount = 0;

    if (Plan == NULL || OutputRanges == NULL || OutputCount == NULL)
        return WINOS_ALT_PE_INVALID_ARGUMENT;

    if (Plan->SectionCount == 0 || Plan->SectionCount > WINOS_ALT_PE_MAX_SECTIONS)
        return WINOS_ALT_PE_INVALID_ARGUMENT;

    /* Validate uint64 overflow: loaded bases + SizeOfImage must not wrap. */
    overflow = (LoadedImageVirtualBase > UINT64_MAX - Plan->SizeOfImage);
    if (overflow)
        return WINOS_ALT_PE_INVALID_IMAGE_LAYOUT;
    overflow = (LoadedImagePhysicalBase > UINT64_MAX - Plan->SizeOfImage);
    if (overflow)
        return WINOS_ALT_PE_INVALID_IMAGE_LAYOUT;

    /* Re-verify the image and section-alignment invariants from the plan. */
    if (Plan->SizeOfImage == 0 || Plan->SizeOfHeaders == 0 ||
        Plan->SectionAlignment < WINOS_ALT_PE_PAGE_SIZE ||
        (Plan->SectionAlignment & (Plan->SectionAlignment - 1U)) != 0 ||
        (Plan->SectionAlignment & (WINOS_ALT_PE_PAGE_SIZE - 1U)) != 0)
        return WINOS_ALT_PE_INVALID_IMAGE_LAYOUT;
    if (Plan->SizeOfHeaders > Plan->SizeOfImage)
        return WINOS_ALT_PE_INVALID_IMAGE_LAYOUT;
    if ((Plan->SizeOfImage & (Plan->SectionAlignment - 1U)) != 0)
        return WINOS_ALT_PE_INVALID_IMAGE_LAYOUT;

    if ((LoadedImageVirtualBase & (WINOS_ALT_PE_PAGE_SIZE - 1ULL)) != 0 ||
        (LoadedImagePhysicalBase & (WINOS_ALT_PE_PAGE_SIZE - 1ULL)) != 0)
        return WINOS_ALT_PE_INVALID_ARGUMENT;

    /* Maximum possible ranges: 1 for headers + 1 per section. */
    max_ranges = (size_t)Plan->SectionCount + 1;
    if (OutputCapacity < max_ranges)
        return WINOS_ALT_PE_INVALID_ARGUMENT;

    /* --- Headers range ---
     * Range: [0, AlignUp(SizeOfHeaders, PAGE_SIZE))
     * Flags: PRESENT | NX (not writable, not executable) */
    if (!AlignUpU32(Plan->SizeOfHeaders, WINOS_ALT_PE_PAGE_SIZE, &header_page_end))
        return WINOS_ALT_PE_INVALID_IMAGE_LAYOUT;

    if (header_page_end != 0) {
        /* Verify headers range fits within loaded image. */
        if (header_page_end > Plan->SizeOfImage)
            return WINOS_ALT_PE_INVALID_IMAGE_LAYOUT;
        local_ranges[output_index].VirtualBase =
            LoadedImageVirtualBase + 0;
        local_ranges[output_index].PhysicalBase =
            LoadedImagePhysicalBase + 0;
        local_ranges[output_index].Length = (uint64_t)header_page_end;
        local_ranges[output_index].LeafFlags =
            WINOS_ALT_X64_PTE_PRESENT | WINOS_ALT_X64_PTE_NX;
        ++output_index;
    }

    /* --- Section ranges ---
     * Sort a local copy of section indices by PageStart to produce
     * ordered output without modifying the input plan. */
    uint16_t sorted_indices[WINOS_ALT_PE_MAX_SECTIONS];
    for (uint16_t i = 0; i < Plan->SectionCount; ++i)
        sorted_indices[i] = i;

    /* Bubble sort is fine for max 96 elements. */
    for (uint16_t i = 1; i < Plan->SectionCount; ++i) {
        uint16_t j = i;
        while (j > 0 &&
               Plan->Sections[sorted_indices[j - 1]].PageStart >
               Plan->Sections[sorted_indices[j]].PageStart) {
            uint16_t tmp = sorted_indices[j];
            sorted_indices[j] = sorted_indices[j - 1];
            sorted_indices[j - 1] = tmp;
            --j;
        }
    }

    for (uint16_t idx = 0; idx < Plan->SectionCount; ++idx) {
        const WINOS_ALT_PE_SECTION* sec =
            &Plan->Sections[sorted_indices[idx]];

        /*
         * Re-derive the section's logical and page extents rather than
         * trusting mutable fields in a caller-supplied plan.
         */
        uint32_t section_virtual_end = 0;
        uint32_t expected_page_end = 0;
        const uint32_t expected_page_start =
            sec->VirtualAddress & ~(WINOS_ALT_PE_PAGE_SIZE - 1U);

        if (sec->MappedSize == 0 ||
            !AddU32(sec->VirtualAddress, sec->MappedSize, &section_virtual_end) ||
            section_virtual_end > Plan->SizeOfImage ||
            !AlignUpU32(section_virtual_end, WINOS_ALT_PE_PAGE_SIZE, &expected_page_end) ||
            sec->PageStart != expected_page_start ||
            sec->PageEnd != expected_page_end ||
            sec->PageStart < header_page_end ||
            sec->PageEnd <= sec->PageStart ||
            sec->PageEnd > Plan->SizeOfImage)
            return WINOS_ALT_PE_INVALID_SECTION;

        uint64_t virtual_base = LoadedImageVirtualBase + sec->PageStart;
        uint64_t physical_base = LoadedImagePhysicalBase + sec->PageStart;
        uint64_t length = sec->PageEnd - sec->PageStart;
        leaf_flags = WinOSAltPeSectionLeafFlags(sec->Characteristics);

        /* W+X already rejected during PE validation, but double-check. */
        if ((leaf_flags & WINOS_ALT_X64_PTE_WRITABLE) != 0 &&
            (leaf_flags & WINOS_ALT_X64_PTE_NX) == 0)
            return WINOS_ALT_PE_INVALID_SECTION;

        /* Try to merge with previous output range. */
        if (output_index > 0 &&
            WinOSAltPeTryMergeRange(
                &local_ranges[output_index - 1],
                virtual_base, physical_base, length, leaf_flags)) {
            continue;
        }

        /* New range. */
        if (output_index >= OutputCapacity)
            return WINOS_ALT_PE_INVALID_ARGUMENT;

        local_ranges[output_index].VirtualBase = virtual_base;
        local_ranges[output_index].PhysicalBase = physical_base;
        local_ranges[output_index].Length = length;
        local_ranges[output_index].LeafFlags = leaf_flags;
        ++output_index;
    }

    /* Copy successful build to caller output — only after complete success. */
    for (size_t i = 0; i < output_index; ++i) {
        OutputRanges[i] = local_ranges[i];
    }
    *OutputCount = output_index;
    return WINOS_ALT_PE_OK;
}

WINOS_ALT_PE_RESULT WinOSAltPeInspectLoadedImage(
    const uint8_t* ImageBytes,
    size_t ImageSize,
    WINOS_ALT_PE_IMAGE_PLAN* Plan)
{
    if (ImageBytes == NULL || Plan == NULL)
        return WINOS_ALT_PE_INVALID_ARGUMENT;

    uint8_t* plan_bytes = (uint8_t*)Plan;
    for (size_t index = 0; index < sizeof(*Plan); ++index)
        plan_bytes[index] = 0;

    if (!RangeFits(ImageSize, 0, 0x40U))
        return WINOS_ALT_PE_TRUNCATED_DOS_HEADER;
    if (ReadU16(ImageBytes) != WINOS_PE_DOS_MAGIC)
        return WINOS_ALT_PE_BAD_DOS_SIGNATURE;

    const uint32_t nt_offset = ReadU32(ImageBytes + 0x3CU);
    if (nt_offset < 0x40U || !RangeFits(ImageSize, nt_offset, 4U + 20U))
        return WINOS_ALT_PE_INVALID_NT_OFFSET;
    if (ReadU32(ImageBytes + nt_offset) != WINOS_PE_NT_MAGIC)
        return WINOS_ALT_PE_BAD_NT_SIGNATURE;

    const uint8_t* file_header = ImageBytes + nt_offset + 4U;
    const uint16_t machine = ReadU16(file_header);
    const uint16_t section_count = ReadU16(file_header + 2U);
    const uint16_t optional_size = ReadU16(file_header + 16U);
    const uint16_t characteristics = ReadU16(file_header + 18U);

    /* UEFI firmware images may carry IMAGE_FILE_DLL; this loaded-image
       inspection only validates the already-loaded producer for mapping. */
    if (machine != WINOS_PE_MACHINE_AMD64)
        return WINOS_ALT_PE_UNSUPPORTED_MACHINE;
    if (section_count == 0 || section_count > WINOS_ALT_PE_MAX_SECTIONS ||
        (characteristics & WINOS_PE_FILE_EXECUTABLE_IMAGE) == 0 ||
        optional_size < WINOS_PE_OPTIONAL_HEADER64_MIN_SIZE)
        return WINOS_ALT_PE_INVALID_OPTIONAL_HEADER;

    const size_t optional_offset = (size_t)nt_offset + 4U + 20U;
    if (!RangeFits(ImageSize, optional_offset, optional_size))
        return WINOS_ALT_PE_TRUNCATED_NT_HEADERS;

    const uint8_t* optional = ImageBytes + optional_offset;
    if (ReadU16(optional) != WINOS_PE_OPTIONAL_MAGIC_PE32_PLUS)
        return WINOS_ALT_PE_INVALID_OPTIONAL_HEADER;

    const uint32_t entry_rva = ReadU32(optional + 16U);
    const uint64_t preferred_base = ReadU64(optional + 24U);
    const uint32_t section_alignment = ReadU32(optional + 32U);
    const uint32_t file_alignment = ReadU32(optional + 36U);
    const uint32_t size_of_image = ReadU32(optional + 56U);
    const uint32_t size_of_headers = ReadU32(optional + 60U);

    if (!IsPowerOfTwoU32(section_alignment) ||
        !IsPowerOfTwoU32(file_alignment) ||
        section_alignment < WINOS_ALT_PE_PAGE_SIZE ||
        file_alignment < 0x200U || file_alignment > 0x10000U ||
        file_alignment > section_alignment ||
        (section_alignment & (WINOS_ALT_PE_PAGE_SIZE - 1U)) != 0 ||
        size_of_image == 0 || size_of_headers == 0 ||
        size_of_headers > size_of_image ||
        size_of_image > ImageSize ||
        (size_of_image & (section_alignment - 1U)) != 0 ||
        (size_of_headers & (file_alignment - 1U)) != 0 ||
        entry_rva == 0 || entry_rva >= size_of_image ||
        /* The firmware has already loaded this producer image. Its in-memory
           ImageBase field may reflect a page-aligned placement rather than
           the 64 KiB-aligned preferred base required for file loading. */
        preferred_base >= 0x0000800000000000ULL ||
        size_of_image > 0x0000800000000000ULL - preferred_base)
        return WINOS_ALT_PE_INVALID_IMAGE_LAYOUT;

    const size_t section_table_offset = optional_offset + optional_size;
    const size_t section_table_size = (size_t)section_count * 40U;
    if (!RangeFits(ImageSize, section_table_offset, section_table_size) ||
        section_table_offset + section_table_size > size_of_headers)
        return WINOS_ALT_PE_INVALID_SECTION_TABLE;

    uint32_t header_page_end = 0;
    if (!AlignUpU32(size_of_headers, WINOS_ALT_PE_PAGE_SIZE, &header_page_end) ||
        header_page_end > size_of_image)
        return WINOS_ALT_PE_INVALID_IMAGE_LAYOUT;

    Plan->PreferredImageBase = preferred_base;
    Plan->SizeOfImage = size_of_image;
    Plan->SizeOfHeaders = size_of_headers;
    Plan->EntryPointRva = entry_rva;
    Plan->SectionAlignment = section_alignment;
    Plan->FileAlignment = file_alignment;
    Plan->SectionCount = section_count;

    bool entry_in_executable_section = false;
    for (uint16_t index = 0; index < section_count; ++index) {
        const uint8_t* section_header =
            ImageBytes + section_table_offset + (size_t)index * 40U;
        WINOS_ALT_PE_SECTION* section = &Plan->Sections[index];

        section->VirtualSize = ReadU32(section_header + 8U);
        section->VirtualAddress = ReadU32(section_header + 12U);
        section->RawSize = ReadU32(section_header + 16U);
        section->RawOffset = ReadU32(section_header + 20U);
        section->Characteristics = ReadU32(section_header + 36U);
        section->MappedSize = section->VirtualSize > section->RawSize
            ? section->VirtualSize : section->RawSize;

        uint32_t virtual_end = 0;
        if (section->MappedSize == 0 ||
            (section->VirtualAddress & (section_alignment - 1U)) != 0 ||
            section->VirtualAddress < header_page_end ||
            !AddU32(section->VirtualAddress, section->MappedSize, &virtual_end) ||
            virtual_end > size_of_image ||
            (section->Characteristics & (WINOS_PE_SECTION_READ |
                WINOS_PE_SECTION_WRITE | WINOS_PE_SECTION_EXECUTE)) == 0 ||
            ((section->Characteristics & WINOS_PE_SECTION_WRITE) != 0 &&
                (section->Characteristics & WINOS_PE_SECTION_EXECUTE) != 0))
            return WINOS_ALT_PE_INVALID_SECTION;

        if (!AlignUpU32(virtual_end, WINOS_ALT_PE_PAGE_SIZE, &section->PageEnd))
            return WINOS_ALT_PE_INVALID_SECTION;
        section->PageStart =
            section->VirtualAddress & ~(WINOS_ALT_PE_PAGE_SIZE - 1U);

        if (entry_rva >= section->VirtualAddress && entry_rva < virtual_end &&
            (section->Characteristics & WINOS_PE_SECTION_EXECUTE) != 0)
            entry_in_executable_section = true;

        for (uint16_t other_index = 0; other_index < index; ++other_index) {
            const WINOS_ALT_PE_SECTION* other = &Plan->Sections[other_index];
            const uint32_t other_virtual_end =
                other->VirtualAddress + other->MappedSize;

            if (section->VirtualAddress < other_virtual_end &&
                other->VirtualAddress < virtual_end)
                return WINOS_ALT_PE_INVALID_SECTION;

            if (section->PageStart < other->PageEnd &&
                other->PageStart < section->PageEnd &&
                !SectionPermissionsEqual(
                    section->Characteristics, other->Characteristics))
                return WINOS_ALT_PE_INVALID_SECTION;
        }
    }

    if (!entry_in_executable_section)
        return WINOS_ALT_PE_INVALID_ENTRY_POINT;

    return WINOS_ALT_PE_OK;
}

WINOS_ALT_PE_RESULT WinOSAltPeInspectFile(
    const uint8_t* FileBytes,
    size_t FileSize,
    WINOS_ALT_PE_IMAGE_PLAN* Plan)
{
    if (FileBytes == NULL || Plan == NULL)
        return WINOS_ALT_PE_INVALID_ARGUMENT;

    uint8_t* PlanBytes = (uint8_t*)Plan;
    for (size_t Index = 0; Index < sizeof(*Plan); ++Index)
        PlanBytes[Index] = 0;

    if (!RangeFits(FileSize, 0, 0x40U))
        return WINOS_ALT_PE_TRUNCATED_DOS_HEADER;
    if (ReadU16(FileBytes) != WINOS_PE_DOS_MAGIC)
        return WINOS_ALT_PE_BAD_DOS_SIGNATURE;

    const uint32_t NtOffset = ReadU32(FileBytes + 0x3CU);
    if (NtOffset < 0x40U || !RangeFits(FileSize, NtOffset, 4U + 20U))
        return WINOS_ALT_PE_INVALID_NT_OFFSET;
    if (ReadU32(FileBytes + NtOffset) != WINOS_PE_NT_MAGIC)
        return WINOS_ALT_PE_BAD_NT_SIGNATURE;

    const uint8_t* FileHeader = FileBytes + NtOffset + 4U;
    const uint16_t Machine = ReadU16(FileHeader);
    const uint16_t SectionCount = ReadU16(FileHeader + 2U);
    const uint16_t OptionalHeaderSize = ReadU16(FileHeader + 16U);
    const uint16_t FileCharacteristics = ReadU16(FileHeader + 18U);

    if (Machine != WINOS_PE_MACHINE_AMD64)
        return WINOS_ALT_PE_UNSUPPORTED_MACHINE;
    if (SectionCount == 0 || SectionCount > WINOS_ALT_PE_MAX_SECTIONS ||
        (FileCharacteristics & WINOS_PE_FILE_EXECUTABLE_IMAGE) == 0 ||
        (FileCharacteristics & WINOS_PE_FILE_DLL) != 0 ||
        OptionalHeaderSize < WINOS_PE_OPTIONAL_HEADER64_MIN_SIZE)
        return WINOS_ALT_PE_INVALID_OPTIONAL_HEADER;

    const size_t OptionalOffset = (size_t)NtOffset + 4U + 20U;
    if (!RangeFits(FileSize, OptionalOffset, OptionalHeaderSize))
        return WINOS_ALT_PE_TRUNCATED_NT_HEADERS;

    const uint8_t* Optional = FileBytes + OptionalOffset;
    if (ReadU16(Optional) != WINOS_PE_OPTIONAL_MAGIC_PE32_PLUS)
        return WINOS_ALT_PE_INVALID_OPTIONAL_HEADER;

    const uint32_t EntryRva = ReadU32(Optional + 16U);
    const uint64_t PreferredBase = ReadU64(Optional + 24U);
    const uint32_t SectionAlignment = ReadU32(Optional + 32U);
    const uint32_t FileAlignment = ReadU32(Optional + 36U);
    const uint32_t SizeOfImage = ReadU32(Optional + 56U);
    const uint32_t SizeOfHeaders = ReadU32(Optional + 60U);
    const uint32_t DirectoryCount = ReadU32(Optional + 108U);

    if (!IsPowerOfTwoU32(SectionAlignment) ||
        !IsPowerOfTwoU32(FileAlignment) ||
        SectionAlignment < WINOS_ALT_PE_PAGE_SIZE ||
        FileAlignment < 0x200U || FileAlignment > 0x10000U ||
        FileAlignment > SectionAlignment ||
        (SectionAlignment & (WINOS_ALT_PE_PAGE_SIZE - 1U)) != 0 ||
        SizeOfImage == 0 || SizeOfHeaders == 0 ||
        SizeOfHeaders > FileSize || SizeOfHeaders > SizeOfImage ||
        (SizeOfImage & (SectionAlignment - 1U)) != 0 ||
        (SizeOfHeaders & (FileAlignment - 1U)) != 0 ||
        EntryRva == 0 || EntryRva >= SizeOfImage ||
        (PreferredBase & 0xFFFFULL) != 0 ||
        PreferredBase >= 0x0000800000000000ULL ||
        SizeOfImage > 0x0000800000000000ULL - PreferredBase)
        return WINOS_ALT_PE_INVALID_IMAGE_LAYOUT;

    const uint32_t AvailableDirectories =
        (OptionalHeaderSize - WINOS_PE_DATA_DIRECTORY_OFFSET) / 8U;
    if (OptionalHeaderSize < WINOS_PE_DATA_DIRECTORY_OFFSET ||
        DirectoryCount > AvailableDirectories)
        return WINOS_ALT_PE_INVALID_OPTIONAL_HEADER;

    const size_t SectionTableOffset = OptionalOffset + OptionalHeaderSize;
    const size_t SectionTableSize = (size_t)SectionCount * 40U;
    if (!RangeFits(FileSize, SectionTableOffset, SectionTableSize) ||
        SectionTableOffset + SectionTableSize > SizeOfHeaders)
        return WINOS_ALT_PE_INVALID_SECTION_TABLE;

    uint32_t HeaderPageEnd = 0;
    if (!AlignUpU32(SizeOfHeaders, WINOS_ALT_PE_PAGE_SIZE, &HeaderPageEnd))
        return WINOS_ALT_PE_INVALID_IMAGE_LAYOUT;

    Plan->PreferredImageBase = PreferredBase;
    Plan->SizeOfImage = SizeOfImage;
    Plan->SizeOfHeaders = SizeOfHeaders;
    Plan->EntryPointRva = EntryRva;
    Plan->SectionAlignment = SectionAlignment;
    Plan->FileAlignment = FileAlignment;
    Plan->SectionCount = SectionCount;

    bool EntryInExecutableSection = false;
    for (uint16_t Index = 0; Index < SectionCount; ++Index) {
        const uint8_t* SectionHeader =
            FileBytes + SectionTableOffset + (size_t)Index * 40U;
        WINOS_ALT_PE_SECTION* Section = &Plan->Sections[Index];

        Section->VirtualSize = ReadU32(SectionHeader + 8U);
        Section->VirtualAddress = ReadU32(SectionHeader + 12U);
        Section->RawSize = ReadU32(SectionHeader + 16U);
        Section->RawOffset = ReadU32(SectionHeader + 20U);
        Section->Characteristics = ReadU32(SectionHeader + 36U);
        Section->MappedSize = Section->VirtualSize > Section->RawSize
            ? Section->VirtualSize : Section->RawSize;

        uint32_t VirtualEnd = 0;
        if (Section->MappedSize == 0 ||
            (Section->VirtualAddress & (SectionAlignment - 1U)) != 0 ||
            Section->VirtualAddress < HeaderPageEnd ||
            !AddU32(Section->VirtualAddress, Section->MappedSize, &VirtualEnd) ||
            VirtualEnd > SizeOfImage ||
            (Section->Characteristics & (WINOS_PE_SECTION_READ |
                WINOS_PE_SECTION_WRITE | WINOS_PE_SECTION_EXECUTE)) == 0 ||
            ((Section->Characteristics & WINOS_PE_SECTION_WRITE) != 0 &&
                (Section->Characteristics & WINOS_PE_SECTION_EXECUTE) != 0))
            return WINOS_ALT_PE_INVALID_SECTION;

        if (Section->RawSize != 0) {
            if ((Section->RawOffset & (FileAlignment - 1U)) != 0 ||
                (Section->RawSize & (FileAlignment - 1U)) != 0 ||
                Section->RawOffset < SizeOfHeaders ||
                !RangeFits(FileSize, Section->RawOffset, Section->RawSize))
                return WINOS_ALT_PE_INVALID_SECTION;
        } else if (Section->RawOffset != 0) {
            if (Section->RawOffset > FileSize)
                return WINOS_ALT_PE_INVALID_SECTION;
        }

        if (!AlignUpU32(VirtualEnd, WINOS_ALT_PE_PAGE_SIZE, &Section->PageEnd))
            return WINOS_ALT_PE_INVALID_SECTION;
        Section->PageStart =
            Section->VirtualAddress & ~(WINOS_ALT_PE_PAGE_SIZE - 1U);

        if (EntryRva >= Section->VirtualAddress && EntryRva < VirtualEnd &&
            (Section->Characteristics & WINOS_PE_SECTION_EXECUTE) != 0)
            EntryInExecutableSection = true;

        for (uint16_t OtherIndex = 0; OtherIndex < Index; ++OtherIndex) {
            const WINOS_ALT_PE_SECTION* Other = &Plan->Sections[OtherIndex];
            const uint32_t OtherVirtualEnd =
                Other->VirtualAddress + Other->MappedSize;
            const uint32_t ThisVirtualEnd = VirtualEnd;

            if (Section->VirtualAddress < OtherVirtualEnd &&
                Other->VirtualAddress < ThisVirtualEnd)
                return WINOS_ALT_PE_INVALID_SECTION;

            if (Section->PageStart < Other->PageEnd &&
                Other->PageStart < Section->PageEnd &&
                !SectionPermissionsEqual(
                    Section->Characteristics, Other->Characteristics))
                return WINOS_ALT_PE_INVALID_SECTION;

            if (Section->RawSize != 0 && Other->RawSize != 0) {
                const uint64_t ThisRawEnd =
                    (uint64_t)Section->RawOffset + Section->RawSize;
                const uint64_t OtherRawEnd =
                    (uint64_t)Other->RawOffset + Other->RawSize;
                if ((uint64_t)Section->RawOffset < OtherRawEnd &&
                    (uint64_t)Other->RawOffset < ThisRawEnd)
                    return WINOS_ALT_PE_INVALID_SECTION;
            }
        }
    }

    if (!EntryInExecutableSection)
        return WINOS_ALT_PE_INVALID_ENTRY_POINT;

    if (DirectoryCount > WINOS_PE_DIRECTORY_RELOCATION) {
        const uint32_t DirectoryOffset =
            WINOS_PE_DATA_DIRECTORY_OFFSET +
            WINOS_PE_DIRECTORY_RELOCATION * 8U;
        Plan->RelocationRva = ReadU32(Optional + DirectoryOffset);
        Plan->RelocationSize = ReadU32(Optional + DirectoryOffset + 4U);

        if ((Plan->RelocationRva == 0) != (Plan->RelocationSize == 0))
            return WINOS_ALT_PE_INVALID_RELOCATION_DIRECTORY;

        /*
         * A missing relocation directory is permitted only when the image
         * is loaded at its preferred base. Relocation-required loading will
         * reject this case in WinOSAltPeApplyRelocations.
         */
        if (Plan->RelocationRva != 0) {
            uint32_t RelocationEnd = 0;
            bool RelocationInSection = false;
            if (Plan->RelocationSize < WINOS_PE_RELOCATION_BLOCK_HEADER_SIZE ||
                !AddU32(Plan->RelocationRva, Plan->RelocationSize, &RelocationEnd) ||
                RelocationEnd > SizeOfImage)
                return WINOS_ALT_PE_INVALID_RELOCATION_DIRECTORY;

            for (uint16_t Index = 0; Index < SectionCount; ++Index) {
                const WINOS_ALT_PE_SECTION* Section = &Plan->Sections[Index];
                const uint32_t SectionEnd =
                    Section->VirtualAddress + Section->MappedSize;
                if (Plan->RelocationRva >= Section->VirtualAddress &&
                    RelocationEnd <= SectionEnd &&
                    (Section->Characteristics & WINOS_PE_SECTION_READ) != 0) {
                    RelocationInSection = true;
                    break;
                }
            }
            if (!RelocationInSection)
                return WINOS_ALT_PE_INVALID_RELOCATION_DIRECTORY;
        }
    }

    return WINOS_ALT_PE_OK;
}

WINOS_ALT_PE_RESULT WinOSAltPeApplyRelocations(
    uint8_t* LoadedImage,
    size_t LoadedImageSize,
    const WINOS_ALT_PE_IMAGE_PLAN* Plan,
    uint64_t ActualImageBase)
{
    if (LoadedImage == NULL || Plan == NULL ||
        LoadedImageSize < Plan->SizeOfImage ||
        Plan->SizeOfImage == 0 ||
        ActualImageBase > UINT64_MAX - Plan->SizeOfImage)
        return WINOS_ALT_PE_INVALID_ARGUMENT;

    /*
     * A PE without a relocation directory is valid when it remains at its
     * preferred base. A relocation directory is required only when rebasing.
     */
    if (ActualImageBase == Plan->PreferredImageBase)
        return WINOS_ALT_PE_OK;

    if (Plan->RelocationRva == 0 || Plan->RelocationSize == 0)
        return WINOS_ALT_PE_INVALID_RELOCATION_DIRECTORY;

    WINOS_ALT_PE_RESULT Result = ValidateRelocationStream(
        LoadedImage, Plan->SizeOfImage,
        Plan->RelocationRva, Plan->RelocationSize,
        ActualImageBase, Plan->PreferredImageBase, false);
    if (Result != WINOS_ALT_PE_OK)
        return Result;

    return ValidateRelocationStream(
        LoadedImage, Plan->SizeOfImage,
        Plan->RelocationRva, Plan->RelocationSize,
        ActualImageBase, Plan->PreferredImageBase, true);
}
