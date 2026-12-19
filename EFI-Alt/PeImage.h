#ifndef WINOS_ALT_PE_IMAGE_H
#define WINOS_ALT_PE_IMAGE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Explicit dependency: X64 PTE constants and MAPPING_RANGE struct. */
#include "X64PageTables.h"

#define WINOS_ALT_PE_MAX_SECTIONS 96U
#define WINOS_ALT_PE_PAGE_SIZE 4096U

typedef struct WINOS_ALT_PE_SECTION {
    uint32_t VirtualAddress;
    uint32_t VirtualSize;
    uint32_t RawOffset;
    uint32_t RawSize;
    uint32_t Characteristics;
    uint32_t MappedSize;
    uint32_t PageStart;
    uint32_t PageEnd;
} WINOS_ALT_PE_SECTION;

typedef struct WINOS_ALT_PE_IMAGE_PLAN {
    uint64_t PreferredImageBase;
    uint32_t SizeOfImage;
    uint32_t SizeOfHeaders;
    uint32_t EntryPointRva;
    uint32_t SectionAlignment;
    uint32_t FileAlignment;
    uint32_t RelocationRva;
    uint32_t RelocationSize;
    uint16_t SectionCount;
    WINOS_ALT_PE_SECTION Sections[WINOS_ALT_PE_MAX_SECTIONS];
} WINOS_ALT_PE_IMAGE_PLAN;

typedef enum WINOS_ALT_PE_RESULT {
    WINOS_ALT_PE_OK = 0,
    WINOS_ALT_PE_INVALID_ARGUMENT,
    WINOS_ALT_PE_TRUNCATED_DOS_HEADER,
    WINOS_ALT_PE_BAD_DOS_SIGNATURE,
    WINOS_ALT_PE_INVALID_NT_OFFSET,
    WINOS_ALT_PE_TRUNCATED_NT_HEADERS,
    WINOS_ALT_PE_BAD_NT_SIGNATURE,
    WINOS_ALT_PE_UNSUPPORTED_MACHINE,
    WINOS_ALT_PE_INVALID_OPTIONAL_HEADER,
    WINOS_ALT_PE_INVALID_IMAGE_LAYOUT,
    WINOS_ALT_PE_INVALID_SECTION_TABLE,
    WINOS_ALT_PE_INVALID_SECTION,
    WINOS_ALT_PE_INVALID_ENTRY_POINT,
    WINOS_ALT_PE_INVALID_RELOCATION_DIRECTORY,
    WINOS_ALT_PE_INVALID_RELOCATION_BLOCK,
    WINOS_ALT_PE_UNSUPPORTED_RELOCATION,
    WINOS_ALT_PE_RELOCATION_OVERFLOW
} WINOS_ALT_PE_RESULT;

/*
 * Inspects an untrusted PE32+ AMD64 file without allocating memory or
 * modifying the input. The returned plan contains only validated scalar
 * metadata and a bounded copy of the section descriptors.
 */
WINOS_ALT_PE_RESULT WinOSAltPeInspectFile(
    const uint8_t* FileBytes,
    size_t FileSize,
    WINOS_ALT_PE_IMAGE_PLAN* Plan);

/*
 * Inspects an already-loaded PE32+ AMD64 image in memory. This is used for
 * the EFI-Alt image itself so its code/data sections can be retained with
 * their original W^X permissions after the producer installs its own CR3.
 * ImageSize is the firmware-reported loaded extent; no file offsets are read.
 */
WINOS_ALT_PE_RESULT WinOSAltPeInspectLoadedImage(
    const uint8_t* ImageBytes,
    size_t ImageSize,
    WINOS_ALT_PE_IMAGE_PLAN* Plan);

/*
 * Applies only IMAGE_REL_BASED_DIR64 relocations. The operation validates the
 * complete relocation stream before changing any target, so malformed input
 * cannot leave a partially relocated image.
 */
WINOS_ALT_PE_RESULT WinOSAltPeApplyRelocations(
    uint8_t* LoadedImage,
    size_t LoadedImageSize,
    const WINOS_ALT_PE_IMAGE_PLAN* Plan,
    uint64_t ActualImageBase);

/*
 * Builds an array of mapping ranges suitable for WinOSAltX64AnalyzeMappingPlan
 * from a validated PE image plan.
 *
 * The caller provides a validated WINOS_ALT_PE_IMAGE_PLAN (from either
 * WinOSAltPeInspectFile or WinOSAltPeInspectLoadedImage), the virtual base
 * where the image is loaded, and
 * the physical base where the image is loaded. The function produces
 * WINOS_ALT_X64_MAPPING_RANGE entries for:
 *   1. Headers range: [0, AlignUp(SizeOfHeaders, PAGE_SIZE)) — PRESENT | NX
 *   2. Each section: [PageStart, PageEnd) with flags derived from
 *      section Characteristics — PRESENT, WRITABLE if section writable,
 *      NX if not executable.
 *
 * Sections are sorted by PageStart before processing (input plan is not
 * modified). Adjacent ranges with identical VirtualBase/PhysicalBase
 * continuity and exact LeafFlags match are merged. Gaps are not bridged.
 *
 * Returns WINOS_ALT_PE_OK on success, or an error code. On error, OutputCount
 * is set to 0 and no output is written.
 *
 * OutputCapacity must be at least the number of ranges produced. The maximum
 * possible is SectionCount + 1 (headers). The caller should provide
 * WINOS_ALT_PE_MAX_SECTIONS + 1 entries.
 */
WINOS_ALT_PE_RESULT WinOSAltPeBuildMappingRanges(
    const WINOS_ALT_PE_IMAGE_PLAN* Plan,
    uint64_t LoadedImageVirtualBase,
    uint64_t LoadedImagePhysicalBase,
    WINOS_ALT_X64_MAPPING_RANGE* OutputRanges,
    size_t OutputCapacity,
    size_t* OutputCount);

#endif
