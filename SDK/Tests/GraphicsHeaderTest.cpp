#include <WinOS/Graphics/Graphics.h>

void TestGraphicsAPI()
{
    const WinOS::Graphics::Framebuffer& framebuffer =
        WinOS::Graphics::GetFramebuffer();

    (void)framebuffer;

    const bool result =
        WinOS::Graphics::WritePixel(0, 0, 0xFFFFFFFF);

    (void)result;
}