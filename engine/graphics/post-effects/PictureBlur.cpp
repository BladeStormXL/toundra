// FFX::BlurPicture. The part of the picture is copied, made smaller by the program that means four reads (FFXBox4) until the blur is a few of its
// pixels wide, blurred across and down by the program of the glow (FFXGauss4), and drawn back over the part. The two programs only read where the
// vertices tell them, so the vertices keep every read inside the part: nothing of the outside, nor of what a picture held before, gets in.
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <optional>
#include <vector>
#include "engine/console/ConsoleVar.h"
#include "engine/graphics/device/CGxDevice.h"
#include "engine/graphics/device/Gx.h"
#include "engine/graphics/device/gpu-resources/CGxTex.h"
#include "engine/graphics/post-effects/FFX.h"
#include "engine/graphics/post-effects/PassBox4.h"
#include "engine/graphics/post-effects/PassGauss4.h"
#include "engine/graphics/textures/Texture.h"
#include "engine/math/geometry/CRect.h"

namespace {

/// Times the reduced picture is blurred across and down, unless ffxBlurRounds says another number. With three, a sharp edge of black and
/// white is 4 of 255 at most away from that of a true bell; with two it is 9 away, and the single reads begin to show.
constexpr uint32_t USUAL_ROUNDS = 3;
/// The least blur of a picture that was made smaller, in its own pixels: a narrower one would show them when it is drawn back. From twice
/// as much on the picture is made smaller still, so that the reads of a round never lie far apart.
constexpr float LEAST_SPREAD = 1.5f;
/// How far the four reads of the draw back are from the place of a pixel, in pixels of the small picture: the slope of what is between two of
/// these then changes in small steps.
constexpr float SMOOTH_READS = 0.25f;
/// The sizes of the pictures are multiples of this: an area that moves is not always as many pixels wide.
constexpr int32_t SIZE_STEP = 64;
/// How long the pictures stay without a blur.
constexpr std::chrono::seconds KEPT_FOR{ 10 };

/// Where the four reads of a program are from the place of a pixel along one axis, in pixels of the picture they read.
using Reads = std::array<float, 4>;

/// A rectangle of pixels, from the top left corner.
struct Part {
    C2iVector from = { 0, 0 };
    C2iVector size = { 0, 0 };
};

/// What a draw reads: a part of a texture.
struct Source {
    CGxTex* texture;
    Part part;
};

struct Plan {
    /// How many pixels of the target one of the blurred picture is wide.
    int32_t reduction = 1;
    /// What the distances of the reads of FFXGauss4 are multiplied by.
    float scale = 0.0f;
    uint32_t rounds = USUAL_ROUNDS;
};

/// The vertices of a draw along one axis, and where each of the four reads is there.
struct Lines {
    /// Both ends, and where a read reaches the first or the last pixel.
    std::array<float, 10> places;
    std::array<Reads, 10> reads;
    uint32_t count;
};

std::array<FFX::Tex, 2> s_pictures;
/// What the pictures were made for: the size of the screen, and the format of its picture.
C2iVector s_screenSize = { 0, 0 };
EGxTexFormat s_format = GxTex_Unknown;
PassBox4* s_box = nullptr;
PassGauss4* s_gauss = nullptr;
bool s_isUsed = false;
std::optional<std::chrono::steady_clock::time_point> s_lastUsed;

/**
 * How much one round widens what it is given, as a variance in pixels. A read between two pixels mixes them, which widens as well: its share is the
 * straight line between the squares of the two distances.
 */
float VarianceOf(float scale) {
    float variance = 0.0f;

    for (uint32_t i = 0; i < 4; i++) {
        const float distance = std::fabs(PassGauss4::READS[i]) * scale;
        const float whole = std::floor(distance);
        variance += PassGauss4::WEIGHTS[i] * std::lerp(whole * whole, (whole + 1.0f) * (whole + 1.0f), distance - whole);
    }

    return variance;
}

/// @param spread  the standard deviation of the whole blur, in pixels of the target
Plan PlanOf(float spread) {
    Plan plan;
    plan.rounds = FFX::s_cvarBlurRounds ? static_cast<uint32_t>(FFX::s_cvarBlurRounds->m_intValue) : USUAL_ROUNDS;

    while (spread >= 2.0f * LEAST_SPREAD * static_cast<float>(plan.reduction)) {
        plan.reduction *= 2;
    }

    const float inverse = 1.0f / static_cast<float>(plan.reduction);
    float variance = spread * spread * inverse * inverse;

    // Making it smaller and drawing it back widen it too. Variances add up.
    if (plan.reduction > 1) {
        variance -= (1.0f - inverse * inverse) / 12.0f + 1.0f / 6.0f + SMOOTH_READS * SMOOTH_READS;
    }

    variance /= static_cast<float>(plan.rounds);
    // The variance grows with the scale, about as its square. LEAST_SPREAD keeps this one under 2 with the usual rounds.
    float least = 0.0f;
    float most = 2.0f * std::sqrt(static_cast<float>(USUAL_ROUNDS) / static_cast<float>(plan.rounds));

    for (uint32_t i = 0; i < 20; i++) {
        plan.scale = 0.5f * (least + most);
        (VarianceOf(plan.scale) < variance ? least : most) = plan.scale;
    }

    return plan;
}

/**
 * @param drawn  how many pixels are drawn
 * @param read   how many are read
 * @param scale  how many read pixels a drawn one is wide
 */
Lines LinesOf(int32_t drawn, int32_t read, float scale, const Reads& reads) {
    // The middle of the first pixel and that of the last one: the sampler mixes nothing else in between.
    const float first = 0.5f;
    const float last = static_cast<float>(read) - 0.5f;
    const float end = static_cast<float>(drawn);
    Lines lines;
    lines.places[0] = 0.0f;
    lines.places[1] = end;
    lines.count = 2;

    // Between two of these places a read held to the pixels moves in a straight line, as the coordinates of a triangle do.
    for (const float distance : reads) {
        for (const float edge : { first, last }) {
            const float place = (edge - distance) / scale - 0.5f;

            if (place > 0.0f && place < end) {
                lines.places[lines.count++] = place;
            }
        }
    }

    std::sort(lines.places.begin(), lines.places.begin() + lines.count);
    lines.count = static_cast<uint32_t>(std::unique(lines.places.begin(), lines.places.begin() + lines.count) - lines.places.begin());

    for (uint32_t i = 0; i < lines.count; i++) {
        for (uint32_t j = 0; j < 4; j++) {
            // A whole place is the middle of a pixel.
            lines.reads[i][j] = std::clamp((lines.places[i] + 0.5f) * scale + reads[j], first, last);
        }
    }

    return lines;
}

/// Covers the viewport, with the pixel program that is set.
void Draw(const Source& source, const C2iVector& drawn, float scale, const Reads& across, const Reads& down) {
    const Lines columns = LinesOf(drawn.x, source.part.size.x, scale, across);
    const Lines rows = LinesOf(drawn.y, source.part.size.y, scale, down);
    const float texelX = 1.0f / static_cast<float>(source.texture->m_width);
    const float texelY = 1.0f / static_cast<float>(source.texture->m_height);
    static std::vector<FFX::VertexPCT4> s_vertices;
    static std::vector<uint16_t> s_indices;
    s_vertices.clear();
    s_indices.clear();

    for (uint32_t row = 0; row < rows.count; row++) {
        for (uint32_t column = 0; column < columns.count; column++) {
            const auto corner = static_cast<uint16_t>(s_vertices.size());
            FFX::VertexPCT4& vertex = s_vertices.emplace_back();
            vertex.p = C3Vector(2.0f * columns.places[column] / static_cast<float>(drawn.x) - 1.0f, 1.0f - 2.0f * rows.places[row] / static_cast<float>(drawn.y), 0.5f);
            vertex.c = CImVector(0xFF, 0xFF, 0xFF, 0xFF);

            for (uint32_t i = 0; i < 4; i++) {
                vertex.tc[i].x = (static_cast<float>(source.part.from.x) + columns.reads[column][i]) * texelX;
                vertex.tc[i].y = (static_cast<float>(source.part.from.y) + rows.reads[row][i]) * texelY;
            }

            if (row + 1 < rows.count && column + 1 < columns.count) {
                const auto below = static_cast<uint16_t>(corner + columns.count);
                s_indices.insert(s_indices.end(), { corner, below, static_cast<uint16_t>(corner + 1), static_cast<uint16_t>(corner + 1), below, static_cast<uint16_t>(below + 1) });
            }
        }
    }

    const auto vertexCount = static_cast<uint32_t>(s_vertices.size());
    const auto indexCount = static_cast<uint32_t>(s_indices.size());
    FFX::SetupTextures(source.texture);
    g_theGxDevicePtr->PrimVertexMask(0x3D1);
    FFX::SetupVB_PCT4(s_vertices.data(), vertexCount);
    FFX::SetupIB(s_indices.data(), indexCount);
    CGxBatch batch = { GxPrim_Triangles, 0, indexCount, 0, static_cast<uint16_t>(vertexCount - 1) };
    g_theGxDevicePtr->Draw(&batch, 1);
}

/// The mean of the four corners of a square around the place of a pixel.
void DrawBox(const Source& source, const C2iVector& drawn, float scale, float distance) {
    GxRsSet(GxRs_PixelShader, s_box->Shader());
    Draw(source, drawn, scale, { -distance, distance, distance, -distance }, { -distance, -distance, distance, distance });
}

void DrawGauss(const Source& source, float scale, bool isDown) {
    constexpr Reads HERE = {};
    Reads reads;
    std::ranges::transform(PassGauss4::READS, reads.begin(), [scale](float distance) { return distance * scale; });
    GxRsSet(GxRs_PixelShader, s_gauss->Shader());
    Draw(source, source.part.size, 1.0f, isDown ? HERE : reads, isDown ? reads : HERE);
}

/// The device only works out the matrix of a stage again once it changed, not when the state that says whether there is one does.
void TouchStages() {
    for (uint32_t i = 0; i < 4; i++) {
        g_theGxDevicePtr->m_xforms[GxXform_Tex0 + i].m_dirty = 1;
    }
}

/// What the caller had, given back at the end.
class CallerState {
    public:
    CallerState() : m_color(g_theGxDevicePtr->m_textureTarget[GxBuffers_Color]), m_depth(g_theGxDevicePtr->m_textureTarget[GxBuffers_Depth]) {
        GxXformViewport(this->m_minX, this->m_maxX, this->m_minY, this->m_maxY, this->m_minZ, this->m_maxZ);
        GxXformProjection(this->m_projection);
        GxXformView(this->m_view);
        GxXformPush(GxXform_World);
        g_theGxDevicePtr->RsPush();
    }

