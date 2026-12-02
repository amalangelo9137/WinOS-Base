#include "GDT.h"

namespace
{
    constexpr uint64_t DoubleFaultStackSize = 16 * 1024;

    alignas(16) uint8_t DoubleFaultStack[DoubleFaultStackSize] = {};
    TaskStateSegment64 TSS = {};

    GDTTable DefaultGDT = {
        {0, 0, 0, 0x00, 0x00, 0}, // Null
        {0, 0, 0, 0x9A, 0xA0, 0}, // Kernel code: execute/read, 64-bit
        {0, 0, 0, 0x92, 0x80, 0}, // Kernel data: read/write
        {0, 0, 0, 0xF2, 0x80, 0}, // User data: read/write
        {0, 0, 0, 0xFA, 0xA0, 0}, // User code: execute/read, 64-bit
        {}                         // 64-bit TSS descriptor
    };

    void ConfigureTSSDescriptor()
    {
        const uint64_t base = reinterpret_cast<uint64_t>(&TSS);
        constexpr uint32_t limit = sizeof(TaskStateSegment64) - 1;

        GDTSystemEntry& entry = DefaultGDT.TSS;
        entry.LimitLow = static_cast<uint16_t>(limit);
        entry.BaseLow = static_cast<uint16_t>(base);
        entry.BaseMiddle = static_cast<uint8_t>(base >> 16);
        entry.Access = 0x89; // Present, DPL 0, available 64-bit TSS
        entry.FlagsLimitHigh = static_cast<uint8_t>((limit >> 16) & 0x0F);
        entry.BaseHigh = static_cast<uint8_t>(base >> 24);
        entry.BaseUpper = static_cast<uint32_t>(base >> 32);
        entry.Reserved = 0;
    }
}

extern "C" void InitGDT()
{
    // IST1 is reserved for double-fault entry and uses its own aligned stack.
    TSS = {};
    TSS.IST1 = reinterpret_cast<uint64_t>(
        DoubleFaultStack + DoubleFaultStackSize);
    TSS.IOPBOffset = sizeof(TaskStateSegment64);

    ConfigureTSSDescriptor();

    GDTDescriptor descriptor = {};
    descriptor.Size = sizeof(GDTTable) - 1;
    descriptor.Offset = reinterpret_cast<uint64_t>(&DefaultGDT);
    LoadGDT(&descriptor);
    LoadTaskRegister(WINOS_TSS_SELECTOR);
}
