#include <cmath>
#include <cstdlib>
#include <cstring>
#include "engine/graphics/post-effects/FFX.h"
#include "engine/base/Handle.h"
#include "engine/console/ConsoleVar.h"
#include "engine/console/IConsole.h"
#include "engine/graphics/device/gpu-resources/CGxBuf.h"
#include "engine/graphics/device/CGxDevice.h"
#include "engine/graphics/device/gpu-resources/CGxVertexPCT.h"
#include "engine/graphics/device/Gx.h"
#include "engine/graphics/util/Gxu.h"
#include "engine/graphics/textures/Texture.h"
#include "engine/math/geometry/CRect.h"
#include <cstdint>

CGxBatch FFX::s_quadBatch = { GxPrim_TriangleStrip, 0, 4, 0, 3 };

CGxBatch FFX::s_gridBatch = { GxPrim_Triangles, 0, 150, 0, 35 };

bool FFX::s_useRECT;

uint16_t FFX::s_quadIndices[4];

FFX::Effect* FFX::s_effect;

FFX::Tex FFX::s_screen;

FFX::Tex FFX::s_full;

FFX::Tex FFX::s_quart[2];

C3Vector FFX::s_gridPos[36];

C2Vector FFX::s_gridTex[36];

uint16_t FFX::s_gridIndices[150];

C44Matrix FFX::s_oldProjMtx;

C44Matrix FFX::s_oldViewMtx;

EGxTexFormat FFX::s_sceneFormat = GxTex_Unknown;

int32_t FFX::s_glowDownscale;

float FFX::s_pictureScale = 1.0f;

static CGxVertexAttrib s_vertexAttribsPCT[] = {
    { GxVA_Position, GxVAT_Float3, 0, 24 },
    { GxVA_Color0, GxVAT_Color, 12, 24 },
    { GxVA_TexCoord0, GxVAT_Float2, 16, 24 }
};

static CGxVertexAttrib s_vertexAttribsPCT4[] = {
    { GxVA_Position, GxVAT_Float3, 0, 48 },
    { GxVA_Color0, GxVAT_Color, 12, 48 },
    { GxVA_TexCoord0, GxVAT_Float2, 16, 48 },
    { GxVA_TexCoord1, GxVAT_Float2, 24, 48 },
    { GxVA_TexCoord2, GxVAT_Float2, 32, 48 },
    { GxVA_TexCoord3, GxVAT_Float2, 40, 48 }
};

static void ResetTex(FFX::Tex& tex) {
    tex.texture = nullptr;
    tex.texSize.x = 0;
    tex.texSize.y = 0;
    tex.size.x = 0;
    tex.size.y = 0;
    tex.texelSize.x = 0.0f;
    tex.texelSize.y = 0.0f;
    tex.format = GxTex_Unknown;
}

void FFX::DestroyTex(Tex& tex) {
    if (tex.texture) {
        HandleClose(reinterpret_cast<HOBJECT>(tex.texture));
    }

    ResetTex(tex);
}

C44Matrix* FFX::GetOldViewMtx() {
    return &FFX::s_oldViewMtx;
}

void FFX::SetEffect(Effect* effect) {
    Effect* previous = FFX::s_effect;
    FFX::s_effect = effect;

    if (previous) {
        previous->End();
    }
}

FFX::Pass::Pass(Tex** inputs, uint32_t count, Tex* output, EGxBlend blend) {
    memset(this->m_inputs, 0, sizeof(this->m_inputs));
    this->m_output = nullptr;

    for (uint32_t i = 0; i < count; i++) {
        this->m_inputs[i] = inputs[i];
    }

    this->m_output = output;
    this->m_blend = blend;
}

void FFX::Destroy() {
    DestroyTex(FFX::s_full);
    DestroyTex(FFX::s_quart[0]);
    DestroyTex(FFX::s_quart[1]);
    DestroyTex(FFX::s_screen);
    FFX::DestroyBlur();
}

