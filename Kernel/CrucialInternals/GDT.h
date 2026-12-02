#pragma once
#include <stddef.h>
#include <stdint.h>

#pragma pack(push, 1)

struct GDTEntry {
    uint16_t LimitLow;
    uint16_t BaseLow;
    uint8_t  BaseMiddle;
    uint8_t  Access;
    uint8_t  Flags;
    uint8_t  BaseHigh;
};

struct GDTSystemEntry {
    uint16_t LimitLow;
    uint16_t BaseLow;
    uint8_t  BaseMiddle;
    uint8_t  Access;
    uint8_t  FlagsLimitHigh;
    uint8_t  BaseHigh;
    uint32_t BaseUpper;
    uint32_t Reserved;
};

struct GDTDescriptor {
    uint16_t Size;
    uint64_t Offset;
};

struct TaskStateSegment64 {
    uint32_t Reserved0;
    uint64_t RSP0;
    uint64_t RSP1;
    uint64_t RSP2;
    uint64_t Reserved1;
    uint64_t IST1;
    uint64_t IST2;
    uint64_t IST3;
    uint64_t IST4;
    uint64_t IST5;
    uint64_t IST6;
    uint64_t IST7;
    uint64_t Reserved2;
    uint16_t Reserved3;
    uint16_t IOPBOffset;
};

struct GDTTable {
    GDTEntry Null;             // Offset 0x00
    GDTEntry KernelCode;       // Offset 0x08
    GDTEntry KernelData;       // Offset 0x10
    GDTEntry UserData;         // Offset 0x18
    GDTEntry UserCode;         // Offset 0x20
    GDTSystemEntry TSS;        // Offset 0x28, occupies 16 bytes
};

#pragma pack(pop)

static_assert(sizeof(GDTEntry) == 8);
static_assert(sizeof(GDTSystemEntry) == 16);
static_assert(sizeof(GDTDescriptor) == 10);
static_assert(sizeof(TaskStateSegment64) == 104);
static_assert(offsetof(GDTTable, TSS) == 0x28);
static_assert(sizeof(GDTTable) == 0x38);

constexpr uint16_t WINOS_TSS_SELECTOR = 0x28;

extern "C" void LoadGDT(GDTDescriptor* gdtDescriptor);
extern "C" void LoadTaskRegister(uint16_t selector);
extern "C" void InitGDT();
