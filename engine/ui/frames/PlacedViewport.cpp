#include "engine/ui/frames/PlacedViewport.h"
#include "engine/graphics/device/CGxDevice.h"
#include "engine/graphics/device/Gx.h"

bool PlacedViewport::IsSeen(const CRect& screen) {
    return screen.minX < screen.maxX && screen.minY < screen.maxY && screen.minX < 1.0f && screen.maxX > 0.0f && screen.minY < 1.0f && screen.maxY > 0.0f;
}

void PlacedViewport::Set(const CRect& screen) {
    CRect window;
    g_theGxDevicePtr->CapsWindowSize(window);
    // A card takes a viewport at least as large as its largest texture.
    const auto most = static_cast<float>(g_theGxDevicePtr->Caps().m_texMaxSize[GxTex_2d]);

    if ((screen.maxX - screen.minX) * (window.maxX - window.minX) < most && (screen.maxY - screen.minY) * (window.maxY - window.minY) < most) {
        g_theGxDevicePtr->XformSetViewport(screen.minX, screen.maxX, screen.minY, screen.maxY, 0.0f, 1.0f);
    } else {
        GxXformSetViewport(screen.minX, screen.maxX, screen.minY, screen.maxY, 0.0f, 1.0f);
    }
}
