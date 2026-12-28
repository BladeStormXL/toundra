#include "tools/render-bench/PictureBlur.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <limits>
#include <utility>
#include <vector>
#include "engine/graphics/device/CGxDevice.h"
#include "engine/graphics/device/Gx.h"
#include "engine/graphics/device/gpu-resources/CGxTex.h"
#include "engine/graphics/post-effects/FFX.h"
#include "engine/graphics/textures/Texture.h"
#include "engine/graphics/util/Gxu.h"
#include "engine/math/geometry/CRect.h"
#include "engine/math/geometry/CiRect.h"

namespace {

using ExpectFunction = void (*)(bool condition, const std::string& what);

const CImVector BLACK = { 0x00, 0x00, 0x00, 0xFF };
const CImVector WHITE = { 0xFF, 0xFF, 0xFF, 0xFF };
/// No channel of it is a whole number of the steps of another format.
const CImVector FLAT = { 0x37, 0x91, 0xC8, 0xFF };

CRect Area(float minX, float maxX, float minY, float maxY) {
    CRect area;
    area.minX = minX;
    area.maxX = maxX;
    area.minY = minY;
    area.maxY = maxY;
    return area;
}

const CRect WHOLE = Area(0.0f, 1.0f, 0.0f, 1.0f);
/// Its sides lie on no pixel of the usual sizes.
const CRect MIDDLE = Area(0.2103f, 0.7307f, 0.3011f, 0.8209f);

struct Picture {
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<CImVector> pixels;

