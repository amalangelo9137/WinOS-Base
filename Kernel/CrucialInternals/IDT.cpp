#include <intrin.h>

#include "IDT.h"

extern "C" void isr33(); // Keyboard IRQ stub
extern "C" void isr44(); // Mouse IRQ stub

extern "C" void ExceptionISR0();
extern "C" void ExceptionISR1();
extern "C" void ExceptionISR2();
extern "C" void ExceptionISR3();
extern "C" void ExceptionISR4();
extern "C" void ExceptionISR5();
extern "C" void ExceptionISR6();
extern "C" void ExceptionISR7();
extern "C" void ExceptionISR8();
extern "C" void ExceptionISR9();
extern "C" void ExceptionISR10();
extern "C" void ExceptionISR11();
extern "C" void ExceptionISR12();
extern "C" void ExceptionISR13();
extern "C" void ExceptionISR14();
extern "C" void ExceptionISR15();
extern "C" void ExceptionISR16();
extern "C" void ExceptionISR17();
extern "C" void ExceptionISR18();
extern "C" void ExceptionISR19();
extern "C" void ExceptionISR20();
extern "C" void ExceptionISR21();
extern "C" void ExceptionISR22();
extern "C" void ExceptionISR23();
extern "C" void ExceptionISR24();
extern "C" void ExceptionISR25();
extern "C" void ExceptionISR26();
extern "C" void ExceptionISR27();
extern "C" void ExceptionISR28();
extern "C" void ExceptionISR29();
extern "C" void ExceptionISR30();
extern "C" void ExceptionISR31();

namespace
{
    IDTEntry idt[256] = {};
    IDTDescriptor idtr = {};

    using InterruptHandler = void (*)();

    void SetIDTGate(
        InterruptHandler handler,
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
    idtr.Limit = static_cast<uint16_t>(sizeof(idt) - 1);
    idtr.Address = reinterpret_cast<uint64_t>(&idt[0]);

    SetIDTGate(ExceptionISR0, 0, 0x8E, 0x08);
    SetIDTGate(ExceptionISR1, 1, 0x8E, 0x08);
    SetIDTGate(ExceptionISR2, 2, 0x8E, 0x08);
    SetIDTGate(ExceptionISR3, 3, 0x8E, 0x08);
    SetIDTGate(ExceptionISR4, 4, 0x8E, 0x08);
    SetIDTGate(ExceptionISR5, 5, 0x8E, 0x08);
    SetIDTGate(ExceptionISR6, 6, 0x8E, 0x08);
    SetIDTGate(ExceptionISR7, 7, 0x8E, 0x08);
    SetIDTGate(ExceptionISR8, 8, 0x8E, 0x08);
    SetIDTGate(ExceptionISR9, 9, 0x8E, 0x08);
    SetIDTGate(ExceptionISR10, 10, 0x8E, 0x08);
    SetIDTGate(ExceptionISR11, 11, 0x8E, 0x08);
    SetIDTGate(ExceptionISR12, 12, 0x8E, 0x08);
    SetIDTGate(ExceptionISR13, 13, 0x8E, 0x08);
    SetIDTGate(ExceptionISR14, 14, 0x8E, 0x08);
    SetIDTGate(ExceptionISR15, 15, 0x8E, 0x08);
    SetIDTGate(ExceptionISR16, 16, 0x8E, 0x08);
    SetIDTGate(ExceptionISR17, 17, 0x8E, 0x08);
    SetIDTGate(ExceptionISR18, 18, 0x8E, 0x08);
    SetIDTGate(ExceptionISR19, 19, 0x8E, 0x08);
    SetIDTGate(ExceptionISR20, 20, 0x8E, 0x08);
    SetIDTGate(ExceptionISR21, 21, 0x8E, 0x08);
    SetIDTGate(ExceptionISR22, 22, 0x8E, 0x08);
    SetIDTGate(ExceptionISR23, 23, 0x8E, 0x08);
    SetIDTGate(ExceptionISR24, 24, 0x8E, 0x08);
    SetIDTGate(ExceptionISR25, 25, 0x8E, 0x08);
    SetIDTGate(ExceptionISR26, 26, 0x8E, 0x08);
    SetIDTGate(ExceptionISR27, 27, 0x8E, 0x08);
    SetIDTGate(ExceptionISR28, 28, 0x8E, 0x08);
    SetIDTGate(ExceptionISR29, 29, 0x8E, 0x08);
    SetIDTGate(ExceptionISR30, 30, 0x8E, 0x08);
    SetIDTGate(ExceptionISR31, 31, 0x8E, 0x08);

    // External IRQ gates are retained, but IRQ delivery is not enabled here.
    SetIDTGate(isr33, 33, 0x8E, 0x08);
    SetIDTGate(isr44, 44, 0x8E, 0x08);

    LoadIDT(&idtr);
}

extern "C" [[noreturn]] void ExceptionDispatch(const ExceptionContext* context)
{
    // The assembly entry passes a pointer to the complete saved CPU context.
    // Keep the frame untouched and stop here; diagnostics are added next.
    (void)context;

    for (;;)
        __halt();
}
