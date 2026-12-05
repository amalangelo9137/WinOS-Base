#pragma once

#include <stddef.h>
#include <stdint.h>

#pragma pack(push, 1)
struct IDTEntry {
    uint16_t OffsetLow;
    uint16_t Selector;
    uint8_t IST;
    uint8_t Attributes;
    uint16_t OffsetMid;
    uint32_t OffsetHigh;
    uint32_t Reserved;
};

struct IDTDescriptor {
    uint16_t Limit;
    uint64_t Address;
};
#pragma pack(pop)

static_assert(sizeof(IDTEntry) == 16);
static_assert(sizeof(IDTDescriptor) == 10);

// Layout produced by the exception assembly entry path.
// The hardware frame follows ErrorCode. The CPU also pushes old RSP/SS
// when an exception switches stacks through privilege change or an IST.
struct ExceptionContext {
    uint64_t R15;
    uint64_t R14;
    uint64_t R13;
    uint64_t R12;
    uint64_t R11;
    uint64_t R10;
    uint64_t R9;
    uint64_t R8;
    uint64_t RDI;
    uint64_t RSI;
    uint64_t RBP;
    uint64_t RBX;
    uint64_t RDX;
    uint64_t RCX;
    uint64_t RAX;
    uint64_t Vector;
    uint64_t ErrorCode;
    uint64_t RIP;
    uint64_t CS;
    uint64_t RFLAGS;
};

static_assert(sizeof(ExceptionContext) == 20 * sizeof(uint64_t));
static_assert(offsetof(ExceptionContext, Vector) == 15 * sizeof(uint64_t));
static_assert(offsetof(ExceptionContext, RIP) == 17 * sizeof(uint64_t));

extern "C" void InitIDT();
extern "C" void LoadIDT(const IDTDescriptor* idtDescriptor);
extern "C" bool ExceptionDispatch(ExceptionContext* context);
extern "C" bool ArmExpectedPageFault(
    uint64_t expected_error_code,
    uint64_t error_code_mask,
    uint64_t expected_fault_address,
    uint64_t resume_instruction_pointer);
extern "C" bool CompleteExpectedPageFault();
extern "C" void TriggerWriteProtectionFault(volatile uint8_t* address);
extern "C" void TriggerNxExecutionFault(void* address);
extern "C" void WriteProtectionFaultRecovery();
extern "C" void NxExecutionFaultRecovery();

struct ExceptionCrashRecord {
    uint64_t Signature;
    uint64_t Vector;
    uint64_t ErrorCode;
    uint64_t InstructionPointer;
    uint64_t CodeSegment;
    uint64_t Flags;
    const char* Name;
    ExceptionContext Context;
};

static_assert(offsetof(ExceptionCrashRecord, Context) == 7 * sizeof(uint64_t));

constexpr uint64_t WINOS_EXCEPTION_CRASH_SIGNATURE = 0x57494E4F53435253ULL;

extern "C" volatile ExceptionCrashRecord WinOSExceptionCrashRecord;
