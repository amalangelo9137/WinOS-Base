#pragma once

#include <WinOS/Graphics/Graphics.h>
#include <Shared.h>

namespace WinOS::Graphics
{
    // Internal kernel initialization using the EFI-to-kernel boot contract.
    bool Initialize(const BOOT_CONFIG* config);
}