void FFX::SetupGeo_Quad(const C2iVector& dstSize, const C2iVector& srcSize, const C2iVector& srcTexSize, C3Vector* pos, C2Vector* tex) {
    float minX = 0.0f;
    float minY = 0.0f;
    float maxX = static_cast<float>(dstSize.x);
    float maxY = static_cast<float>(dstSize.y);

    pos[0].x = minX;
    pos[0].y = minY;
    pos[0].z = 0.0f;
    pos[1].x = minX;
    pos[1].y = maxY;
    pos[1].z = 0.0f;
    pos[2].x = maxX;
    pos[2].y = maxY;
    pos[2].z = 0.0f;
    pos[3].x = maxX;
    pos[3].y = minY;
    pos[3].z = 0.0f;

    float invWidth = 1.0f / srcTexSize.x;
    float invHeight = 1.0f / srcTexSize.y;
    float maxU = (srcSize.x + 0.5f) * invWidth;
    float maxV = (srcSize.y + 0.5f) * invHeight;
    float minU = invWidth * 0.5f;
    float minV = 0.5f * invHeight;

    tex[0].x = minU;
    tex[0].y = maxV;
    tex[1].x = minU;
    tex[1].y = minV;
    tex[2].x = maxU;
    tex[2].y = minV;
    tex[3].x = maxU;
    tex[3].y = maxV;
}

void FFX::SetupGeo_Grid(const C2iVector& dstSize, const C2iVector& srcSize, const C2iVector& srcTexSize, C3Vector* pos, C2Vector* tex, int32_t count) {
    float minX = 0.0f;
    float minY = 0.0f;
    float height = static_cast<float>(dstSize.y);
    float width = static_cast<float>(dstSize.x);
    float invWidth = 1.0f / fabsf(width);
    float invHeight = 1.0f / fabsf(height);
    float scaleX = invWidth * 2.0f;
    float scaleY = 2.0f * invHeight;
    float maxX = width;
    float maxY = height;

    float invTexWidth = 1.0f / srcTexSize.x;
    float invTexHeight = 1.0f / srcTexSize.y;
    float minU = invTexWidth * 0.5f;
    float maxU = (srcSize.x + 0.5f) * invTexWidth;
    float maxV = invTexHeight * (srcSize.y + 0.5f);
    float minV = 0.5f * invTexHeight;
    float step = 1.0f / (count - 1);
    float stepX = (maxX - minX) * step;
    float stepY = (maxY - minY) * step;
    float stepU = (maxU - minU) * step;
    float stepV = step * (minV - maxV);

    int32_t index = 0;
    float y = minY;
    float v = maxV;

    for (int32_t row = 0; row < count; row++) {
        float x = minX;
        float u = minU;

        for (int32_t col = 0; col < count; col++) {
            pos[index].x = x * scaleX - 1.0f;
            pos[index].y = 1.0f - y * scaleY;
            pos[index].z = 0.0f;

            if (FFX::s_useRECT) {
                tex[index].x = invWidth * (srcTexSize.x * x);
                tex[index].y = (1.0f - y * invHeight) * srcTexSize.y;
            } else {
                tex[index].x = u;
                tex[index].y = v;
            }

            x += stepX;
            u += stepU;
            index++;
        }

        y += stepY;
        v += stepV;
    }
}

void FFX::SetupVB_PCT4(const C3Vector* pos, CImVector color, const C2Vector* tex, const C2Vector* offsets, const C2Vector& scale) {
    VertexPCT4 vertices[4];
    VertexPCT4* vertex = vertices;

    for (uint32_t i = 0; i < 4; i++) {
        vertex->p = pos[i];
        vertex->c = color;

        for (uint32_t j = 0; j < 4; j++) {
            vertex->tc[j].x = offsets[j].x * scale.x + tex[i].x;
            vertex->tc[j].y = offsets[j].y * scale.y + tex[i].y;
        }

        vertex++;
    }

    FFX::SetupVB_PCT4(vertices, 4);
}

void FFX::SetupVB_PCT4(const VertexPCT4* vertices, uint32_t count) {
    CGxBuf* buf = g_theGxDevicePtr->BufStream(GxPoolTarget_Vertex, sizeof(VertexPCT4), count);
    GxBufData(buf, vertices, count * sizeof(VertexPCT4), 0);
    g_theGxDevicePtr->PrimVertexFormat(buf, s_vertexAttribsPCT4, 6);
}

void FFX::SetupVB_PCT(uint32_t count, const C3Vector* pos, const C2Vector* tex, const float* shade) {
    CGxBuf* buf = g_theGxDevicePtr->BufStream(GxPoolTarget_Vertex, sizeof(CGxVertexPCT0), count);
    CGxVertexPCT0* vertex = reinterpret_cast<CGxVertexPCT0*>(GxBufLock(buf));

    for (uint32_t i = 0; i < count; i++) {
        vertex->p = pos[i];

        uint8_t value = static_cast<uint8_t>((shade[i] + 1.0f) * 127.5f);
        vertex->c.a = value;
        vertex->c.b = value;
        vertex->c.g = value;
        vertex->c.r = value;
        vertex->tc = tex[i];

        vertex++;
    }

    GxBufUnlock(buf, 0);
    g_theGxDevicePtr->PrimVertexFormat(buf, s_vertexAttribsPCT, 3);
}

