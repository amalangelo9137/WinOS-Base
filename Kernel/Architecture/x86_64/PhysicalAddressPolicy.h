#pragma once

#include <stdint.h>
#include <intrin.h>

namespace WinOS::Architecture::X86_64
{
    /*
     * Returns the physical-address limit implemented by this processor.
     * The current four-level paging implementation supports the architectural
     * x86-64 encoding range up to 52 bits.
     */
    inline bool GetPhysicalAddressLimit(uint64_t* limit_exclusive)
    {
        if (limit_exclusive == nullptr)
            return false;

        int registers[4]{};
        __cpuid(registers, static_cast<int>(0x80000000U));
        const uint32_t maximum_extended_leaf =
            static_cast<uint32_t>(registers[0]);
        if (maximum_extended_leaf < 0x80000008U)
            return false;

        __cpuidex(registers, static_cast<int>(0x80000008U), 0);
        const uint32_t physical_address_bits =
            static_cast<uint32_t>(registers[0]) & 0xFFU;

        if (physical_address_bits < 36U || physical_address_bits > 52U)
            return false;

        *limit_exclusive = 1ULL << physical_address_bits;
        return true;
    }
}