    const CImVector& At(uint32_t x, uint32_t y) const { return this->pixels[y * this->width + x]; }
};

bool IsSame(const CImVector& a, const CImVector& b) {
    return a.r == b.r && a.g == b.g && a.b == b.b;
}

void SetViewport(const CRect& area) {
    g_theGxDevicePtr->XformSetViewport(area.minX, area.maxX, area.minY, area.maxY, 0.0f, 1.0f);
}

void Fill(const CRect& area, const CImVector& color, uint32_t buffers = GxBufferBit_Color) {
    SetViewport(area);
    GxSceneClear(buffers, color);
    SetViewport(WHOLE);
}

/// The back buffer, whatever the target is.
Picture Read() {
    CRect window = { 0.0f, 0.0f, 0.0f, 0.0f };
    g_theGxDevicePtr->CapsWindowSize(window);
    CiRect rect;
    rect.minX = 0;
    rect.minY = 0;
    rect.maxX = static_cast<int32_t>(window.maxX - window.minX);
    rect.maxY = static_cast<int32_t>(window.maxY - window.minY);
    TSGrowableArray<CImVector> pixels;
    GxReadPixels(rect, pixels);
    return { static_cast<uint32_t>(rect.maxX), static_cast<uint32_t>(rect.maxY), { pixels.Ptr(), pixels.Ptr() + pixels.Count() } };
}

/// The pixels of an area, as the device has them for a viewport.
std::vector<bool> PixelsOf(const CRect& area) {
    Fill(WHOLE, BLACK);
    Fill(area, WHITE);
    const Picture picture = Read();
    std::vector<bool> inside;

    for (const CImVector& pixel : picture.pixels) {
        inside.push_back(pixel.r > 0);
    }

    return inside;
}

void PaintNoise() {
    constexpr uint32_t COLUMNS = 48;
    constexpr uint32_t ROWS = 27;
    uint32_t number = 12345;

    for (uint32_t i = 0; i < COLUMNS * ROWS; i++) {
        number = number * 1664525 + 1013904223;
        const auto x = static_cast<float>(i % COLUMNS);
        const auto y = static_cast<float>(i / COLUMNS);
        Fill(Area(x / COLUMNS, (x + 1.0f) / COLUMNS, y / ROWS, (y + 1.0f) / ROWS), CImVector(static_cast<uint8_t>(number >> 8), static_cast<uint8_t>(number >> 16), static_cast<uint8_t>(number >> 24), 0xFF));
    }
}

/// How many pixels differ among those inside, or among the others.
uint32_t CountChanged(const Picture& a, const Picture& b, const std::vector<bool>& inside, bool isInside) {
    uint32_t changed = 0;

    for (size_t i = 0; i < a.pixels.size(); i++) {
        changed += inside[i] == isInside && !IsSame(a.pixels[i], b.pixels[i]);
    }

    return changed;
}

/// A picture over another one, through the depth of the middle of the scene.
void DrawSquare(float depth, const CImVector& color, CGxTex* texture = nullptr) {
    static const uint16_t INDICES[4] = { 0, 1, 2, 3 };
    const C3Vector places[4] = { { -1.0f, 1.0f, depth }, { -1.0f, -1.0f, depth }, { 1.0f, 1.0f, depth }, { 1.0f, -1.0f, depth } };
    CRect window = { 0.0f, 0.0f, 0.0f, 0.0f };
    g_theGxDevicePtr->CapsWindowSize(window);
    // The middle of a pixel is that of a texel, when the picture is as large as the target.
    const float halfX = 0.5f / window.maxX;
    const float halfY = 0.5f / window.maxY;
    const C2Vector coordinates[4] = { { halfX, halfY }, { halfX, 1.0f + halfY }, { 1.0f + halfX, halfY }, { 1.0f + halfX, 1.0f + halfY } };
    GxXformSetProjection(C44Matrix());
    GxXformSetView(C44Matrix());
    g_theGxDevicePtr->RsPush();
    GxRsSet(GxRs_Lighting, 0);
    GxRsSet(GxRs_Fog, 0);
    GxRsSet(GxRs_BlendingMode, GxBlend_Opaque);
    GxRsSet(GxRs_DepthTest, texture ? 0 : 1);
    GxRsSet(GxRs_DepthWrite, texture ? 0 : 1);
    GxRsSet(GxRs_Culling, 0);
    GxRsSet(GxRs_Multisample, 0);
    GxRsSet(GxRs_Texture0, texture);
    GxPrimLockVertexPtrs(4, places, sizeof(C3Vector), nullptr, 0, &color, 0, nullptr, 0, texture ? coordinates : nullptr, texture ? sizeof(C2Vector) : 0, nullptr, 0);
    GxDrawLockedElements(GxPrim_TriangleStrip, 4, INDICES);
    GxPrimUnlockVertexPtrs();
    g_theGxDevicePtr->RsPop();
}

/// Everything BlurPicture says it gives back.
struct DeviceState {
    std::vector<CGxStateBom> states;
    std::array<C44Matrix, 3> transforms;
    std::array<uint32_t, 2> levels;
    std::array<float, 6> viewport;
    std::array<const CGxTex*, 2> targets;
    uint32_t pushed;

    static DeviceState Now() {
        CGxDevice& device = *g_theGxDevicePtr;
        DeviceState now;

        for (uint32_t i = 0; i < GxRenderStates_Last; i++) {
            now.states.push_back(device.m_appRenderStates[i].mValue);
        }

        const CGxMatrixStack& view = device.m_xforms[GxXform_View];
        const CGxMatrixStack& world = device.m_xforms[GxXform_World];
        now.transforms = { device.m_projection, view.m_mtx[view.m_level], world.m_mtx[world.m_level] };
        now.levels = { view.m_level, world.m_level };
        now.viewport = { device.m_viewport.x.l, device.m_viewport.x.h, device.m_viewport.y.l, device.m_viewport.y.h, device.m_viewport.z.l, device.m_viewport.z.h };
        now.targets = { device.m_textureTarget[GxBuffers_Color].m_texture, device.m_textureTarget[GxBuffers_Depth].m_texture };
        now.pushed = device.RsStackOffset();
        return now;
    }