void FFX::SetupIB() {
    FFX::SetupIB(FFX::s_quadIndices, 4);
}

void FFX::SetupIB(const uint16_t* indices, uint32_t count) {
    CGxBuf* buf = g_theGxDevicePtr->BufStream(GxPoolTarget_Index, sizeof(uint16_t), count);
    GxBufData(buf, indices, count * sizeof(uint16_t), 0);
    g_theGxDevicePtr->PrimIndexPtr(buf);
}

void FFX::SetupTextures(CGxTex* texture) {
    for (const EGxRenderState stage : { GxRs_Texture0, GxRs_Texture1, GxRs_Texture2, GxRs_Texture3 }) {
        g_theGxDevicePtr->RsSet(stage, texture);
    }
}

void FFX::SetupIB(int32_t cols, int32_t rows) {
    int32_t count = (cols - 1) * (rows - 1) * 6;
    int32_t nCurIdx = 0;
    int32_t rowStart = 0;

    for (int32_t row = 0; row < rows - 1; row++) {
        int32_t nextRow = rowStart + cols;

        for (int32_t col = 0; col < cols - 1; col++) {
            uint16_t topLeft = rowStart + col;
            uint16_t bottomRight = nextRow + col + 1;

            FFX::s_gridIndices[nCurIdx++] = topLeft;
            FFX::s_gridIndices[nCurIdx++] = bottomRight;
            FFX::s_gridIndices[nCurIdx++] = nextRow + col;
            FFX::s_gridIndices[nCurIdx++] = topLeft;
            FFX::s_gridIndices[nCurIdx++] = rowStart + col + 1;
            FFX::s_gridIndices[nCurIdx++] = bottomRight;
        }

        rowStart += cols;
    }

    STORM_ASSERT(nCurIdx == 150);
    FFX::SetupIB(FFX::s_gridIndices, count);
}

void FFX::Finish() {
    if (!FFX::s_cvarFFX->m_intValue || !FFX::s_effect || !FFX::s_effect->Valid()) {
        return;
    }

    STORM_ASSERT(s_full.texture);
    C2iVector sourcePos = { 0, 0 };
    C2iVector destPos = { 0, 0 };
    GxTexCopy(TextureGetGxTex(FFX::s_full.texture, 1, nullptr), destPos, sourcePos, FFX::s_full.size, 0, 0);

    FFX::s_effect->Execute();

    GxXformSetViewport(0.0f, 1.0f, 0.0f, 1.0f, 0.0f, 1.0f);
}

EGxTexTarget FFX::GetTexTarget() {
    if (!FFX::s_cvarFFXRectangle->m_intValue || g_theGxDevicePtr->Caps().m_texNonPow2) {
        return GxTex_2d;
    }

    if (g_theGxDevicePtr->Caps().m_texTarget[GxTex_NonPow2]) {
        return GxTex_NonPow2;
    }

    return g_theGxDevicePtr->Caps().m_texTarget[GxTex_Rectangle] ? GxTex_Rectangle : GxTex_2d;
}

void FFX::CreateTex(Tex& tex, const C2iVector& size, bool bit8, bool renderTarget, EGxTexFormat wanted) {
    EGxTexFormat format;

    if (wanted != GxTex_Unknown && g_theGxDevicePtr->Caps().m_rttFormat[wanted]) {
        format = wanted;
    } else if (g_theGxDevicePtr->Caps().m_rttFormat[GxTex_Argb8888]) {
        format = GxTex_Argb8888;
    } else if (g_theGxDevicePtr->Caps().m_rttFormat[GxTex_Abgr8888]) {
        format = GxTex_Abgr8888;
    } else {
        format = g_theGxDevicePtr->Caps().m_rttFormat[GxTex_Rgb565] ? GxTex_Rgb565 : GxTex_Unknown;
    }

    CGxTexFlags flags(GxTex_Linear, 0, 0, 0, 0, renderTarget, 1, bit8, 0, 0);

    EGxTexTarget target = FFX::GetTexTarget();
    int32_t width = size.x;
    int32_t height = size.y;

    if (target == GxTex_2d) {
        for (height = 1; size.y > height; height *= 2) {
        }

        for (width = 1; size.x > width; width *= 2) {
        }
    }

    int32_t maxSize = static_cast<int32_t>(g_theGxDevicePtr->Caps().m_texMaxSize[target]);

    if (height >= maxSize) {
        height = maxSize;
    }

    if (width >= maxSize) {
        width = maxSize;
    }

    height = height > 8 ? height : 8;
    width = width > 8 ? width : 8;

    if (width != tex.texSize.x || height != tex.texSize.y || format != tex.format) {
        if (tex.texture) {
            HandleClose(reinterpret_cast<HOBJECT>(tex.texture));
            tex.texture = nullptr;
        }

        tex.texture = TextureCreate(target, width, height, 0, format, format, flags, nullptr, GxTexNullUserFunc, "FFX::CreateTex", 0);
        tex.format = format;
    }

    tex.size.x = size.x;
    tex.texSize.x = width;
    tex.texSize.y = height;
    tex.size.y = size.y;
    tex.texelSize.x = 1.0f / tex.texSize.x;
    tex.texelSize.y = 1.0f / tex.texSize.y;
}

