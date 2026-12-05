#pragma once

#include <WinOS/Graphics/Graphics.h>
#include "../../Boot/WinOSBootProtocol.h"

namespace WinOS::Graphics
{
	// Initialize the SDK framebuffer from the producer-neutral boot descriptor.
	bool Initialize(const WINOS_FRAMEBUFFER& descriptor);
}
