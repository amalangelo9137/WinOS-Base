#pragma once

#include <stdint.h>

#define WINOS_X64_PAGE_SIZE 4096ULL
#define WINOS_X64_PAGE_MASK (WINOS_X64_PAGE_SIZE - 1)
#define WINOS_X64_ADDRESS_MASK 0x000FFFFFFFFFF000ULL
static UINT64 WinOSX64MaxPhysicalAddressExclusive = 0;

static BOOLEAN WinOSX64DetectPhysicalAddressLimit(UINT64* Limit)
{
    if (Limit == NULL)
        return FALSE;

    UINT32 Eax = 0, Ebx = 0, Ecx = 0, Edx = 0;
    AsmCpuid(0x80000000U, &Eax, &Ebx, &Ecx, &Edx);
    if (Eax < 0x80000008U)
        return FALSE;

    AsmCpuid(0x80000008U, &Eax, &Ebx, &Ecx, &Edx);
    const UINT32 PhysicalAddressBits = Eax & 0xFFU;
    if (PhysicalAddressBits < 36U || PhysicalAddressBits > 52U)
        return FALSE;

    *Limit = 1ULL << PhysicalAddressBits;
    return TRUE;
}
#define WINOS_X64_RECURSIVE_INDEX 510U
#define WINOS_X64_INITIAL_TABLE_PAGES 128U

typedef struct WINOS_X64_PAGE_TABLES
{
    UINT64* Root;
    EFI_PHYSICAL_ADDRESS RootPhysical;
    EFI_PHYSICAL_ADDRESS PagesPhysical;
    UINTN PagesCount;
    UINTN PagesUsed;
} WINOS_X64_PAGE_TABLES;

static BOOLEAN WinOSX64IsCanonical(UINT64 Address)
{
    const UINT64 Upper = Address >> 48;
    return (Address & (1ULL << 47)) ? Upper == 0xFFFF : Upper == 0;
}

static BOOLEAN WinOSX64AllocateTable(
    WINOS_X64_PAGE_TABLES* Tables,
    UINT64** Table,
    EFI_PHYSICAL_ADDRESS* PhysicalAddress)
{
    if (Tables == NULL || Table == NULL || PhysicalAddress == NULL ||
        Tables->PagesUsed >= Tables->PagesCount ||
        Tables->PagesUsed >
            ((UINT64)-1 - Tables->PagesPhysical) / WINOS_X64_PAGE_SIZE)
        return FALSE;

    const EFI_PHYSICAL_ADDRESS Physical =
        Tables->PagesPhysical + Tables->PagesUsed * WINOS_X64_PAGE_SIZE;
    if (Physical >= WinOSX64MaxPhysicalAddressExclusive ||
        WINOS_X64_PAGE_SIZE >
            WinOSX64MaxPhysicalAddressExclusive - Physical)
        return FALSE;
    ++Tables->PagesUsed;

    UINT64* Memory = (UINT64*)(UINTN)Physical;
    SetMem(Memory, WINOS_X64_PAGE_SIZE, 0);

    *Table = Memory;
    *PhysicalAddress = Physical;
    return TRUE;
}

static BOOLEAN WinOSX64EnsureTable(
    WINOS_X64_PAGE_TABLES* Tables,
    UINT64* Parent,
    UINTN Index,
    UINT64** Child)
{
    if (Tables == NULL || Parent == NULL || Child == NULL || Index >= 512)
        return FALSE;

    UINT64 Entry = Parent[Index];
    if ((Entry & 1ULL) != 0)
    {
        if ((Entry & (1ULL << 7)) != 0)
            return FALSE;

        *Child = (UINT64*)(UINTN)(Entry & WINOS_X64_ADDRESS_MASK);
        return *Child != NULL;
    }

    UINT64* NewTable = NULL;
    EFI_PHYSICAL_ADDRESS NewPhysical = 0;
    if (!WinOSX64AllocateTable(Tables, &NewTable, &NewPhysical))
        return FALSE;

    Parent[Index] = (NewPhysical & WINOS_X64_ADDRESS_MASK) | 0x3ULL;
    *Child = NewTable;
    return TRUE;
}

