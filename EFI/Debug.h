#pragma once

#include <Library/BasePrintLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <stdarg.h>

static inline VOID DebugPrint(CONST CHAR16* Format, ...)
{
    CHAR16 Buffer[1024];
    VA_LIST Arguments;

    VA_START(Arguments, Format);
    UnicodeVSPrint(Buffer, sizeof(Buffer), Format, Arguments);
    VA_END(Arguments);

    Buffer[sizeof(Buffer) / sizeof(Buffer[0]) - 1] = L'\\0';
    gST->ConOut->OutputString(gST->ConOut, Buffer);
}

#define DEBUG_PRINT(Level, Format, ...) \
    DebugPrint(Format L"\\r\\n", ##__VA_ARGS__)