    ~CallerState() {
        // Before the states: a change of target turns the scissor off.
        this->SetTargets();
        g_theGxDevicePtr->RsPop();
        TouchStages();
        GxXformPop(GxXform_World);
        GxXformSetView(this->m_view);
        GxXformSetProjection(this->m_projection);
        // Not GxXformSetViewport: a viewport may go past the sides of the screen.
        g_theGxDevicePtr->XformSetViewport(this->m_minX, this->m_maxX, this->m_minY, this->m_maxY, this->m_minZ, this->m_maxZ);
    }

    CallerState(const CallerState&) = delete;
    CallerState& operator=(const CallerState&) = delete;

    void SetTargets() const {
        GxRenderTargetSet(GxBuffers_Color, this->m_color.m_texture, this->m_color.m_plane);
        GxRenderTargetSet(GxBuffers_Depth, this->m_depth.m_texture, this->m_depth.m_plane);
    }

    private:
    CGxDevice::TextureTarget m_color;
    CGxDevice::TextureTarget m_depth;
    C44Matrix m_projection;
    C44Matrix m_view;
    float m_minX;
    float m_maxX;
    float m_minY;
    float m_maxY;
    float m_minZ;
    float m_maxZ;
};

void SetStates() {
    const C44Matrix identity;
    GxXformSetProjection(identity);
    GxXformSetView(identity);
    g_theGxDevicePtr->m_xforms[GxXform_World].Identity();
    GxRsSet(GxRs_BlendingMode, GxBlend_Opaque);
    GxRsDefault(GxRs_AlphaRef);
    GxRsSet(GxRs_Lighting, 0);
    GxRsSet(GxRs_Fog, 0);
    GxRsSet(GxRs_DepthTest, 0);
    GxRsSet(GxRs_DepthWrite, 0);
    GxRsSet(GxRs_ColorWrite, GxColorWrite_All);
    GxRsSet(GxRs_Culling, 0);
    GxRsSet(GxRs_ClipPlaneMask, 0);
    GxRsSet(GxRs_ScissorTest, 0);
    // Draws lie half a pixel off the pixels. With several samples in a pixel the first ones of the part would be covered by some of them only.
    GxRsSet(GxRs_Multisample, 0);
    GxRsSet(GxRs_VertexShader, nullptr);

    for (int32_t i = 0; i < 4; i++) {
        GxRsSet(static_cast<EGxRenderState>(GxRs_TexGen0 + i), GxTexGen_Disabled);
        GxRsSet(static_cast<EGxRenderState>(GxRs_TextureShader0 + i), 0);
        GxRsSet(static_cast<EGxRenderState>(GxRs_TextureCoord0 + i), i);
    }

    TouchStages();
}

/**
 * The pixels of a viewport of the target, counted as the device counts them. The y of the back buffer goes up from its bottom, that of a texture
 * goes down from its top.
 */
Part PixelsOf(const CRect& area, const C2iVector& target, bool isTexture) {
    // No number at all counts as 0.
    const auto within = [](float place) { return place > 0.0f ? std::min(place, 1.0f) : 0.0f; };
    const auto nearest = [](float place) { return static_cast<int32_t>(std::floor(place + 0.5f)); };
    const auto width = static_cast<float>(target.x);
    const auto height = static_cast<float>(target.y);
    const int32_t left = nearest(within(area.minX) * width);
    const int32_t top = nearest((1.0f - within(area.maxY)) * height);
    const int32_t bottom = nearest((1.0f - within(area.minY)) * height);
    return { { left, isTexture ? static_cast<int32_t>(std::floor(within(area.minY) * height)) : top }, { nearest(within(area.maxX) * width) - left, bottom - top } };
}

/// Sets the viewport to these pixels of the target, whichever way its y goes.
void SetPixels(const Part& part, const C2iVector& target, bool isTexture) {
    const auto width = static_cast<float>(target.x);
    const auto height = static_cast<float>(target.y);
    // The top of a texture is cut down to a whole pixel: a quarter more keeps it on the one that is meant.
    const float top = isTexture ? static_cast<float>(part.from.y) + 0.25f : static_cast<float>(target.y - part.from.y - part.size.y);
    g_theGxDevicePtr->XformSetViewport(static_cast<float>(part.from.x) / width, static_cast<float>(part.from.x + part.size.x) / width, top / height, (top + static_cast<float>(part.size.y)) / height, 0.0f, 1.0f);
}

/// Makes one of the two pictures the target of what is drawn next, as large as it needs to be.
Source DrawInto(uint32_t picture, const C2iVector& size) {
    CGxTex* const texture = TextureGetGxTex(s_pictures[picture].texture, 1, nullptr);
    GxRenderTargetSet(GxBuffers_Color, texture, 0);
    SetPixels({ { 0, 0 }, size }, s_pictures[picture].texSize, true);
    return { texture, { { 0, 0 }, size } };
}

void ReleasePictures() {
    for (FFX::Tex& picture : s_pictures) {
        FFX::DestroyTex(picture);
    }

    s_lastUsed.reset();
}

C2iVector SizeOf(const CRect& rect) {
    return { static_cast<int32_t>(rect.maxX - rect.minX), static_cast<int32_t>(rect.maxY - rect.minY) };
}

/// Of these very pixels, whatever the variables of the effects ask for.
void MakePicture(FFX::Tex& picture, const C2iVector& size, EGxTexFormat format) {
    if (picture.texture && picture.size.x == size.x && picture.size.y == size.y) {
        return;
    }

    FFX::DestroyTex(picture);
    const CGxTexFlags flags(GxTex_Linear, 0, 0, 0, 0, 1, 1);
    picture.texture = TextureCreate(GxTex_NonPow2, static_cast<uint32_t>(size.x), static_cast<uint32_t>(size.y), 0, format, format, flags, nullptr, GxTexNullUserFunc, "Picture blur", 0);
    picture.size = size;
    picture.texSize = size;
    picture.format = format;
}

/**
 * Has the programs and two pictures at least as large as the part. As long as the screen stays as it is they only become larger, but never than
 * the target: the textures that are targets share one depth, which is made anew, and empty, for one larger than all before.
 */
bool Prepare(const C2iVector& size, const C2iVector& target) {
    if (!s_box) {
        s_box = new (__FILE__, __LINE__) PassBox4(nullptr, 0, nullptr, GxBlend_Opaque);
        s_gauss = new (__FILE__, __LINE__) PassGauss4(nullptr, 0, nullptr, GxBlend_Opaque);
    }

    if (!s_box->Valid() || !s_gauss->Valid()) {
        return false;
    }

    const C2iVector screen = SizeOf(g_theGxDevicePtr->m_defWindowRect);
    const EGxTexFormat format = g_theGxDevicePtr->SceneTexFormat();

    if (screen.x != s_screenSize.x || screen.y != s_screenSize.y || format != s_format) {
        ReleasePictures();
        s_screenSize = screen;
        s_format = format;
    }

    const auto length = [](int32_t pixels, int32_t before, int32_t most) { return std::min(std::max((pixels + SIZE_STEP - 1) / SIZE_STEP * SIZE_STEP, before), most); };
    const EGxTexFormat drawn = g_theGxDevicePtr->Caps().m_rttFormat[format] ? format : GxTex_Argb8888;

    for (FFX::Tex& picture : s_pictures) {
        MakePicture(picture, { length(size.x, picture.size.x, target.x), length(size.y, picture.size.y, target.y) }, drawn);

        if (!picture.texture || !TextureGetGxTex(picture.texture, 1, nullptr)) {
            return false;
        }
    }

    s_isUsed = true;
    return true;
}

} // namespace