static BOOLEAN WinOSX64MapPage(
    WINOS_X64_PAGE_TABLES* Tables,
    UINT64 VirtualAddress,
    UINT64 PhysicalAddress,
    UINT64 Flags)
{
    if (Tables == NULL || Tables->Root == NULL ||
        !WinOSX64IsCanonical(VirtualAddress) ||
        (VirtualAddress & WINOS_X64_PAGE_MASK) != 0 ||
        (PhysicalAddress & WINOS_X64_PAGE_MASK) != 0 ||
        PhysicalAddress >= WinOSX64MaxPhysicalAddressExclusive ||
        (PhysicalAddress & ~WINOS_X64_ADDRESS_MASK) != 0 ||
        (Flags & ~0x80000000000001FFULL) != 0 ||
        (Flags & 1ULL) == 0 ||
        ((Flags & (1ULL << 1)) != 0 &&
         (Flags & (1ULL << 63)) == 0))
        return FALSE;

    const UINTN Pml4Index = (UINTN)((VirtualAddress >> 39) & 0x1FF);
    const UINTN PdptIndex = (UINTN)((VirtualAddress >> 30) & 0x1FF);
    const UINTN PdIndex = (UINTN)((VirtualAddress >> 21) & 0x1FF);
    const UINTN PtIndex = (UINTN)((VirtualAddress >> 12) & 0x1FF);

    if (Pml4Index == WINOS_X64_RECURSIVE_INDEX)
        return FALSE;

    UINT64* Pdpt = NULL;
    if (!WinOSX64EnsureTable(Tables, Tables->Root, Pml4Index, &Pdpt))
        return FALSE;

    UINT64* Pd = NULL;
    if (!WinOSX64EnsureTable(Tables, Pdpt, PdptIndex, &Pd))
        return FALSE;

    UINT64* Pt = NULL;
    if (!WinOSX64EnsureTable(Tables, Pd, PdIndex, &Pt))
        return FALSE;

    const UINT64 Existing = Pt[PtIndex];
    if ((Existing & 1ULL) != 0)
    {
        /*
         * Permit only an exact duplicate mapping. Merging flags here could
         * silently broaden permissions (for example, read-only to writable).
         * EFI pool allocations may share a page, but current handoff ranges
         * map those shared pages with identical flags.
         */
        if ((Existing & WINOS_X64_ADDRESS_MASK) != PhysicalAddress ||
            (Existing & ~WINOS_X64_ADDRESS_MASK) != Flags)
            return FALSE;
        return TRUE;
    }

    Pt[PtIndex] = (PhysicalAddress & WINOS_X64_ADDRESS_MASK) | Flags;
    return TRUE;
}

/* Maps a byte range while preserving its page offset. */
static BOOLEAN WinOSX64MapRange(
    WINOS_X64_PAGE_TABLES* Tables,
    UINT64 VirtualAddress,
    UINT64 PhysicalAddress,
    UINT64 Size,
    UINT64 Flags)
{
    if (Size == 0 ||
        (VirtualAddress & WINOS_X64_PAGE_MASK) !=
            (PhysicalAddress & WINOS_X64_PAGE_MASK) ||
        VirtualAddress > UINT64_MAX - Size ||
        PhysicalAddress > UINT64_MAX - Size)
        return FALSE;

    const UINT64 VirtualEnd = VirtualAddress + Size;
    const UINT64 PhysicalEnd = PhysicalAddress + Size;
    if (VirtualEnd == 0 || PhysicalEnd == 0 ||
        !WinOSX64IsCanonical(VirtualAddress) ||
        !WinOSX64IsCanonical(VirtualEnd - 1) ||
        (VirtualAddress >> 48) != ((VirtualEnd - 1) >> 48) ||
        PhysicalEnd > WinOSX64MaxPhysicalAddressExclusive)
        return FALSE;

    const UINT64 FirstVirtual = VirtualAddress & ~WINOS_X64_PAGE_MASK;
    const UINT64 FirstPhysical = PhysicalAddress & ~WINOS_X64_PAGE_MASK;
    if (VirtualEnd > UINT64_MAX - WINOS_X64_PAGE_MASK)
        return FALSE;

    const UINT64 AlignedEnd =
        (VirtualEnd + WINOS_X64_PAGE_MASK) & ~WINOS_X64_PAGE_MASK;

    for (UINT64 Offset = 0; Offset < AlignedEnd - FirstVirtual;
         Offset += WINOS_X64_PAGE_SIZE)
    {
        if (!WinOSX64MapPage(
            Tables,
            FirstVirtual + Offset,
            FirstPhysical + Offset,
            Flags))
            return FALSE;
    }

    return TRUE;
}

