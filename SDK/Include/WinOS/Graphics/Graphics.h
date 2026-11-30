#pragma once

#include <WinOS/Graphics/Framebuffer.h>

namespace WinOS::Graphics
{
    // Returns the framebuffer currently provided by the kernel.
    const Framebuffer& GetFramebuffer();

    // Writes a pixel to the framebuffer.
    // Returns false if the framebuffer is unavailable or the coordinates are invalid.
    bool WritePixel(uint32_t x, uint32_t y, Color color);
}