    /// @return what is not the same, or nothing
    std::string Changed(const DeviceState& other) const {
        std::string changed;
        changed += this->viewport == other.viewport ? "" : " viewport";
        changed += this->targets == other.targets ? "" : " targets";
        changed += this->pushed == other.pushed && this->levels == other.levels ? "" : " stacks";
        changed += memcmp(this->transforms.data(), other.transforms.data(), sizeof(this->transforms)) ? " transforms" : "";

        for (size_t i = 0; i < this->states.size(); i++) {
            const CGxStateBom& a = this->states[i];
            const CGxStateBom& b = other.states[i];
            const bool isSame = a.m_data.i[0] == b.m_data.i[0] && a.m_data.i[1] == b.m_data.i[1] && a.m_data.i[2] == b.m_data.i[2] && a.m_filler == b.m_filler;
            changed += isSame ? "" : " state " + std::to_string(i);
        }

        return changed;
    }
};

constexpr float RADII[] = { 0.0005f, 0.002f, 0.006f, 0.02f, 0.07f, 0.3f, 1.0f };

void CheckOutside(ExpectFunction expect, const std::string& format) {
    const std::vector<bool> inside = PixelsOf(MIDDLE);
    uint32_t outside = 0;
    uint32_t still = 0;
    uint32_t flat = 0;

    for (const float radius : RADII) {
        PaintNoise();
        const Picture before = Read();
        FFX::BlurPicture(MIDDLE, radius);
        const Picture after = Read();
        outside += CountChanged(before, after, inside, false);
        still += !CountChanged(before, after, inside, true);

        // All round one colour, as unlike it as can be.
        PaintNoise();
        Fill(MIDDLE, FLAT);
        const Picture plain = Read();
        FFX::BlurPicture(MIDDLE, radius);
        flat += CountChanged(plain, Read(), std::vector<bool>(inside.size(), true), true);
    }

    expect(!outside && !still, format + "outside of the area the picture is the same, inside it is not: " + std::to_string(outside) + " pixels changed outside, " + std::to_string(still) + " radii changed nothing");
    expect(!flat, format + "an area of one colour in a picture of all colours stays as it is, and so does the picture: " + std::to_string(flat) + " pixels changed");
}

void CheckNothing(ExpectFunction expect, const std::string& format) {
    PaintNoise();
    const Picture before = Read();
    const float none = std::numeric_limits<float>::quiet_NaN();

    for (const float radius : { 0.0f, -0.1f, none }) {
        FFX::BlurPicture(WHOLE, radius);
    }

    for (const CRect& area : { Area(0.5f, 0.5f, 0.2f, 0.8f), Area(0.7f, 0.3f, 0.2f, 0.8f), Area(0.2f, 0.8f, 0.8f, 0.2f), Area(1.0f, 1.5f, 0.0f, 1.0f), Area(-1.0f, 0.0f, 0.0f, 1.0f), Area(none, none, none, none) }) {
        FFX::BlurPicture(area, 0.05f);
    }

    expect(!CountChanged(before, Read(), std::vector<bool>(before.pixels.size(), true), true), format + "without a radius or without an area nothing changes");
}

/// An edge from black to white in the middle, across or down.
void CheckEdges(ExpectFunction expect, const std::string& format) {
    for (const bool isDown : { false, true }) {
        float last = 0.0f;

        for (const float radius : { 0.0005f, 0.001f, 0.002f, 0.0027f, 0.0029f, 0.004f, 0.0055f, 0.0057f, 0.01f, 0.02f, 0.04f, 0.08f }) {
            Fill(WHOLE, BLACK);
            Fill(isDown ? Area(0.0f, 1.0f, 0.0f, 0.5f) : Area(0.5f, 1.0f, 0.0f, 1.0f), WHITE);
            FFX::BlurPicture(WHOLE, radius);
            const Picture picture = Read();
            const uint32_t count = isDown ? picture.height : picture.width;
            const float wanted = radius * static_cast<float>(picture.height);
            const auto value = [&](uint32_t line, uint32_t at) { return static_cast<int32_t>(isDown ? picture.At(line, at).g : picture.At(at, line).g); };
            double sum = 0.0;
            double squares = 0.0;
            double total = 0.0;
            int32_t back = 0;
            float away = 0.0f;
            int32_t uneven = 0;

            for (uint32_t i = 0; i < count; i++) {
                const double place = static_cast<double>(i) - 0.5 * count;
                const double bell = 127.5 * (1.0 + std::erf((place + 0.5) / (wanted * std::sqrt(2.0))));
                away = std::max(away, static_cast<float>(std::fabs(value(100, i) - bell)));

                if (i) {
                    const int32_t step = value(100, i) - value(100, i - 1);
                    back = std::max(back, -step);
                    total += step;
                    sum += step * place;
                    squares += step * place * place;
                }

                // Every line is the same up to the sides, but for the last bit of what is between two texels.
                uneven = std::max({ uneven, std::abs(value(0, i) - value(100, i)), std::abs(value((isDown ? picture.width : picture.height) - 1, i) - value(100, i)) });
            }

            const double middle = sum / total;
            const auto spread = static_cast<float>(std::sqrt(std::max(squares / total - middle * middle, 0.0)));
            char text[256];
            snprintf(text, sizeof(text), "%san edge %s, radius %.4f: %.2f pixels wide for %.2f, its middle %.2f away, at most %.1f of 255 from the bell", format.c_str(), isDown ? "down" : "across", radius, spread, wanted, middle, away);
            // Under two pixels the picture has too few of them to follow a bell: a pixel shows its mean.
            const bool isBell = away <= (wanted < 2.0f ? 16.0f : 6.0f);
            expect(std::fabs(spread - wanted) <= 0.1f + 0.05f * wanted && std::fabs(middle) <= 0.1 + 0.02 * wanted && !back && uneven <= 1 && isBell && spread > last, text);
            last = spread;
        }
    }
}

void CheckTwice(ExpectFunction expect, const std::string& format) {
    const CRect first = Area(0.05f, 0.45f, 0.1f, 0.6f);
    const CRect second = Area(0.4f, 0.95f, 0.5f, 0.9f);
    PaintNoise();
    FFX::BlurPicture(first, 0.01f);
    const Picture one = Read();
    FFX::BlurPicture(second, 0.05f);
    const Picture apart = Read();
    PaintNoise();
    FFX::BlurPicture(first, 0.01f);
    FFX::BlurPicture(second, 0.05f);
    const Picture together = Read();
    const std::vector<bool> all(one.pixels.size(), true);
    expect(!CountChanged(apart, together, all, true) && !CountChanged(one, together, PixelsOf(second), false) && CountChanged(one, together, all, true) > 1000,
        format + "two in a frame, the second larger and over a part of the first, each do what they do alone");
}

void CheckSides(ExpectFunction expect, const std::string& format) {
    const CRect inside = Area(0.0f, 0.3f, 0.6f, 1.0f);
    PaintNoise();
    const Picture before = Read();
    FFX::BlurPicture(inside, 0.03f);
    const Picture cut = Read();
    PaintNoise();
    FFX::BlurPicture(Area(-0.2f, 0.3f, 0.6f, 1.4f), 0.03f);
    const Picture past = Read();
    const std::vector<bool> pixels = PixelsOf(inside);
    expect(!CountChanged(cut, past, std::vector<bool>(pixels.size(), true), true) && !CountChanged(before, past, pixels, false) && CountChanged(before, past, pixels, true) > 1000, format + "an area past two sides of the screen is blurred up to them");
}

void CheckState(ExpectFunction expect, const std::string& format) {
    SetViewport(WHOLE);
    GxSceneClear(GxBufferBit_Color | GxBufferBit_Depth, BLACK);
    DrawSquare(0.5f, WHITE);

    C44Matrix projection;
    GxuXformCreateOrtho(-3.0f, 5.0f, -7.0f, 2.0f, 0.1f, 90.0f, projection);
    C44Matrix view;
    view.d0 = 4.0f;
    C44Matrix world;
    world.d1 = -2.0f;
    CRect scissor = Area(0.1f, 0.2f, 0.1f, 0.2f);
    GxXformSetProjection(projection);
    GxXformSetView(view);
    GxXformPush(GxXform_World, world);
    // As a frame that is moved past the side of the screen.
    SetViewport(Area(-0.1f, 0.6f, 0.2f, 1.3f));
    g_theGxDevicePtr->SetScissor(scissor);
    g_theGxDevicePtr->RsPush();
    GxRsSet(GxRs_BlendingMode, GxBlend_Add);
    GxRsSet(GxRs_AlphaRef, 200);
    GxRsSet(GxRs_Lighting, 1);
    GxRsSet(GxRs_Fog, 1);
    GxRsSet(GxRs_FogStart, 0.0f);
    GxRsSet(GxRs_FogEnd, 0.01f);
    GxRsSet(GxRs_DepthTest, 1);
    GxRsSet(GxRs_DepthWrite, 1);
    GxRsSet(GxRs_ColorWrite, GxColorWrite_Green);
    GxRsSet(GxRs_Culling, 2);
    GxRsSet(GxRs_ClipPlaneMask, 1);
    GxRsSet(GxRs_ScissorTest, 1);
    GxRsSet(GxRs_TexGen0, GxTexGen_ObjectLinear);
    GxRsSet(GxRs_TextureCoord1, 0);
    const DeviceState before = DeviceState::Now();
    FFX::BlurPicture(WHOLE, 0.02f);
    const std::string changed = before.Changed(DeviceState::Now());
    g_theGxDevicePtr->RsPop();
    GxXformPop(GxXform_World);
    SetViewport(WHOLE);
    const Picture white = Read();
    // Behind the one that is there: hidden, unless the depth was lost.
    DrawSquare(0.6f, FLAT);
    const Picture behind = Read();
    DrawSquare(0.4f, FLAT);
    const Picture inFront = Read();
    const std::vector<bool> all(white.pixels.size(), true);
    expect(changed.empty(), format + "the transforms, the viewport, the targets and every render state are as before" + (changed.empty() ? "" : ", but not:" + changed));
    expect(!CountChanged(white, behind, all, true) && CountChanged(behind, inFront, all, true) == all.size(), format + "and so is the depth");
    expect(IsSame(white.At(5, 5), WHITE) && IsSame(white.At(white.width / 2, white.height / 2), WHITE), format + "the blend, the fog, the mask and the scissor of the caller change nothing in the blur");
}

/// A texture as large as the screen, which is then shown to be read.
void CheckTexture(ExpectFunction expect, const std::string& format) {
    CRect window = { 0.0f, 0.0f, 0.0f, 0.0f };
    g_theGxDevicePtr->CapsWindowSize(window);
    CGxTex* texture = nullptr;
    const CGxTexFlags flags(GxTex_Linear, 0, 0, 0, 0, 1, 1);

    if (!GxTexCreate(GxTex_NonPow2, static_cast<uint32_t>(window.maxX), static_cast<uint32_t>(window.maxY), 0, GxTex_Argb8888, GxTex_Argb8888, flags, nullptr, GxTexNullUserFunc, "Blur target", texture)) {
        expect(false, format + "a texture is made to be blurred");
        return;
    }

    std::array<Picture, 4> pictures;

    for (uint32_t i = 0; i < pictures.size(); i++) {
        GxRenderTargetSet(GxBuffers_Color, texture, 0);
        PaintNoise();

        if (i >= 2) {
            Fill(MIDDLE, FLAT);
        }

        if (i & 1) {
            FFX::BlurPicture(MIDDLE, 0.02f);
        }

        GxRenderTargetSet(GxBuffers_Color, nullptr, 0);
        DrawSquare(0.5f, WHITE, texture);
        pictures[i] = Read();
    }

    // The pixels of the area are those that became flat.
    std::vector<bool> inside;

    for (const CImVector& pixel : pictures[2].pixels) {
        inside.push_back(IsSame(pixel, FLAT));
    }

    const uint32_t outside = CountChanged(pictures[0], pictures[1], inside, false);
    const uint32_t within = CountChanged(pictures[0], pictures[1], inside, true);
    const uint32_t flat = CountChanged(pictures[2], pictures[3], std::vector<bool>(inside.size(), true), true);
    expect(!outside && within > 1000 && !flat, format + "a texture that is the target is blurred in the pixels of its viewport: " + std::to_string(outside) + " changed outside, " + std::to_string(within) + " inside, " + std::to_string(flat) + " of one colour");
    GxTexDestroy(texture);
}

/// A target of another size than the screen, which has the depth every such texture shares.
void CheckSizes(ExpectFunction expect, const std::string& format) {
    CRect window = { 0.0f, 0.0f, 0.0f, 0.0f };
    g_theGxDevicePtr->CapsWindowSize(window);
    const auto width = static_cast<uint32_t>(window.maxX);
    const auto height = static_cast<uint32_t>(window.maxY);
    const CGxTexFlags flags(GxTex_Linear, 0, 0, 0, 0, 1, 1);
    CGxTex* depth = nullptr;

    if (!GxTexCreate(GxTex_NonPow2, 32, 32, 0, GxTex_D24X8, GxTex_D24X8, flags, nullptr, GxTexNullUserFunc, "Blur depth", depth)) {
        expect(false, format + "a small depth is made");
        return;
    }

    PaintNoise();
    const Picture noise = Read();
    GxRenderTargetSet(GxBuffers_Depth, depth, 0);
    FFX::BlurPicture(WHOLE, 0.02f);
    GxRenderTargetSet(GxBuffers_Depth, nullptr, 0);
    expect(!CountChanged(noise, Read(), std::vector<bool>(noise.pixels.size(), true), true), format + "the screen with a texture as its depth stays as it is");

    // Larger than any before it, so that nothing larger was made yet.
    for (const auto& [wide, high] : { std::pair(width + 16, height + 16), std::pair(width / 3, height / 3) }) {
        CGxTex* texture = nullptr;

        if (!GxTexCreate(GxTex_NonPow2, wide, high, 0, GxTex_Argb8888, GxTex_Argb8888, flags, nullptr, GxTexNullUserFunc, "Blur target", texture)) {
            expect(false, format + "a texture of another size is made to be blurred");
            return;
        }

        const auto show = [texture] {
            GxRenderTargetSet(GxBuffers_Color, nullptr, 0);
            DrawSquare(0.5f, WHITE, texture);
            Picture picture = Read();
            GxRenderTargetSet(GxBuffers_Color, texture, 0);
            return picture;
        };

        GxRenderTargetSet(GxBuffers_Color, texture, 0);
        Fill(WHOLE, BLACK, GxBufferBit_Color | GxBufferBit_Depth);
        DrawSquare(0.5f, WHITE);
        FFX::BlurPicture(WHOLE, 0.02f);
        DrawSquare(0.6f, FLAT);
        const CImVector behind = show().At(width / 2, height / 2);
        DrawSquare(0.4f, FLAT);
        const CImVector inFront = show().At(width / 2, height / 2);
        // The size of the window the device tells is that of the target set last: now it is that of the screen.
        GxRenderTargetSet(GxBuffers_Depth, depth, 0);
        GxRenderTargetSet(GxBuffers_Depth, nullptr, 0);
        Fill(WHOLE, BLACK);
        Fill(Area(0.0f, 0.5f, 0.0f, 1.0f), WHITE);
        FFX::BlurPicture(WHOLE, 0.01f);
        const Picture edge = show();
        GxRenderTargetSet(GxBuffers_Color, nullptr, 0);
        GxTexDestroy(texture);
        const std::string size = std::to_string(wide) + " x " + std::to_string(high);
        const int32_t middle = edge.At(width / 2, height / 2).g;
        expect(IsSame(behind, WHITE) && IsSame(inFront, FLAT), format + "a texture of " + size + " keeps its depth");
        expect(edge.At(width * 2 / 5, height / 2).g == 0xFF && edge.At(width * 3 / 5, height / 2).g == 0 && std::abs(middle - 0x80) < 24, format + "and an edge in it stays where it is, " + std::to_string(middle) + " of 255 in its middle");
    }

    GxTexDestroy(depth);
}

/// The matrices of the texture stages: none moves what the blur reads, and those of the caller still move what is drawn after it.
void CheckStages(ExpectFunction expect, const std::string& format) {
    CRect window = { 0.0f, 0.0f, 0.0f, 0.0f };
    g_theGxDevicePtr->CapsWindowSize(window);
    CGxTex* texture = nullptr;
    const CGxTexFlags flags(GxTex_Linear, 0, 0, 0, 0, 1, 1);

    if (!GxTexCreate(GxTex_NonPow2, static_cast<uint32_t>(window.maxX), static_cast<uint32_t>(window.maxY), 0, GxTex_Argb8888, GxTex_Argb8888, flags, nullptr, GxTexNullUserFunc, "Noise", texture)) {
        expect(false, format + "a texture is made to be moved");
        return;
    }

    PaintNoise();
    GxTexCopy(texture, { 0, 0 }, { 0, 0 }, { static_cast<int32_t>(window.maxX), static_cast<int32_t>(window.maxY) }, 0, 0);
    FFX::BlurPicture(WHOLE, 0.01f);
    const Picture plain = Read();
    DrawSquare(0.5f, WHITE, texture);
    const Picture still = Read();
    C44Matrix half;
    half.a0 = 0.5f;
    half.b1 = 0.5f;
    g_theGxDevicePtr->RsPush();

    for (int32_t i = 0; i < 4; i++) {
        GxRsSet(static_cast<EGxRenderState>(GxRs_TextureShader0 + i), 1);
        GxXformSet(static_cast<EGxXform>(GxXform_Tex0 + i), half);
    }

    DrawSquare(0.5f, WHITE, texture);
    const Picture before = Read();
    PaintNoise();
    FFX::BlurPicture(WHOLE, 0.01f);
    const Picture blurred = Read();
    DrawSquare(0.5f, WHITE, texture);
    const Picture after = Read();
    g_theGxDevicePtr->RsPop();

    for (int32_t i = 0; i < 4; i++) {
        g_theGxDevicePtr->m_xforms[GxXform_Tex0 + i].Identity();
    }

    GxTexDestroy(texture);
    const std::vector<bool> all(plain.pixels.size(), true);
    const uint32_t moved = CountChanged(plain, blurred, all, true);
    const uint32_t lost = CountChanged(before, after, all, true);
    expect(!moved && !lost && CountChanged(still, before, all, true) > 1000, format + "the matrices of the texture stages move nothing in the blur and are there after it: " + std::to_string(moved) + " and " + std::to_string(lost) + " pixels changed");
}

#ifdef WOWDECOMP_DEBUG_FEATURES
/// Before any other blur, while its pictures have no memory yet. The target is a texture: nothing has to be copied, which would fail first.
void CheckNoMemory(ExpectFunction expect) {
    CGxTex* texture = nullptr;
    const CGxTexFlags flags(GxTex_Linear, 0, 0, 0, 0, 1, 1);

    if (!GxTexCreate(GxTex_NonPow2, 1024, 512, 0, GxTex_Argb8888, GxTex_Argb8888, flags, nullptr, GxTexNullUserFunc, "Blur target", texture)) {
        expect(false, "a texture is made to be blurred without memory");
        return;
    }

    PaintNoise();
    const Picture before = Read();
    const std::vector<bool> all(before.pixels.size(), true);
    GxRenderTargetSet(GxBuffers_Color, texture, 0);
    Fill(WHOLE, FLAT);
    _putenv_s("WOW_VK_REFUSE_SIDE", "1");
    FFX::BlurPicture(WHOLE, 0.02f);
    _putenv_s("WOW_VK_REFUSE_SIDE", "");
    GxRenderTargetSet(GxBuffers_Color, nullptr, 0);
    const uint32_t changed = CountChanged(before, Read(), all, true);
    GxTexDestroy(texture);
    FFX::BlurPicture(MIDDLE, 0.02f);
    expect(!changed && CountChanged(before, Read(), all, true) > 1000, "without the memory for its pictures a blur does nothing, and the next one has them: " + std::to_string(changed) + " pixels of the screen changed");
}
#endif

uint32_t CountTextures() {
    uint32_t count = 0;

    for (CGxTex* texture = g_theGxDevicePtr->m_textures.Head(); texture; texture = g_theGxDevicePtr->m_textures.Next(texture)) {
        count++;
    }

    return count;
}

/// How long the card takes for one blur of the whole screen: many of them, up to the picture being read, less the same without them.
void Measure() {
    constexpr uint32_t TURNS = 15;
    constexpr uint32_t BLURS = 40;
    constexpr float MEASURED[] = { 0.0f, 0.001f, 0.0027f, 0.004f, 0.01f, 0.04f, 0.2f };
    double without = 0.0;

    for (const float radius : MEASURED) {
        std::array<double, TURNS> times;

        for (double& time : times) {
            Fill(WHOLE, FLAT);
            const auto start = std::chrono::steady_clock::now();

            for (uint32_t i = 0; i < BLURS; i++) {
                FFX::BlurPicture(WHOLE, radius);
            }

            Read();
            time = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        }

        std::ranges::nth_element(times, times.begin() + TURNS / 2);

        if (radius > 0.0f) {
            printf("a blur of the whole screen, radius %.4f: %.3f ms\n", radius, (times[TURNS / 2] - without) / BLURS);
        } else {
            without = times[TURNS / 2];
        }
    }
}

/// The format of the main picture follows at the end of a frame.
bool HasFormat(bool isFine) {
    CGxDevice::s_wantsFineScene = isFine;
    return (g_theGxDevicePtr->SceneTexFormat() == GxTex_Abgr2101010) == isFine;
}

} // namespace