/* Map the PE headers and each section with page-level W^X permissions. */
static BOOLEAN WinOSX64MapKernelImage(
    WINOS_X64_PAGE_TABLES* Tables,
    EFI_PHYSICAL_ADDRESS ImageBase,
    UINTN ImageSize,
    UINTN HeadersSize,
    const EFI_IMAGE_SECTION_HEADER* Sections,
    UINTN SectionCount)
{
    if (Tables == NULL || Sections == NULL || SectionCount == 0 ||
        (ImageBase & WINOS_X64_PAGE_MASK) != 0 ||
        ImageSize == 0 ||
        (ImageSize & WINOS_X64_PAGE_MASK) != 0 ||
        HeadersSize == 0 || HeadersSize > ImageSize ||
        HeadersSize > (UINTN)-1 - WINOS_X64_PAGE_MASK ||
        ImageSize > WinOSX64MaxPhysicalAddressExclusive ||
        ImageBase > WinOSX64MaxPhysicalAddressExclusive - ImageSize)
        return FALSE;

    const UINTN HeadersMappedSize =
        (HeadersSize + WINOS_X64_PAGE_MASK) & ~(UINTN)WINOS_X64_PAGE_MASK;
    if (HeadersMappedSize > ImageSize)
        return FALSE;

    /* PE headers are readable but never writable or executable. */
    if (!WinOSX64MapRange(
        Tables, ImageBase, ImageBase, HeadersMappedSize,
        1ULL | (1ULL << 63)))
        return FALSE;

    for (UINTN Index = 0; Index < SectionCount; ++Index)
    {
        const EFI_IMAGE_SECTION_HEADER* Section = &Sections[Index];
        UINTN Span = Section->Misc.VirtualSize;
        if (Section->SizeOfRawData > Span)
            Span = Section->SizeOfRawData;
        if (Span == 0)
            continue;

        if ((Section->VirtualAddress & WINOS_X64_PAGE_MASK) != 0 ||
            Section->VirtualAddress < HeadersMappedSize ||
            Span > (UINTN)-1 - WINOS_X64_PAGE_MASK)
            return FALSE;

        const UINTN MappedSpan =
            (Span + WINOS_X64_PAGE_MASK) & ~(UINTN)WINOS_X64_PAGE_MASK;
        if (Section->VirtualAddress > ImageSize ||
            MappedSpan > ImageSize - Section->VirtualAddress)
            return FALSE;

        const UINTN SectionEnd = Section->VirtualAddress + MappedSpan;

        /* Reject page sharing between sections with different permissions. */
        for (UINTN Previous = 0; Previous < Index; ++Previous)
        {
            UINTN PreviousSpan = Sections[Previous].Misc.VirtualSize;
            if (Sections[Previous].SizeOfRawData > PreviousSpan)
                PreviousSpan = Sections[Previous].SizeOfRawData;
            if (PreviousSpan == 0)
                continue;
            if (PreviousSpan > (UINTN)-1 - WINOS_X64_PAGE_MASK)
                return FALSE;

            const UINTN PreviousMappedSpan =
                (PreviousSpan + WINOS_X64_PAGE_MASK) &
                ~(UINTN)WINOS_X64_PAGE_MASK;
            if (Sections[Previous].VirtualAddress > ImageSize ||
                PreviousMappedSpan >
                    ImageSize - Sections[Previous].VirtualAddress)
                return FALSE;

            const UINTN PreviousStart = Sections[Previous].VirtualAddress;
            const UINTN PreviousEnd = PreviousStart + PreviousMappedSpan;
            if (Section->VirtualAddress < PreviousEnd &&
                PreviousStart < SectionEnd)
                return FALSE;
        }

        const UINT32 Characteristics = Section->Characteristics;
        const BOOLEAN Readable = (Characteristics & 0x40000000U) != 0;
        const BOOLEAN Writable = (Characteristics & 0x80000000U) != 0;
        const BOOLEAN Executable = (Characteristics & 0x20000000U) != 0;

        if (!Readable || (Writable && Executable))
            return FALSE;

        UINT64 Flags = 1ULL;
        if (Writable)
            Flags |= 1ULL << 1;
        if (!Executable)
            Flags |= 1ULL << 63;

        if (ImageBase > UINT64_MAX - Section->VirtualAddress ||
            !WinOSX64MapRange(
                Tables,
                ImageBase + Section->VirtualAddress,
                ImageBase + Section->VirtualAddress,
                Span,
                Flags))
            return FALSE;
    }

    return TRUE;
}