bool FFX::Effect::Valid() {
    if (!this->m_passes.Count()) {
        return false;
    }

    bool valid = true;

    for (uint32_t i = 0; i < this->m_passes.Count(); i++) {
        valid = valid && this->m_passes[i]->Valid();
    }

    if (this->m_cvar) {
        return valid && this->m_cvar->m_intValue;
    }

    return valid;
}

void FFX::Effect::Execute() {
    for (uint32_t i = 0; i < this->m_passes.Count(); i++) {
        this->m_passes[i]->Execute();
    }
}

void FFX::Init() {
    FFX::s_cvarFFX = CVar::Register("ffx", "full screen effects", CVAR_FLAGS::CVAR_ARCHIVE, "1", FFX::CVarCallback, 1, false, nullptr, false, CVarLimits::Switch());
    FFX::s_cvarFFXRectangle = CVar::Register("ffxRectangle", "use rectangle texture for full screen effects", CVAR_FLAGS::CVAR_ARCHIVE, "1", FFX::CVarCallback, 1, false, nullptr, false, CVarLimits::Switch());
    FFX::s_cvarGlowDownscale = CVar::Register("ffxGlowDownscale", "How many times the picture the full screen glow and the effect of death are made from is halved (1-3). Less gives a finer and narrower glow, 3 a coarser and wider one. At once", CVAR_FLAGS::CVAR_ARCHIVE, "2", nullptr, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Whole(1, 3));
    FFX::s_cvarBlurRounds = CVar::Register("ffxBlurRounds", "How many times the picture behind the windows that blur it is blurred, for the same width (2-4): more is smoother. At once", CVAR_FLAGS::CVAR_ARCHIVE, "3", nullptr, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Whole(2, 4));
    FFX::s_cvarMultisample = CVar::Lookup("gxMultisample");

    ResetTex(FFX::s_full);

    FFX::s_quadIndices[0] = 0;
    FFX::s_quadIndices[1] = 3;
    FFX::s_quadIndices[2] = 1;
    FFX::s_quadIndices[3] = 2;

    ResetTex(FFX::s_quart[0]);
    ResetTex(FFX::s_quart[1]);
    ResetTex(FFX::s_screen);

    FFX::s_effect = nullptr;
    FFX::s_useRECT = FFX::GetTexTarget() == GxTex_Rectangle;
}

void FFX::SetupReset() {
    g_theGxDevicePtr->RsPop();
    GxXformSetView(FFX::s_oldViewMtx);
    GxXformSetProjection(FFX::s_oldProjMtx);
    GxXformPop(GxXform_World);
    GxRenderTargetSet(GxBuffers_Color, nullptr, 0);
    GxXformSetViewport(0.0f, 1.0f, 0.0f, 1.0f, 0.0f, 1.0f);
}

void FFX::AllocTex() {
    CRect rect = { 0.0f, 0.0f, 0.0f, 0.0f };
    g_theGxDevicePtr->CapsWindowSize(rect);

    int32_t width = static_cast<int32_t>(rect.maxX - rect.minX);
    int32_t height = static_cast<int32_t>(rect.maxY - rect.minY);

    FFX::s_screen.size.x = width;
    FFX::s_screen.size.y = height;
    FFX::s_screen.texSize.x = width;
    FFX::s_screen.texSize.y = height;
    FFX::s_screen.texelSize.x = 1.0f / width;
    FFX::s_screen.texelSize.y = 1.0f / height;
    STORM_ASSERT(s_screen.texture == NULL);

    EGxTexTarget target = FFX::GetTexTarget();
    int32_t maxSize = static_cast<int32_t>(g_theGxDevicePtr->Caps().m_texMaxSize[target]);

    if (height >= maxSize) {
        height = maxSize;
    }

    if (width >= maxSize) {
        width = maxSize;
    }

    height = height > 8 ? height : 8;
    width = width > 8 ? width : 8;

    C2iVector size = { width, height };
    const EGxTexFormat format = FFX::s_sceneFormat = g_theGxDevicePtr->SceneTexFormat();
    FFX::CreateTex(FFX::s_full, size, true, true, format);

    FFX::s_glowDownscale = FFX::s_cvarGlowDownscale->m_intValue;
    // The glow reads some pixels of these to each side: they keep their size when the world has a picture of another size than the window, or
    // it would be wider or narrower on the screen.
    const float scale = FFX::s_pictureScale = g_theGxDevicePtr->PictureScale();
    size.x = static_cast<int32_t>(static_cast<float>(width) / scale + 0.5f) >> FFX::s_glowDownscale;
    size.y = static_cast<int32_t>(static_cast<float>(height) / scale + 0.5f) >> FFX::s_glowDownscale;
    FFX::CreateTex(FFX::s_quart[0], size, false, true, format);
    FFX::CreateTex(FFX::s_quart[1], size, false, true, format);
}

