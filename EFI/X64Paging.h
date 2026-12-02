#pragma once

#include <stdint.h>

#define WINOS_X64_PAGE_SIZE 4096ULL
#define WINOS_X64_PAGE_MASK (WINOS_X64_PAGE_SIZE - 1)
#define WINOS_X64_ADDRESS_MASK 0x000FFFFFFFFFF000ULL
#define WINOS_X64_MAX_PHYSICAL_ADDRESS 0x0010000000000000ULL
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
        Tables->PagesUsed >= Tables->PagesCount)
        return FALSE;

    const EFI_PHYSICAL_ADDRESS Physical =
        Tables->PagesPhysical + Tables->PagesUsed * WINOS_X64_PAGE_SIZE;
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
        PhysicalAddress >= WINOS_X64_MAX_PHYSICAL_ADDRESS ||
        (PhysicalAddress & ~WINOS_X64_ADDRESS_MASK) != 0 ||
        (Flags & ~0x80000000000001FFULL) != 0 ||
        (Flags & 1ULL) == 0)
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
        if ((Existing & WINOS_X64_ADDRESS_MASK) != PhysicalAddress)
            return FALSE;
        Pt[PtIndex] = Existing | Flags;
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
        PhysicalEnd > WINOS_X64_MAX_PHYSICAL_ADDRESS)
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
        (Tables->RootPhysical & WINOS_X64_ADDRESS_MASK) | 0x3ULL;
    return TRUE;
}