/*
 * Inspect the final four-level page tables directly. This validates the
 * permissions actually emitted by the loader, rather than only rechecking
 * the flags passed into the mapping functions.
 */
static BOOLEAN WinOSX64GetLeafEntry(
    const WINOS_X64_PAGE_TABLES* Tables,
    UINT64 VirtualAddress,
    UINT64* LeafEntry)
{
    if (Tables == NULL || Tables->Root == NULL || LeafEntry == NULL ||
        !WinOSX64IsCanonical(VirtualAddress))
        return FALSE;

    const UINTN Pml4Index = (UINTN)((VirtualAddress >> 39) & 0x1FF);
    const UINTN PdptIndex = (UINTN)((VirtualAddress >> 30) & 0x1FF);
    const UINTN PdIndex = (UINTN)((VirtualAddress >> 21) & 0x1FF);
    const UINTN PtIndex = (UINTN)((VirtualAddress >> 12) & 0x1FF);

    UINT64 Entry = Tables->Root[Pml4Index];
    if ((Entry & 1ULL) == 0 || (Entry & (1ULL << 7)) != 0 ||
        (Entry & (1ULL << 1)) == 0 || (Entry & (1ULL << 2)) != 0 ||
        (Entry & (1ULL << 63)) != 0)
        return FALSE;

    const UINT64* Pdpt = (const UINT64*)(UINTN)(Entry & WINOS_X64_ADDRESS_MASK);
    if (Pdpt == NULL)
        return FALSE;

    Entry = Pdpt[PdptIndex];
    if ((Entry & 1ULL) == 0 || (Entry & (1ULL << 7)) != 0 ||
        (Entry & (1ULL << 1)) == 0 || (Entry & (1ULL << 2)) != 0 ||
        (Entry & (1ULL << 63)) != 0)
        return FALSE;

    const UINT64* Pd = (const UINT64*)(UINTN)(Entry & WINOS_X64_ADDRESS_MASK);
    if (Pd == NULL)
        return FALSE;

    Entry = Pd[PdIndex];
    if ((Entry & 1ULL) == 0 || (Entry & (1ULL << 7)) != 0 ||
        (Entry & (1ULL << 1)) == 0 || (Entry & (1ULL << 2)) != 0 ||
        (Entry & (1ULL << 63)) != 0)
        return FALSE;

    const UINT64* Pt = (const UINT64*)(UINTN)(Entry & WINOS_X64_ADDRESS_MASK);
    if (Pt == NULL)
        return FALSE;

    Entry = Pt[PtIndex];
    if ((Entry & 1ULL) == 0)
        return FALSE;

    *LeafEntry = Entry;
    return TRUE;
}


