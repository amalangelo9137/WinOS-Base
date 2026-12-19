#include <stddef.h>

/*
 * EFI-Alt is linked without the Microsoft C runtime. MSVC's Release
 * optimizer may lower byte-clear/copy loops to these standard symbols.
 * Keep small freestanding implementations available without importing CRT.
 *
 * Volatile byte accesses prevent the optimizer from folding these bodies
 * back into calls to memset/memcpy.
 */
#pragma function(memset, memcpy)

void* __cdecl memset(void* Destination, int Value, size_t Length)
{
    volatile unsigned char* destination =
        (volatile unsigned char*)Destination;
    const unsigned char value = (unsigned char)Value;
    void* const result = Destination;

    while (Length != 0) {
        *destination++ = value;
        --Length;
    }

    return result;
}

void* __cdecl memcpy(void* Destination, const void* Source, size_t Length)
{
    volatile unsigned char* destination =
        (volatile unsigned char*)Destination;
    const volatile unsigned char* source =
        (const volatile unsigned char*)Source;
    void* const result = Destination;

    while (Length != 0) {
        *destination++ = *source++;
        --Length;
    }

    return result;
}