void FFX::Start() {
    if (!FFX::s_cvarFFX->m_intValue || !FFX::s_effect || !FFX::s_effect->Valid()) {
        return;
    }

    CRect rect = { 0.0f, 0.0f, 0.0f, 0.0f };
    g_theGxDevicePtr->CapsWindowSize(rect);

    int32_t width = static_cast<int32_t>(rect.maxX - rect.minX);
    int32_t height = static_cast<int32_t>(rect.maxY - rect.minY);

    // The copies follow the picture they are made from.
    if (width != FFX::s_screen.size.x || height != FFX::s_screen.size.y || FFX::s_sceneFormat != g_theGxDevicePtr->SceneTexFormat() || FFX::s_glowDownscale != FFX::s_cvarGlowDownscale->m_intValue || FFX::s_pictureScale != g_theGxDevicePtr->PictureScale()) {
        FFX::AllocTex();
    }

    float scaleX = 1.0f;
    float scaleY = 1.0f;

    if (rect.maxX - rect.minX > FFX::s_full.size.x) {
        scaleX = FFX::s_full.size.x / (rect.maxX - rect.minX);
    }

    if (rect.maxY - rect.minY > FFX::s_full.size.y) {
        scaleY = FFX::s_full.size.y / (rect.maxY - rect.minY);
    }

    GxXformSetViewport(0.0f, scaleX, 0.0f, scaleY, 0.0f, 1.0f);
}

FFX::Effect::Effect() {
    this->m_cvar = nullptr;
    this->m_defaultEnabled = true;
}

void FFX::SetupGx(Tex* target) {
    GxXformProjection(FFX::s_oldProjMtx);

    C44Matrix projection;
    GxuXformCreateOrtho(0.0f, static_cast<float>(target->size.x), 0.0f, static_cast<float>(target->size.y), -1.0f, 1.0f, projection);
    GxXformSetProjection(projection);

    GxXformView(FFX::s_oldViewMtx);

    C44Matrix view;
    GxXformSetView(view);

    GxXformPush(GxXform_World);
    g_theGxDevicePtr->m_xforms[GxXform_World].Identity();

    g_theGxDevicePtr->RsPush();
    GxRsSet(GxRs_Culling, 0);
    GxRsSet(GxRs_Lighting, 0);
    GxRsSet(GxRs_DepthTest, 0);
    GxRsSet(GxRs_DepthWrite, 0);
    GxRsSet(GxRs_Fog, 0);

    CGxTex* gxTex = target->texture ? TextureGetGxTex(target->texture, 1, nullptr) : nullptr;
    GxRenderTargetSet(GxBuffers_Color, gxTex, 0);

    GxXformSetViewport(0.0f, static_cast<float>(target->size.x) / target->texSize.x, 0.0f, static_cast<float>(target->size.y) / target->texSize.y, 0.0f, 1.0f);
}

FFX::Pass::~Pass() = default;

FFX::Effect::~Effect() = default;

void FFX::Effect::End() {
}

void FFX::Effect::SetParameters(int32_t count, const int32_t* params) {
}

CVar* FFX::s_cvarMultisample;

CVar* FFX::s_cvarFFXRectangle;

CVar* FFX::s_cvarFFX;

CVar* FFX::s_cvarGlowDownscale;

CVar* FFX::s_cvarBlurRounds;

bool FFX::CVarCallback(CVar* var, const char* oldValue, const char* value, void* arg) {
    if (atol(value)) {
        ConsoleWrite("enabled", DEFAULT_COLOR);
    } else {
        ConsoleWrite("disabled", DEFAULT_COLOR);
    }

    return true;
}
