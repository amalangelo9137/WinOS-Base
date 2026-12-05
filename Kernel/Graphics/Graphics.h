#pragma once

#include <WinOS/Graphics/Graphics.h>
#include "../../Boot/LegacyBootConfig.h"

namespace WinOS::Graphics
{
	// Internal kernel initialization using the EFI-to-kernel boot contract.
	bool Initialize(const BOOT_CONFIG* config);
}