#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>

#define IMAGE_DOS_SIGNATURE 0x5A4D
#define IMAGE_NT_SIGNATURE 0x00004550
#define IMAGE_NT_OPTIONAL_HDR64_MAGIC 0x20B
#define IMAGE_FILE_MACHINE_AMD64 0x8664
#define IMAGE_DIRECTORY_ENTRY_BASERELOC 5

#pragma pack(push, 1)
typedef struct _IMAGE_DOS_HEADER {
    uint16_t e_magic;
    uint16_t e_cblp;
    uint16_t e_cp;
    uint16_t e_crlc;
    uint16_t e_cparhdr;
    uint16_t e_minalloc;
    uint16_t e_maxalloc;
    uint16_t e_ss;
    uint16_t e_sp;
    uint16_t e_csum;
    uint16_t e_ip;
    uint16_t e_cs;
    uint16_t e_lfarlc;
    uint16_t e_ovno;
    uint16_t e_res[4];
    uint16_t e_oemid;
    uint16_t e_oeminfo;
    uint16_t e_res2[10];
    int32_t e_lfanew;
} IMAGE_DOS_HEADER;

typedef struct _IMAGE_FILE_HEADER {
    uint16_t Machine;
    uint16_t NumberOfSections;
    uint32_t TimeDateStamp;
    uint32_t PointerToSymbolTable;
    uint32_t NumberOfSymbols;
    uint16_t SizeOfOptionalHeader;
    uint16_t Characteristics;
} IMAGE_FILE_HEADER;

typedef struct _IMAGE_DATA_DIRECTORY {
    uint32_t VirtualAddress;
    uint32_t Size;
} IMAGE_DATA_DIRECTORY;

typedef struct _IMAGE_OPTIONAL_HEADER64 {
    uint16_t Magic;
    uint8_t MajorLinkerVersion;
    uint8_t MinorLinkerVersion;
    uint32_t SizeOfCode;
    uint32_t SizeOfInitializedData;
    uint32_t SizeOfUninitializedData;
    uint32_t AddressOfEntryPoint;
    uint32_t BaseOfCode;
    uint64_t ImageBase;
    uint32_t SectionAlignment;
    uint32_t FileAlignment;
    uint16_t MajorOperatingSystemVersion;
    uint16_t MinorOperatingSystemVersion;
    uint16_t MajorImageVersion;
    uint16_t MinorImageVersion;
    uint16_t MajorSubsystemVersion;
    uint16_t MinorSubsystemVersion;
    uint32_t Win32VersionValue;
    uint32_t SizeOfImage;
    uint32_t SizeOfHeaders;
    uint32_t CheckSum;
    uint16_t Subsystem;
    uint16_t DllCharacteristics;
    uint64_t SizeOfStackReserve;
    uint64_t SizeOfStackCommit;
    uint64_t SizeOfHeapReserve;
    uint64_t SizeOfHeapCommit;
    uint32_t LoaderFlags;
    uint32_t NumberOfRvaAndSizes;
    IMAGE_DATA_DIRECTORY DataDirectory[16];
} IMAGE_OPTIONAL_HEADER64;

typedef struct _IMAGE_NT_HEADERS64 {
    uint32_t Signature;
    IMAGE_FILE_HEADER FileHeader;
    IMAGE_OPTIONAL_HEADER64 OptionalHeader;
} IMAGE_NT_HEADERS64;

typedef struct _IMAGE_SECTION_HEADER {
    uint8_t Name[8];
    union {
        uint32_t PhysicalAddress;
        uint32_t VirtualSize;
    } Misc;
    uint32_t VirtualAddress;
    uint32_t SizeOfRawData;
    uint32_t PointerToRawData;
    uint32_t PointerToRelocations;
    uint32_t PointerToLinenumbers;
    uint16_t NumberOfRelocations;
    uint16_t NumberOfLinenumbers;
    uint32_t Characteristics;
} IMAGE_SECTION_HEADER;

typedef struct _IMAGE_BASE_RELOCATION {
    uint32_t VirtualAddress;
    uint32_t SizeOfBlock;
} IMAGE_BASE_RELOCATION;
#pragma pack(pop)

