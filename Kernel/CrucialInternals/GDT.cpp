#include "GDT.h"

namespace
{
    GDTTable DefaultGDT = {
        {0, 0, 0, 0x00, 0x00, 0}, // Null
        {0, 0, 0, 0x9A, 0xA0, 0}, // Kernel code: execute/read, 64-bit
        {0, 0, 0, 0x92, 0x80, 0}, // Kernel data: read/write
        {0, 0, 0, 0xF2, 0x80, 0}, // User data: read/write
        {0, 0, 0, 0xFA, 0xA0, 0}  // User code: execute/read, 64-bit
    };
}

extern "C" void InitGDT()
{
    GDTDescriptor descriptor = {};
    descriptor.Size = sizeof(GDTTable) - 1;
    descriptor.Offset = reinterpret_cast<uint64_t>(&DefaultGDT);
    LoadGDT(&descriptor);
}