void FFX::BlurPicture(const CRect& area, float radius) {
    if (!(radius > 0.0f) || !GxHasContext()) {
        return;
    }

    // A copy: the target changes below.
    const CGxDevice::TextureTarget into = g_theGxDevicePtr->m_textureTarget[GxBuffers_Color];
    const bool isTexture = into.m_texture != nullptr;
    const CGxTex* const depth = g_theGxDevicePtr->m_textureTarget[GxBuffers_Depth].m_texture;

    // The rows of the back buffer are counted from the top with a depth that is a texture.
    if (isTexture ? !g_theGxDevicePtr->DeviceDrawsInto(into.m_texture) : depth != nullptr) {
        return;
    }

    CRect window = { 0.0f, 0.0f, 0.0f, 0.0f };
    g_theGxDevicePtr->CapsWindowSize(window);
    C2iVector target = SizeOf(window);

    if (isTexture) {
        // As the device has it: what the picture and its depth both have.
        target.x = static_cast<int32_t>(depth ? std::min(into.m_texture->m_width, depth->m_width) : into.m_texture->m_width);
        target.y = static_cast<int32_t>(depth ? std::min(into.m_texture->m_height, depth->m_height) : into.m_texture->m_height);
    }

    const Part part = PixelsOf(area, target, isTexture);

    if (part.size.x <= 0 || part.size.y <= 0 || (isTexture && into.m_texture->m_target == GxTex_CubeMap) || !Prepare(part.size, target)) {
        return;
    }

    const CallerState caller;
    SetStates();
    // The pictures have no depth of their own.
    GxRenderTargetSet(GxBuffers_Depth, nullptr, 0);

    // Without the memory for one the device draws into the back buffer instead.
    for (const FFX::Tex& picture : s_pictures) {
        CGxTex* const texture = TextureGetGxTex(picture.texture, 1, nullptr);
        GxRenderTargetSet(GxBuffers_Color, texture, 0);

        if (!g_theGxDevicePtr->DeviceDrawsInto(texture)) {
            return;
        }
    }

    Source source = { into.m_texture, part };
    uint32_t next = 0;

    // Once it is no longer the target a texture is read as it is. The back buffer has to be copied.
    if (!isTexture) {
        source = { TextureGetGxTex(s_pictures[next].texture, 1, nullptr), { { 0, 0 }, part.size } };

        if (!GxTexCopy(source.texture, source.part.from, part.from, part.size, 0, 0)) {
            return;
        }

        next ^= 1;
    }

    const Plan plan = PlanOf(std::min(radius, 1.0f) * static_cast<float>(target.y));

    for (int32_t left = plan.reduction; left > 1;) {
        const int32_t step = std::min(left, 4);
        const C2iVector size = { (source.part.size.x + step - 1) / step, (source.part.size.y + step - 1) / step };
        const Source reduced = DrawInto(next, size);
        // Each read is in the middle of a quarter of the pixels that become one.
        DrawBox(source, size, static_cast<float>(step), 0.25f * static_cast<float>(step));
        source = reduced;
        next ^= 1;
        left /= step;
    }

    const auto drawBack = [&] {
        caller.SetTargets();
        SetPixels(part, target, isTexture);
        GxRsSet(GxRs_ColorWrite, GxColorWrite_Red | GxColorWrite_Green | GxColorWrite_Blue);
    };

    for (uint32_t round = 0; round < plan.rounds; round++) {
        for (const bool isDown : { false, true }) {
            // Without a smaller picture the last one already has the size of the part.
            if (plan.reduction == 1 && round + 1 == plan.rounds && isDown) {
                drawBack();
                DrawGauss(source, plan.scale, isDown);
                return;
            }

            const Source blurred = DrawInto(next, source.part.size);
            DrawGauss(source, plan.scale, isDown);
            source = blurred;
            next ^= 1;
        }
    }

    drawBack();
    DrawBox(source, part.size, 1.0f / static_cast<float>(plan.reduction), SMOOTH_READS);
}

void FFX::UpdateBlur() {
    const auto now = std::chrono::steady_clock::now();

    if (s_isUsed) {
        s_isUsed = false;
        s_lastUsed = now;
    } else if (s_lastUsed && now - *s_lastUsed > KEPT_FOR) {
        ReleasePictures();
    }
}

void FFX::DestroyBlur() {
    ReleasePictures();
    s_isUsed = false;
    delete s_box;
    delete s_gauss;
    s_box = nullptr;
    s_gauss = nullptr;
}
