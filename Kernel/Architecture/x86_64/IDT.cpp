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

    volatile uint64_t ExpectedPageFaultErrorCode = 0;
    volatile uint64_t ExpectedPageFaultErrorMask = 0;
    volatile uint64_t ExpectedPageFaultAddress = 0;
    volatile uint64_t ExpectedPageFaultResume = 0;
    volatile uint32_t ExpectedPageFaultArmed = 0;
    volatile uint32_t ExpectedPageFaultObserved = 0;

    using InterruptHandler = void (*)();

    void SetIDTGate(
        InterruptHandler handler,
        uint8_t vector,
        uint8_t attributes,
        uint16_t selector,
        uint8_t ist = 0)
    {
        const uint64_t address = reinterpret_cast<uint64_t>(handler);

        idt[vector].OffsetLow = static_cast<uint16_t>(address);
        idt[vector].Selector = selector;
        idt[vector].IST = static_cast<uint8_t>(ist & 0x07);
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
    SetIDTGate(ExceptionISR8, 8, 0x8E, 0x08, 1);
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

namespace
{
    const char* GetExceptionName(uint64_t vector)
    {
        switch (vector)
        {
        case 0:  return "Divide Error";
        case 1:  return "Debug";
        case 2:  return "NMI";
        case 3:  return "Breakpoint";
        case 4:  return "Overflow";
        case 5:  return "BOUND Range Exceeded";
        case 6:  return "Invalid Opcode";
        case 7:  return "Device Not Available";
        case 8:  return "Double Fault";
        case 9:  return "Coprocessor Segment Overrun";
        case 10: return "Invalid TSS";
        case 11: return "Segment Not Present";
        case 12: return "Stack-Segment Fault";
        case 13: return "General Protection Fault";
        case 14: return "Page Fault";
        case 15: return "Reserved";
        case 16: return "x87 Floating-Point";
        case 17: return "Alignment Check";
        case 18: return "Machine Check";
        case 19: return "SIMD Floating-Point";
        case 20: return "Virtualization";
        case 21: return "Control Protection";
        case 22: return "Reserved";
        case 23: return "Reserved";
        case 24: return "Reserved";
        case 25: return "Reserved";
        case 26: return "Reserved";
        case 27: return "Reserved";
        case 28: return "Hypervisor Injection";
        case 29: return "VMM Communication";
        case 30: return "Security";
        case 31: return "Reserved";
        default: return "Unknown Exception";
        }
    }
}

extern "C"
{
    volatile ExceptionCrashRecord WinOSExceptionCrashRecord = {};
}

extern "C" bool ArmExpectedPageFault(
    uint64_t expected_error_code,
    uint64_t error_code_mask,
    uint64_t expected_fault_address,
    uint64_t resume_instruction_pointer)
{
    if (error_code_mask == 0 || expected_fault_address == 0 ||
        resume_instruction_pointer == 0 ||
        (expected_fault_address & 0xFFFULL) != 0 ||
        ExpectedPageFaultArmed != 0)
        return false;

    ExpectedPageFaultErrorCode = expected_error_code;
    ExpectedPageFaultErrorMask = error_code_mask;
    ExpectedPageFaultAddress = expected_fault_address;
    ExpectedPageFaultResume = resume_instruction_pointer;
    ExpectedPageFaultObserved = 0;
    ExpectedPageFaultArmed = 1;
    return true;
}

extern "C" bool CompleteExpectedPageFault()
{
    const bool observed = ExpectedPageFaultObserved != 0;
    ExpectedPageFaultArmed = 0;
    ExpectedPageFaultObserved = 0;
    ExpectedPageFaultErrorCode = 0;
    ExpectedPageFaultErrorMask = 0;
    ExpectedPageFaultAddress = 0;
    ExpectedPageFaultResume = 0;
    return observed;
}

extern "C" bool ExceptionDispatch(ExceptionContext* context)
{
    if (context == nullptr)
        return false;

    if (context->Vector == 14 && ExpectedPageFaultArmed != 0)
    {
        const uint64_t fault_address = __readcr2();
        const uint64_t observed_error = context->ErrorCode;
        const bool expected =
            fault_address == ExpectedPageFaultAddress &&
            (observed_error & ExpectedPageFaultErrorMask) ==
                (ExpectedPageFaultErrorCode & ExpectedPageFaultErrorMask);

        ExpectedPageFaultArmed = 0;
        if (expected)
        {
            ExpectedPageFaultObserved = 1;
            context->RIP = ExpectedPageFaultResume;
            return true;
        }
    }

    // Publish the signature last so a debugger can distinguish a complete
    // crash record from a partially written one.
    volatile ExceptionCrashRecord& record = WinOSExceptionCrashRecord;
    record.Signature = 0;
    record.Vector = context->Vector;
    record.ErrorCode = context->ErrorCode;
    record.InstructionPointer = context->RIP;
    record.CodeSegment = context->CS;
    record.Flags = context->RFLAGS;
    record.Name = GetExceptionName(context->Vector);

    volatile ExceptionContext& saved = record.Context;
    saved.R15 = context->R15;
    saved.R14 = context->R14;
    saved.R13 = context->R13;
    saved.R12 = context->R12;
    saved.R11 = context->R11;
    saved.R10 = context->R10;
    saved.R9 = context->R9;
    saved.R8 = context->R8;
    saved.RDI = context->RDI;
    saved.RSI = context->RSI;
    saved.RBP = context->RBP;
    saved.RBX = context->RBX;
    saved.RDX = context->RDX;
    saved.RCX = context->RCX;
    saved.RAX = context->RAX;
    saved.Vector = context->Vector;
    saved.ErrorCode = context->ErrorCode;
    saved.RIP = context->RIP;
    saved.CS = context->CS;
    saved.RFLAGS = context->RFLAGS;

    record.Signature = WINOS_EXCEPTION_CRASH_SIGNATURE;

    return false;
}