bool CheckPictureBlur(ExpectFunction expect) {
    enum STEP { STEP_START, STEP_BYTE, STEP_FINE, STEP_TIME, STEP_KEPT, STEP_DONE };
    static uint32_t s_step = STEP_START;
    static uint32_t s_waited;
    static bool s_wasFine;
    static bool s_hasEffects;
    static uint32_t s_textures;
    static std::chrono::steady_clock::time_point s_left;

    if (s_step == STEP_START) {
        s_wasFine = CGxDevice::s_wantsFineScene;
        s_hasEffects = FFX::s_cvarFFX != nullptr;

        if (!s_hasEffects) {
            FFX::Init();
        }

        s_textures = CountTextures();
#ifdef WOWDECOMP_DEBUG_FEATURES
        CheckNoMemory(expect);
#endif
        s_step = STEP_BYTE;
    }

    if (s_step == STEP_BYTE || s_step == STEP_FINE) {
        const bool isFine = s_step == STEP_FINE;
        const std::string format = isFine ? "blur, 10 bits: " : "blur, 8 bits: ";

        if (!HasFormat(isFine)) {
            Fill(WHOLE, BLACK);

            if (++s_waited < 60) {
                return false;
            }

            printf("skipped: %sthe card has no such picture\n", format.c_str());
        } else {
            CheckSizes(expect, format);
            CheckOutside(expect, format);
            CheckNothing(expect, format);
            CheckEdges(expect, format);
            CheckTwice(expect, format);
            CheckSides(expect, format);
            CheckState(expect, format);
            CheckTexture(expect, format);
            CheckStages(expect, format);
        }

        s_waited = 0;
        s_step++;
        return false;
    }

    if (s_step == STEP_TIME) {
        Measure();
        s_left = std::chrono::steady_clock::now();
        expect(CountTextures() == s_textures + 2, "a blur has two pictures, however many there were");
        s_step = STEP_KEPT;
        return false;
    }

    if (s_step == STEP_KEPT) {
        Fill(WHOLE, BLACK);

        if (CountTextures() != s_textures && std::chrono::steady_clock::now() - s_left < std::chrono::seconds(20)) {
            return false;
        }

        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - s_left).count();
        expect(CountTextures() == s_textures && seconds > 5.0, "they are given back " + std::to_string(seconds) + " seconds after the last one");
        CGxDevice::s_wantsFineScene = s_wasFine;

        if (!s_hasEffects) {
            FFX::Destroy();
        }

        s_step = STEP_DONE;
    }

    return true;
}