/* Resolve a 4 KiB leaf-entry pointer without modifying the hierarchy. */
static BOOLEAN WinOSX64GetLeafEntryPointer(
    WINOS_X64_PAGE_TABLES* Tables,
    UINT64 VirtualAddress,
    UINT64** LeafEntry)
{
    if (Tables == NULL || Tables->Root == NULL || LeafEntry == NULL ||
        !WinOSX64IsCanonical(VirtualAddress) ||
        (VirtualAddress & WINOS_X64_PAGE_MASK) != 0)
        return FALSE;

    const UINTN Pml4Index = (UINTN)((VirtualAddress >> 39) & 0x1FF);
    const UINTN PdptIndex = (UINTN)((VirtualAddress >> 30) & 0x1FF);
    const UINTN PdIndex = (UINTN)((VirtualAddress >> 21) & 0x1FF);
    const UINTN PtIndex = (UINTN)((VirtualAddress >> 12) & 0x1FF);

    UINT64 Entry = Tables->Root[Pml4Index];
    if ((Entry & 1ULL) == 0 || (Entry & (1ULL << 7)) != 0)
        return FALSE;
    UINT64* Pdpt = (UINT64*)(UINTN)(Entry & WINOS_X64_ADDRESS_MASK);
    if (Pdpt == NULL)
        return FALSE;

    Entry = Pdpt[PdptIndex];
    if ((Entry & 1ULL) == 0 || (Entry & (1ULL << 7)) != 0)
        return FALSE;
    UINT64* Pd = (UINT64*)(UINTN)(Entry & WINOS_X64_ADDRESS_MASK);
    if (Pd == NULL)
        return FALSE;

    Entry = Pd[PdIndex];
    if ((Entry & 1ULL) == 0 || (Entry & (1ULL << 7)) != 0)
        return FALSE;
    UINT64* Pt = (UINT64*)(UINTN)(Entry & WINOS_X64_ADDRESS_MASK);
    if (Pt == NULL)
        return FALSE;

    *LeafEntry = &Pt[PtIndex];
    return TRUE;
}

/*
 * Remove an identity-mapped range from the not-yet-active provider tables.
 * Validate the entire range before clearing any leaf, so a mismatch cannot
 * leave a partially unmapped allocation. Intermediate tables are retained.
 */
static BOOLEAN WinOSX64UnmapIdentityRange(
    WINOS_X64_PAGE_TABLES* Tables,
    UINT64 VirtualAddress,
    UINT64 Size)
{
    if (Tables == NULL || Tables->Root == NULL || Size == 0 ||
        (VirtualAddress & WINOS_X64_PAGE_MASK) != 0 ||
        (Size & WINOS_X64_PAGE_MASK) != 0 ||
        VirtualAddress > UINT64_MAX - Size)
        return FALSE;

    const UINT64 End = VirtualAddress + Size;
    if (End == 0 || End > WinOSX64MaxPhysicalAddressExclusive ||
        !WinOSX64IsCanonical(VirtualAddress) ||
        !WinOSX64IsCanonical(End - 1) ||
        (VirtualAddress >> 48) != ((End - 1) >> 48))
        return FALSE;

    /* Pass one: prove every leaf is the expected identity mapping. */
    for (UINT64 Page = VirtualAddress; Page < End;
         Page += WINOS_X64_PAGE_SIZE)
    {
        UINT64* Leaf = NULL;
        if (!WinOSX64GetLeafEntryPointer(Tables, Page, &Leaf) ||
            (*Leaf & 1ULL) == 0 ||
            (*Leaf & WINOS_X64_ADDRESS_MASK) != Page)
            return FALSE;
    }

    /* Pass two: clear only the verified leaf entries. */
    for (UINT64 Page = VirtualAddress; Page < End;
         Page += WINOS_X64_PAGE_SIZE)
    {
        UINT64* Leaf = NULL;
        if (!WinOSX64GetLeafEntryPointer(Tables, Page, &Leaf))
            return FALSE;
        *Leaf = 0;
    }

    return TRUE;
}