int main(int argc, char** argv) {
    if (argc != 2) {
        fprintf(stderr, "Usage: %s <pe_file>\n", argv[0]);
        return 1;
    }

    FILE* f = fopen(argv[1], "rb");
    if (!f) {
        fprintf(stderr, "Failed to open %s\n", argv[1]);
        return 1;
    }

    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);

    uint8_t* data = malloc(size);
    if (!data) {
        fprintf(stderr, "OOM\n");
        fclose(f);
        return 1;
    }
    fread(data, 1, size, f);
    fclose(f);

    IMAGE_DOS_HEADER* dos = (IMAGE_DOS_HEADER*)data;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) {
        fprintf(stderr, "Bad DOS signature\n");
        free(data);
        return 1;
    }

    IMAGE_NT_HEADERS64* nt = (IMAGE_NT_HEADERS64*)(data + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) {
        fprintf(stderr, "Bad NT signature\n");
        free(data);
        return 1;
    }

    if (nt->FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64) {
        fprintf(stderr, "Not AMD64\n");
        free(data);
        return 1;
    }

    if (nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) {
        fprintf(stderr, "Not PE32+\n");
        free(data);
        return 1;
    }

    printf("File: %s\n", argv[1]);
    printf("Size: %ld bytes\n", size);
    printf("Sections: %d\n", nt->FileHeader.NumberOfSections);
    printf("SizeOfImage: 0x%x\n", nt->OptionalHeader.SizeOfImage);
    printf("SizeOfHeaders: 0x%x\n", nt->OptionalHeader.SizeOfHeaders);
    printf("SectionAlignment: 0x%x\n", nt->OptionalHeader.SectionAlignment);
    printf("FileAlignment: 0x%x\n", nt->OptionalHeader.FileAlignment);
    printf("ImageBase: 0x%llx\n", nt->OptionalHeader.ImageBase);

    IMAGE_DATA_DIRECTORY* reloc_dir = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_BASERELOC];
    printf("\nRelocation Directory:\n");
    printf("  VirtualAddress: 0x%x\n", reloc_dir->VirtualAddress);
    printf("  Size: 0x%x\n", reloc_dir->Size);

    IMAGE_SECTION_HEADER* sections = (IMAGE_SECTION_HEADER*)((uint8_t*)nt + 24 + nt->FileHeader.SizeOfOptionalHeader);
    printf("\nSections:\n");
    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++) {
        IMAGE_SECTION_HEADER* s = &sections[i];
        char name[9] = {0};
        memcpy(name, s->Name, 8);
        printf("  %s: VA=0x%x VS=0x%x RS=0x%x RawOff=0x%x Char=0x%x\n",
               name, s->VirtualAddress, s->Misc.VirtualSize, s->SizeOfRawData,
               s->PointerToRawData, s->Characteristics);
    }

    if (reloc_dir->VirtualAddress == 0 || reloc_dir->Size == 0) {
        printf("\nNo relocation directory\n");
        free(data);
        return 0;
    }

    // Find the section containing the relocation directory
    uint32_t reloc_raw_offset = 0;
    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++) {
        IMAGE_SECTION_HEADER* s = &sections[i];
        if (reloc_dir->VirtualAddress >= s->VirtualAddress &&
            reloc_dir->VirtualAddress < s->VirtualAddress + s->Misc.VirtualSize) {
            reloc_raw_offset = s->PointerToRawData + (reloc_dir->VirtualAddress - s->VirtualAddress);
            printf("\nRelocation directory in section %d at raw offset 0x%x\n", i, reloc_raw_offset);
            break;
        }
    }

    // Parse relocation blocks
    uint8_t* reloc_data = data + reloc_raw_offset;
    uint32_t reloc_remaining = reloc_dir->Size;

    int block_count = 0;
    int total_entries = 0;
    int dir64_count = 0;
    int max_block_entries = 0;
    int max_block_size = 0;

    printf("\nRelocation Blocks:\n");
    while (reloc_remaining >= sizeof(IMAGE_BASE_RELOCATION)) {
        IMAGE_BASE_RELOCATION* block = (IMAGE_BASE_RELOCATION*)reloc_data;

        if (block->SizeOfBlock < sizeof(IMAGE_BASE_RELOCATION)) {
            printf("  Block size too small\n");
            break;
        }
        if (block->SizeOfBlock > reloc_remaining) {
            printf("  Block exceeds remaining\n");
            break;
        }

        int entry_count = (block->SizeOfBlock - sizeof(IMAGE_BASE_RELOCATION)) / 2;
        printf("  Block %d: VA=0x%x Size=0x%x Entries=%d\n",
               block_count, block->VirtualAddress, block->SizeOfBlock, entry_count);

        uint16_t* entries = (uint16_t*)(reloc_data + sizeof(IMAGE_BASE_RELOCATION));
        for (int j = 0; j < entry_count; j++) {
            uint16_t entry = entries[j];
            int type = entry >> 12;
            int offset = entry & 0xFFF;
            if (type == 10) dir64_count++;  // DIR64
            total_entries++;
            // printf("    Type=%d Offset=0x%x TargetRVA=0x%x\n", type, offset, block->VirtualAddress + offset);
        }

        if (entry_count > max_block_entries) max_block_entries = entry_count;
        if (block->SizeOfBlock > max_block_size) max_block_size = block->SizeOfBlock;

        reloc_data += block->SizeOfBlock;
        reloc_remaining -= block->SizeOfBlock;
        block_count++;
    }

    printf("\nSummary:\n");
    printf("  Total blocks: %d\n", block_count);
    printf("  Total entries: %d\n", total_entries);
    printf("  DIR64 entries: %d\n", dir64_count);
    printf("  Max entries in block: %d\n", max_block_entries);
    printf("  Max block size: %d\n", max_block_size);

    free(data);
    return 0;
}