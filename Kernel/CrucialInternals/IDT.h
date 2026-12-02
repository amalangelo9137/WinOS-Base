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
// The hardware frame follows ErrorCode and may include old RSP/SS only
// when the CPU changes privilege level.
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
extern "C" [[noreturn]] void ExceptionDispatch(const ExceptionContext* context);