static BOOLEAN WinOSX64IsPageMapped(
    const WINOS_X64_PAGE_TABLES* Tables,
    UINT64 VirtualAddress,
    BOOLEAN* Mapped)
{
    if (Tables == NULL || Tables->Root == NULL || Mapped == NULL ||
        !WinOSX64IsCanonical(VirtualAddress))
        return FALSE;

    const UINTN Pml4Index = (UINTN)((VirtualAddress >> 39) & 0x1FF);
    const UINTN PdptIndex = (UINTN)((VirtualAddress >> 30) & 0x1FF);
    const UINTN PdIndex = (UINTN)((VirtualAddress >> 21) & 0x1FF);
    const UINTN PtIndex = (UINTN)((VirtualAddress >> 12) & 0x1FF);

    UINT64 Entry = Tables->Root[Pml4Index];
    if ((Entry & 1ULL) == 0)
    {
        *Mapped = FALSE;
        return TRUE;
    }
    if ((Entry & (1ULL << 7)) != 0)
    {
        *Mapped = TRUE;
        return TRUE;
    }

    const UINT64* Pdpt =
        (const UINT64*)(UINTN)(Entry & WINOS_X64_ADDRESS_MASK);
    if (Pdpt == NULL)
        return FALSE;

    Entry = Pdpt[PdptIndex];
    if ((Entry & 1ULL) == 0)
    {
        *Mapped = FALSE;
        return TRUE;
    }
    if ((Entry & (1ULL << 7)) != 0)
    {
        *Mapped = TRUE;
        return TRUE;
    }

    const UINT64* Pd =
        (const UINT64*)(UINTN)(Entry & WINOS_X64_ADDRESS_MASK);
    if (Pd == NULL)
        return FALSE;

    Entry = Pd[PdIndex];
    if ((Entry & 1ULL) == 0)
    {
        *Mapped = FALSE;
        return TRUE;
    }
    if ((Entry & (1ULL << 7)) != 0)
    {
        *Mapped = TRUE;
        return TRUE;
    }

    const UINT64* Pt =
        (const UINT64*)(UINTN)(Entry & WINOS_X64_ADDRESS_MASK);
    if (Pt == NULL)
        return FALSE;

    *Mapped = (Pt[PtIndex] & 1ULL) != 0;
    return TRUE;
}

/* Verify that every page in a range has no present mapping. */
static BOOLEAN WinOSX64VerifyRangeUnmapped(
    const WINOS_X64_PAGE_TABLES* Tables,
    UINT64 VirtualAddress,
    UINT64 Size)
{
    if (Size == 0 ||
        (VirtualAddress & WINOS_X64_PAGE_MASK) != 0 ||
        (Size & WINOS_X64_PAGE_MASK) != 0 ||
        VirtualAddress > UINT64_MAX - Size)
        return FALSE;

    const UINT64 End = VirtualAddress + Size;
    if (End == 0 || !WinOSX64IsCanonical(VirtualAddress) ||
        !WinOSX64IsCanonical(End - 1) ||
        (VirtualAddress >> 48) != ((End - 1) >> 48))
        return FALSE;

    for (UINT64 Page = VirtualAddress; Page < End;
         Page += WINOS_X64_PAGE_SIZE)
    {
        BOOLEAN Mapped = FALSE;
        if (!WinOSX64IsPageMapped(Tables, Page, &Mapped) || Mapped)
            return FALSE;
    }

    return TRUE;
}

static BOOLEAN WinOSX64VerifyRangePermissions(
    const WINOS_X64_PAGE_TABLES* Tables,
    UINT64 VirtualAddress,
    UINT64 Size,
    BOOLEAN Writable,
    BOOLEAN NoExecute,
    BOOLEAN CacheDisable)
{
    if (Size == 0 || VirtualAddress > UINT64_MAX - Size)
        return FALSE;

    const UINT64 End = VirtualAddress + Size;
    if (End == 0 || !WinOSX64IsCanonical(VirtualAddress) ||
        !WinOSX64IsCanonical(End - 1) ||
        (VirtualAddress >> 48) != ((End - 1) >> 48) ||
        End > UINT64_MAX - WINOS_X64_PAGE_MASK)
        return FALSE;

    const UINT64 FirstPage = VirtualAddress & ~WINOS_X64_PAGE_MASK;
    const UINT64 AlignedEnd = (End + WINOS_X64_PAGE_MASK) &
        ~WINOS_X64_PAGE_MASK;

    for (UINT64 Page = FirstPage; Page < AlignedEnd;
         Page += WINOS_X64_PAGE_SIZE)
    {
        UINT64 Entry = 0;
        if (!WinOSX64GetLeafEntry(Tables, Page, &Entry) ||
            (((Entry & (1ULL << 1)) != 0) != (Writable != FALSE)) ||
            (((Entry & (1ULL << 63)) != 0) != (NoExecute != FALSE)) ||
            (((Entry & (1ULL << 4)) != 0) != (CacheDisable != FALSE)) ||
            (Entry & (1ULL << 2)) != 0)
            return FALSE;
    }

    return TRUE;
}

