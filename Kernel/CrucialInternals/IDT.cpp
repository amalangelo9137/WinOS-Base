#include "IDT.h"

namespace
{
    IDTEntry idt[256] = {};
    IDTDescriptor idtr = {};

    extern "C" void isr33(); // Keyboard IRQ stub
    extern "C" void isr44(); // Mouse IRQ stub

    void SetIDTGate(
        void* handler,
        uint8_t vector,
        uint8_t attributes,
        uint16_t selector)
    {
        const uint64_t address = reinterpret_cast<uint64_t>(handler);

        idt[vector].OffsetLow = static_cast<uint16_t>(address);
        idt[vector].Selector = selector;
        idt[vector].IST = 0;
        idt[vector].Attributes = attributes;
        idt[vector].OffsetMid = static_cast<uint16_t>(address >> 16);
        idt[vector].OffsetHigh = static_cast<uint32_t>(address >> 32);
        idt[vector].Reserved = 0;
    }
}

extern "C" void InitIDT()
{
    // Unconfigured entries remain not-present (Attributes == 0).
    // Install only the IRQ gates that have valid assembly stubs.
    idtr.Limit = static_cast<uint16_t>(sizeof(idt) - 1);
    idtr.Address = reinterpret_cast<uint64_t>(&idt[0]);

    SetIDTGate(reinterpret_cast<void*>(isr33), 33, 0x8E, 0x08);
    SetIDTGate(reinterpret_cast<void*>(isr44), 44, 0x8E, 0x08);

    LoadIDT(&idtr);
}
