#pragma once

#include <Library/BasePrintLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <stdarg.h>

static inline VOID DebugWrite(CONST CHAR16* Format, VA_LIST Arguments)
{
    CHAR16 Buffer[1024];

    UnicodeVSPrint(Buffer, sizeof(Buffer), Format, Arguments);
    Buffer[sizeof(Buffer) / sizeof(Buffer[0]) - 1] = L'\0';
    gST->ConOut->OutputString(gST->ConOut, Buffer);
}

static inline VOID DebugPrint(CONST CHAR16* Format, ...)
{
    VA_LIST Arguments;
    VA_START(Arguments, Format);
    DebugWrite(Format, Arguments);
    VA_END(Arguments);
}

#define DEBUG_PRINT(Level, Format, ...) \
    DebugPrint(L"[" Level L"] " PROJ L"/" FILE L"/%a()/%d> " Format L"\r\n", \
        __FUNCTION__, __LINE__, ##__VA_ARGS__)

#define CONOUT_PRINT(Format, ...) \
    DebugPrint(Format L"\r\n", ##__VA_ARGS__)