static BOOLEAN WinOSX64VerifyKernelImagePermissions(
    const WINOS_X64_PAGE_TABLES* Tables,
    EFI_PHYSICAL_ADDRESS ImageBase,
    UINTN HeadersSize,
    const EFI_IMAGE_SECTION_HEADER* Sections,
    UINTN SectionCount)
{
    if (Sections == NULL || SectionCount == 0 ||
        !WinOSX64VerifyRangePermissions(
            Tables, ImageBase, HeadersSize, FALSE, TRUE, FALSE))
        return FALSE;

    for (UINTN Index = 0; Index < SectionCount; ++Index)
    {
        const EFI_IMAGE_SECTION_HEADER* Section = &Sections[Index];
        UINTN Span = Section->Misc.VirtualSize;
        if (Section->SizeOfRawData > Span)
            Span = Section->SizeOfRawData;
        if (Span == 0)
            continue;

        const UINT32 Characteristics = Section->Characteristics;
        const BOOLEAN Writable = (Characteristics & 0x80000000U) != 0;
        const BOOLEAN Executable = (Characteristics & 0x20000000U) != 0;
        if (!WinOSX64VerifyRangePermissions(
            Tables,
            ImageBase + Section->VirtualAddress,
            Span,
            Writable,
            !Executable,
            FALSE))
            return FALSE;
    }

    return TRUE;
}

static BOOLEAN WinOSX64InitializePageTables(
    WINOS_X64_PAGE_TABLES* Tables,
    const WINOS_BOOTSTRAP_MEMORY* Arena)
{
    if (Tables == NULL || Arena == NULL ||
        Arena->PageTablePoolSize < WINOS_X64_PAGE_SIZE ||
        (Arena->PhysicalAddress & WINOS_X64_PAGE_MASK) != 0 ||
        (Arena->VirtualAddress & WINOS_X64_PAGE_MASK) != 0 ||
        (Arena->PageTablePoolOffset & WINOS_X64_PAGE_MASK) != 0 ||
        Arena->PageTablePoolOffset > Arena->Size ||
        Arena->PageTablePoolSize > Arena->Size - Arena->PageTablePoolOffset)
        return FALSE;

    SetMem(Tables, sizeof(*Tables), 0);

    Tables->RootPhysical =
        Arena->PhysicalAddress + Arena->PageTablePoolOffset;
    Tables->Root = (UINT64*)(UINTN)(
        Arena->VirtualAddress + Arena->PageTablePoolOffset);

    EFI_PHYSICAL_ADDRESS MaximumAddress = 0x00007FFFFFFFFFFFULL;
    EFI_STATUS Status = gBS->AllocatePages(
        AllocateMaxAddress,
        EfiLoaderData,
        WINOS_X64_INITIAL_TABLE_PAGES,
        &MaximumAddress);
    Tables->PagesPhysical = MaximumAddress;
    if (EFI_ERROR(Status))
        return FALSE;

    Tables->PagesCount = WINOS_X64_INITIAL_TABLE_PAGES;
    Tables->PagesUsed = 0;

    SetMem(Tables->Root, WINOS_X64_PAGE_SIZE, 0);
    SetMem((void*)(UINTN)Tables->PagesPhysical,
        WINOS_X64_INITIAL_TABLE_PAGES * WINOS_X64_PAGE_SIZE, 0);

    Tables->Root[WINOS_X64_RECURSIVE_INDEX] =
        (Tables->RootPhysical & WINOS_X64_ADDRESS_MASK) |
        0x3ULL | (1ULL << 63);
    return TRUE;
}
