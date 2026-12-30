#include <cstddef>
#include <cstdint>
#include "engine/ui/frames/CSimpleRender.h"
#include <algorithm>
#include <array>
#include <malloc.h>
#include <cctype>
#include <cstring>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>
#include "engine/base/ConvertUTF.h"
#include "engine/core/files/FileKey.h"
#include "engine/ui/script/FrameScript.h"
#include "engine/base/Coordinate.h"
#include "engine/base/Handle.h"
#include "engine/ui/regions/CSimpleTexture.h"
#include "engine/ui/regions/TextureShape.h"
#include "engine/ui/frames/CSimpleTop.h"
#include "engine/ui/frames/SpecialBatch.h"
#include "engine/ui/frames/CRenderBatch.h"
#include "engine/ui/regions/CSimpleEmbeddedTexture.h"
#include "engine/graphics/fonts/GxuFontString.h"
#include "engine/graphics/device/CGxDevice.h"
#include "engine/graphics/device/gpu-resources/CGxShader.h"
#include "engine/graphics/device/gpu-resources/CGxVertexPCT.h"
#include "engine/graphics/device/Gx.h"
#include "engine/graphics/fonts/GxuFont.h"
#include "engine/graphics/textures/Texture.h"
#include "engine/math/C44Matrix.h"
#include "engine/graphics/fonts/TextBlock.h"
#include "engine/ui/frames/CScriptObject.h"
#include "engine/ui/frames/CScriptRegion.h"
#include "engine/storm/storm.h"
#include "third-party/lua-5.1/src/lauxlib.h"
#include <cmath>
#include "engine/base/Status.h"
#include "engine/ui/regions/CSimpleFont.h"
#include "engine/ui/regions/CSimpleFontStringAttributes.h"
#include "engine/ui/frames/CSimpleFrame.h"
#include "engine/ui/script/Types.h"
#include "engine/ui/xml/FrameXML.h"
#include "engine/ui/xml/LoadXML.h"
#include "engine/ui/xml/LoadListener.h"
#include "engine/ui/xml/XMLTree.h"
#include "engine/math/cmath.h"
#include "engine/ui/frames/CFramePoint.h"
#include "engine/ui/regions/CSimpleRegion.h"
#include "engine/services/SysMessage.h"
#include "engine/math/CImVector.h"
#include "engine/math/geometry/CRect.h"
#include <cstdlib>
#include "engine/graphics/device/gpu-resources/CGxTex.h"

static const uint8_t s_letterHasFinalConsonant[26] = { 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0 };

static const uint8_t s_digitHasFinalConsonant[10] = { 1, 1, 0, 1, 0, 0, 1, 1, 1, 0 };

static uint16_t s_languageWideBuffer[0x2000];

static char s_languageBuffer[0x2000];

static TSExplicitList<CSimpleEmbeddedTexture, &CSimpleEmbeddedTexture::m_link> s_embeddedTextureStorage;

CGxShader* CSimpleRender::s_vertexShader[2];

static char s_displayText[0x2000];

const char* CSimpleTexture::s_objectTypeName = "Texture";

const char* CSimpleTexture::s_imageModePixelShaderNames[2] = { "UI", "Desaturate" };

EGxTexFilter CSimpleTexture::s_textureFilterMode = GxTex_Linear;

int32_t CSimpleTexture::s_count;

CGxShader* CSimpleTexture::s_imageModePixelShaders[2];

int32_t CSimpleTexture::s_objectType;

CDataAllocator CSimpleTexture::s_allocator(sizeof(CSimpleTexture), 0x2E0);

int32_t CSimpleFontString::s_metatable = LUA_NOREF;

int32_t CSimpleFontString::s_objectType;

const char* CSimpleFontString::s_objectTypeName = "FontString";

CDataAllocator CSimpleFontString::s_allocator(sizeof(CSimpleFontString), 809);

static int32_t s_fontStringCount;

static BOOL IsRectOffscreen(const CRect& rect) {
    return rect.maxY < 0.0f || rect.minY > 1.0f || rect.maxX < 0.0f || rect.minX > 1.0f;
}

static const uint16_t* LanguageRule1ChooseParticle(uint32_t lastChar, const uint16_t* consonantForm, const uint16_t* vowelForm) {
    if (lastChar & 0xFF00) {
        if (static_cast<uint16_t>(lastChar + 0x5400) > 0x2BA3) {
            return consonantForm;
        }

        int32_t syllable = static_cast<uint16_t>(lastChar);

        if ((syllable - 0xAC08) % 28 == 0 && *consonantForm == 0xC73C) {
            return vowelForm;
        }

        return (syllable - 0xAC00) % 28 ? consonantForm : vowelForm;
    }

    if (static_cast<uint16_t>(lastChar - '0') <= 9) {
        return s_digitHasFinalConsonant[static_cast<uint16_t>(lastChar) - '0'] ? consonantForm : vowelForm;
    }

    if ((lastChar >= 'a' && lastChar <= 'z') || static_cast<uint16_t>(lastChar - 'A') <= 25) {
        return s_letterHasFinalConsonant[tolower(static_cast<uint16_t>(lastChar)) - 'a'] ? consonantForm : vowelForm;
    }

    return consonantForm;
}

static char* LanguageRule1(const char* text) {
    uint16_t buffer[0x2000];
    uint32_t lastChar = 0;

    SUniConvertUTF8to16(buffer, sizeof(buffer) / sizeof(buffer[0]), text, STORM_MAX_STR, nullptr, nullptr);

    uint16_t* dest = s_languageWideBuffer;
    const uint16_t* src = buffer;

    if (buffer[0]) {
        do {
            uint16_t ch = *src;

            if (ch == '|') {
                src++;
                ch = *src;

                if (ch == '1' && (src[1] > '9' || src[1] < '0')) {
                    const uint16_t* consonantForm = src + 1;
                    const uint16_t* vowelForm = consonantForm;

                    if (*vowelForm) {
                        uint16_t c;

                        do {
                            c = *vowelForm;
                            vowelForm++;
                        } while (c != ';' && *vowelForm);
                    }

                    const uint16_t* end = vowelForm;

                    if (*end) {
                        uint16_t c;

                        do {
                            c = *end;
                            end++;
                        } while (c != ';' && *end);
                    }

                    src = end - 1;

                    const uint16_t* particle = LanguageRule1ChooseParticle(lastChar, consonantForm, vowelForm);

                    for (uint16_t c = *particle; c && c != ';'; c = *particle) {
                        particle++;
                        *dest = c;
                        dest++;
                    }
                } else {
                    *dest = '|';
                    dest++;
                    *dest = ch;
                    dest++;

                    if (ch == 'c' || ch == 'C') {
                        for (uint32_t i = 0; i < 8 && src[1]; i++) {
                            src++;
                            *dest = *src;
                            dest++;
                        }
                    }
                }
            } else {
                if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || static_cast<uint16_t>(ch + 0x5400) <= 0x2BA3) {
                    lastChar = ch;
                }

                *dest = ch;
                dest++;
            }

            src++;
        } while (*src);
    }

    *dest = 0;
    SUniConvertUTF16to8(s_languageBuffer, sizeof(s_languageBuffer), s_languageWideBuffer, STORM_MAX_STR, nullptr, nullptr);

#if defined(TOUNDRA_ASSERTIONS)
    if (text && SStrLen(text) >= sizeof(s_languageBuffer)) {
        STORM_ASSERT(0);
    }
#endif

    return s_languageBuffer;
}

static bool LanguageRule2IsVowel(uint16_t ch) {
    switch (ch) {
        case 'A':
        case 'E':
        case 'I':
        case 'O':
        case 'U':
        case 'a':
        case 'e':
        case 'i':
        case 'o':
        case 'u':
            return true;

        default:
            return (ch >= 0xC0 && ch <= 0xC6) || (ch >= 0xC8 && ch <= 0xCF) || (ch >= 0xD2 && ch <= 0xD6) || (ch >= 0xD8 && ch <= 0xDC) || (ch >= 0xE0 && ch <= 0xE6) || (ch >= 0xE8 && ch <= 0xEF) || (ch >= 0xF2 && ch <= 0xF6) || static_cast<uint16_t>(ch - 0xF8) <= 4;
    }
}

static char* LanguageRule2(const char* text) {
    uint16_t buffer[0x2000];

    SUniConvertUTF8to16(buffer, sizeof(buffer) / sizeof(buffer[0]), text, STORM_MAX_STR, nullptr, nullptr);

    uint16_t* dest = s_languageWideBuffer;
    const uint16_t* src = buffer;

    if (buffer[0]) {
        do {
            if (*src == '|') {
                src++;

                if (*src == '2' && (src[1] > '9' || src[1] < '0')) {
                    src++;

                    while (*src == ' ') {
                        src++;
                    }

                    uint16_t ch = *src;

                    if (ch == 'L' && src[1] == '\'') {
                        *dest++ = 'd';
                        *dest++ = 'e';
                        *dest++ = ' ';
                        *dest++ = 'l';
                        *dest = '\'';
                        src += 2;
                    } else if (ch == 'L' && src[1] == 'e' && src[2] == ' ') {
                        *dest++ = 'd';
                        *dest++ = 'u';
                        *dest = ' ';
                        src += 3;
                    } else if (ch == 'L' && src[1] == 'a' && src[2] == ' ') {
                        *dest++ = 'd';
                        *dest++ = 'e';
                        *dest++ = ' ';
                        *dest++ = 'l';
                        *dest++ = 'a';
                        *dest = ' ';
                        src += 3;
                    } else if (ch == 'L' && src[1] == 'e' && src[2] == 's' && src[3] == ' ') {
                        *dest++ = 'd';
                        *dest++ = 'e';
                        *dest++ = 's';
                        *dest = ' ';
                        src += 4;
                    } else if (LanguageRule2IsVowel(ch) || ch == 'h' || ch == 'H' || (ch == 'y' && LanguageRule2IsVowel(src[1])) || (ch == 'Y' && LanguageRule2IsVowel(src[1]))) {
                        *dest++ = 'd';
                        *dest = '\'';
                    } else {
                        *dest++ = 'd';
                        *dest++ = 'e';
                        *dest = ' ';
                    }
                } else {
                    *dest = '|';
                }

                dest++;
            }

            *dest = *src;
            src++;
            dest++;
        } while (*src);
    }

    *dest = 0;
    SUniConvertUTF16to8(s_languageBuffer, sizeof(s_languageBuffer), s_languageWideBuffer, STORM_MAX_STR, nullptr, nullptr);

#if defined(TOUNDRA_ASSERTIONS)
    if (text && SStrLen(text) >= sizeof(s_languageBuffer)) {
        STORM_ASSERT(0);
    }
#endif

    return s_languageBuffer;
}

static char* LanguageRule3(const char* text) {
    char copy[0x2000];
    char word[0x400];

    if (text == s_languageBuffer) {
        SStrCopy(copy, text, sizeof(copy));
        text = copy;
    }

    const char* src = text;
    char* dest = s_languageBuffer;

    while (*src) {
        if (*src == '|') {
            src++;

            if (*src == '3' && (src[1] > '9' || src[1] < '0')) {
                if (src[1] == '-' && src[2] >= '0' && src[2] <= '9') {
                    src += 2;
                }

                uint32_t declension = SStrToUnsigned(&src);

                if (*src == '(') {
                    src++;
                }

                char* wordEnd = word;

                while (*src && *src != ')') {
                    if (wordEnd < &word[sizeof(word) - 1]) {
                        *wordEnd++ = *src;
                    }

                    src++;
                }

                if (!*src) {
                    src--;
                }

                *wordEnd = 0;
                dest += GetDeclinedWord(word, declension, dest, &s_languageBuffer[sizeof(s_languageBuffer)] - dest);
            } else {
                *dest = '|';
                dest++;
                *dest = *src;
                dest++;
            }
        } else {
            *dest = *src;
            dest++;
        }

        src++;
    }

    *dest = 0;

#if defined(TOUNDRA_ASSERTIONS)
    if (text && SStrLen(text) >= sizeof(s_languageBuffer)) {
        STORM_ASSERT(0);
    }
#endif

    return s_languageBuffer;
}

static char* LanguageRule4(const char* text) {
    bool wasDigit = false;
    int32_t number = 0;
    const char* src = text;
    char* dest = s_languageBuffer;

    while (*src) {
        char ch = *src;
        bool isDigit;

        if (ch >= '0' && ch <= '9') {
            number = wasDigit ? number * 10 + ch - '0' : ch - '0';
            isDigit = true;
        } else {
            isDigit = false;
        }

        if (ch == '|') {
            src++;

            if (*src == '4' && (src[1] > '9' || src[1] < '0')) {
                src++;

                uint32_t index = FrameScript_GetPluralIndex(number);

                for (uint32_t i = 0; i < index && *src; i++) {
                    while (*src != ':' && *src != ';') {
                        src++;

                        if (!*src) {
                            break;
                        }
                    }

                    if (!*src || *src == ';') {
                        break;
                    }

                    src++;
                }

                while (*src == ' ') {
                    src++;
                }

                if (!*src) {
                    break;
                }

                while (*src != ':' && *src != ';') {
                    *dest = *src;
                    src++;
                    dest++;

                    if (!*src) {
                        *dest = 0;
                        return s_languageBuffer;
                    }
                }

                while (*src != ';') {
                    src++;

                    if (!*src) {
                        *dest = 0;
                        return s_languageBuffer;
                    }
                }
            } else {
                *dest = '|';
                dest++;
                *dest = *src;
                dest++;
            }
        } else {
            *dest = ch;
            dest++;
        }

        src++;
        wasDigit = isDigit;
    }

    *dest = 0;

#if defined(TOUNDRA_ASSERTIONS)
    if (text && SStrLen(text) >= sizeof(s_languageBuffer)) {
        STORM_ASSERT(0);
    }
#endif

    return s_languageBuffer;
}

const char* LanguageProcess(const char* text) {
    if (SStrLen(text) > sizeof(s_languageBuffer)) {
        memcpy(s_languageBuffer, text, sizeof(s_languageBuffer));
        s_languageBuffer[sizeof(s_languageBuffer) - 3] = 0;
        s_languageBuffer[sizeof(s_languageBuffer) - 2] = 0;
        s_languageBuffer[sizeof(s_languageBuffer) - 1] = 0;
        text = s_languageBuffer;
    }

    for (;;) {
        const uint8_t* src = reinterpret_cast<const uint8_t*>(text);
        int32_t chars;
        uint32_t ch;
        int32_t rule = 0;

        while ((ch = sgetu8(src, &chars)) != 0xFFFFFFFF) {
            src += chars;

            if (ch != '|') {
                continue;
            }

            if (*src == '|') {
                src++;
                continue;
            }

            if (*src >= '0' && *src <= '9') {
                rule = SStrToInt(reinterpret_cast<const char*>(src));

                if (rule >= 1 && rule <= 4) {
                    break;
                }
            }
        }

        if (ch == 0xFFFFFFFF) {
            return text;
        }

        switch (rule) {
            case 1:
                text = LanguageRule1(text);
                break;

            case 2:
                text = LanguageRule2(text);
                break;

            case 3:
                text = LanguageRule3(text);
                break;

            case 4:
                text = LanguageRule4(text);
                break;
        }
    }
}

int32_t CSimpleFontString::GetObjectType() {
    if (!CSimpleFontString::s_objectType) {
        CSimpleFontString::s_objectType = ++FrameScript_Object::s_objectTypes;
    }

    return CSimpleFontString::s_objectType;
}

bool CSimpleFontString::IsA(int32_t type) {
    return type == CSimpleFontString::s_objectType || type == CScriptRegion::s_objectType || type == CScriptObject::s_objectType;
}

bool CSimpleFontString::IsA(const char* typeName) {
    return !SStrCmpI(typeName, CSimpleFontString::s_objectTypeName, STORM_MAX_STR) || !SStrCmpI(typeName, CScriptRegion::s_objectTypeName, STORM_MAX_STR) || !SStrCmpI(typeName, CScriptObject::s_objectTypeName, STORM_MAX_STR);
}

const char* CSimpleFontString::GetObjectTypeName() {
    return CSimpleFontString::s_objectTypeName;
}

int32_t CSimpleFontString::GetScriptMetaTable() {
    return CSimpleFontString::s_metatable;
}

const char* CSimpleFontString::GetFontName() {
    return this->m_fontHandle ? TextBlockGetFontName(this->m_fontHandle) : nullptr;
}

uint32_t CSimpleFontString::GetFontFlags() {
    return this->m_fontHandle ? TextBlockGetFontFlags(this->m_fontHandle) : 0;
}

void CSimpleRender::Init() {
    g_theGxDevicePtr->ShaderCreate(CSimpleRender::s_vertexShader, GxSh_Vertex, "Shaders\\Vertex", "UI", 2);
}

void CSimpleRender::Destroy() {
    for (int32_t i = 0; i < 2; i++) {
        if (CSimpleRender::s_vertexShader[i]) {
            g_theGxDevicePtr->ShaderDestroy(CSimpleRender::s_vertexShader[i]);
        }
    }
}

int32_t CSimpleRender::CalcBatchCounts(CRenderBatch* batch, uint32_t* batchVertices, uint32_t* batchIndices) {
    CGxTex* textureID = reinterpret_cast<CGxTex*>(-1);
    int32_t alphaMode = GxBlends_Last;
    CGxShader* shader = nullptr;
    int32_t batchIndex = -1;
    uint32_t vertTotal = 0;
    uint32_t idxTotal = 0;

    for (uint32_t i = 0; i < batch->m_texturelist.Count(); i++) {
        CSimpleBatchedMesh* entry = &batch->m_texturelist[i];
        STORM_ASSERT(entry->m_positionCount > 0);
        STORM_ASSERT(entry->m_indexCount > 0);
        STORM_ASSERT(entry->m_texSort);

        BOOL changed = 0;

        if (entry->m_texSort != textureID) {
            textureID = entry->m_texSort;
            changed = 1;
        }

        int32_t meshAlphaMode = (entry->m_color && entry->m_alphaMode < GxBlend_Alpha) ? GxBlend_Alpha : entry->m_alphaMode;

        if (meshAlphaMode != alphaMode) {
            alphaMode = meshAlphaMode;
            changed = 1;
        }

        if (entry->m_shader != shader) {
            shader = entry->m_shader;
            changed = 1;
        }

        if (changed || idxTotal + entry->m_indexCount >= 0x20000 || vertTotal + entry->m_positionCount >= 0x10000) {
            if (batchIndex > -1) {
                batchVertices[batchIndex] = vertTotal;
                batchIndices[batchIndex] = idxTotal;
            }

            batchIndex++;
            vertTotal = 0;
            idxTotal = 0;
        }

        vertTotal += entry->m_positionCount;
        idxTotal += entry->m_indexCount;
    }

    if (idxTotal) {
        batchVertices[batchIndex] = vertTotal;
        batchIndices[batchIndex] = idxTotal;
        batchIndex++;
    }

    return batchIndex;
}

void CSimpleRender::BeginShapes() {
    g_theGxDevicePtr->RsPush();

    CGxShader* vertexShader = CSimpleRender::s_vertexShader[0];

    if (vertexShader && vertexShader->Valid()) {
        C44Matrix viewProj;
        GxRsSet(GxRs_VertexShader, vertexShader);
        GxXformViewProjNativeTranspose(viewProj);
        g_theGxDevicePtr->ShaderConstantsSet(GxSh_Vertex, 0, reinterpret_cast<const float*>(&viewProj), 4);
    } else {
        GxRsSet(GxRs_Lighting, 0);
    }

    GxRsSet(GxRs_Fog, 0);
    GxRsSet(GxRs_DepthTest, 0);
    GxRsSet(GxRs_DepthWrite, 0);
}

void CSimpleRender::DrawBatch(CRenderBatch* batch) {
    if (batch->m_special) {
        batch->m_special->Draw(*batch);
        return;
    }

    uint32_t meshCount = batch->m_texturelist.Count();

    if (meshCount) {
        CGxTex* textureID = reinterpret_cast<CGxTex*>(-1);
        int32_t alphaMode = GxBlends_Last;
        CGxShader* shader = nullptr;

        CSimpleRender::BeginShapes();

        uint32_t* batchVertices = static_cast<uint32_t*>(alloca(sizeof(uint32_t) * meshCount));
        uint32_t* batchIndices = static_cast<uint32_t*>(alloca(sizeof(uint32_t) * meshCount));
        CSimpleRender::CalcBatchCounts(batch, batchVertices, batchIndices);

        CGxBuf* vertexBuf = nullptr;
        CGxBuf* indexBuf = nullptr;
        CGxVertexPCT0* vertices = nullptr;
        uint16_t* indices = nullptr;
        uint32_t nBufVertices = 0;
        int32_t nBufIndices = 0;
        int32_t currentBatchIndex = -1;

        for (uint32_t i = 0; i < meshCount; i++) {
            CSimpleBatchedMesh* entry = &batch->m_texturelist[i];
            STORM_ASSERT(entry->m_indices);

            BOOL changed = 0;

            if (entry->m_texSort != textureID) {
                textureID = entry->m_texSort;
                changed = 1;
            }

            int32_t meshAlphaMode = (entry->m_color && entry->m_alphaMode < GxBlend_Alpha) ? GxBlend_Alpha : entry->m_alphaMode;

            if (meshAlphaMode != alphaMode) {
                alphaMode = meshAlphaMode;
                changed = 1;
            }

            if (entry->m_shader != shader) {
                shader = entry->m_shader;
                changed = 1;
            }

            bool newBatch = changed || nBufIndices + entry->m_indexCount >= 0x20000 || nBufVertices + entry->m_positionCount >= 0x10000;

            if (newBatch) {
                if (nBufIndices > 0) {
                    GxBufUnlock(vertexBuf, 0);
                    GxBufUnlock(indexBuf, 0);
                    GxPrimVertexPtr(vertexBuf, GxVBF_PCT);
                    g_theGxDevicePtr->PrimIndexPtr(indexBuf);

                    STORM_ASSERT(batchIndices[currentBatchIndex] == nBufIndices);
                    STORM_ASSERT(batchVertices[currentBatchIndex] == nBufVertices);

                    CGxBatch gxBatch;
                    gxBatch.m_primType = GxPrim_Triangles;
                    gxBatch.m_start = 0;
                    gxBatch.m_count = batchIndices[currentBatchIndex];
                    gxBatch.m_minIndex = 0;
                    gxBatch.m_maxIndex = batchVertices[currentBatchIndex] - 1;
                    GxDraw(&gxBatch, 1);
                }

                currentBatchIndex++;
                nBufIndices = 0;
                nBufVertices = 0;

                GxRsSet(GxRs_Texture0, TextureGetGxTex(entry->m_texture, 1, nullptr));
                GxRsSet(GxRs_BlendingMode, alphaMode);
                GxRsDefault(GxRs_AlphaRef);
                GxRsSet(GxRs_PixelShader, shader);
            }

            if (newBatch || !vertices) {
                STORM_ASSERT(batchVertices[currentBatchIndex] < 65536);
                STORM_ASSERT(batchIndices[currentBatchIndex] < 131072);

                vertexBuf = GxBufStream(GxPoolTarget_Vertex, sizeof(CGxVertexPCT0), batchVertices[currentBatchIndex]);
                indexBuf = GxBufStream(GxPoolTarget_Index, sizeof(uint16_t), batchIndices[currentBatchIndex]);
                vertices = reinterpret_cast<CGxVertexPCT0*>(GxBufLock(vertexBuf));
                indices = reinterpret_cast<uint16_t*>(GxBufLock(indexBuf));
            }

            if (!entry->m_indices) {
                continue;
            }

            for (uint32_t v = 0; v < entry->m_positionCount; v++) {
                vertices->p = entry->m_position[v];

                if (entry->m_color) {
                    CImVector color = entry->m_color[(v * entry->m_colorCount) >> 2];
                    GxFormatColor(color);
                    vertices->c = color;
                } else {
                    CImVector white;
                    white.b = 0xFF;
                    white.g = 0xFF;
                    white.r = 0xFF;
                    white.a = 0xFF;
                    vertices->c = white;
                }

                if (entry->m_onAtlas) {
                    vertices->tc.x = entry->m_atlasScale * entry->m_texCoord[v].x + entry->m_atlasOffset.x;
                    vertices->tc.y = entry->m_atlasScale * entry->m_texCoord[v].y + entry->m_atlasOffset.y;
                } else {
                    vertices->tc = entry->m_texCoord[v];
                }

                vertices++;
            }

            for (uint32_t j = 0; j < entry->m_indexCount; j++) {
                *indices = nBufVertices + entry->m_indices[j];
                indices++;
            }

            nBufVertices += entry->m_positionCount;
            nBufIndices += entry->m_indexCount;
        }

        if (nBufIndices > 0) {
            GxBufUnlock(vertexBuf, sizeof(CGxVertexPCT0) * nBufVertices);
            GxBufUnlock(indexBuf, sizeof(uint16_t) * nBufIndices);
            GxPrimVertexPtr(vertexBuf, GxVBF_PCT);
            g_theGxDevicePtr->PrimIndexPtr(indexBuf);

            STORM_ASSERT(batchIndices[currentBatchIndex] == nBufIndices);
            STORM_ASSERT(batchVertices[currentBatchIndex] == nBufVertices);

            CGxBatch gxBatch;
            gxBatch.m_primType = GxPrim_Triangles;
            gxBatch.m_start = 0;
            gxBatch.m_count = batchIndices[currentBatchIndex];
            gxBatch.m_minIndex = 0;
            gxBatch.m_maxIndex = batchVertices[currentBatchIndex] - 1;
            GxDraw(&gxBatch, 1);
        }

        g_theGxDevicePtr->RsPop();
    }

    if (batch->m_stringbatch) {
        GxuFontRenderBatch(batch->m_stringbatch);
    }

    for (RENDERCALLBACKNODE* node = batch->m_callbacks.Head(); !TSList<RENDERCALLBACKNODE, TSGetLink<RENDERCALLBACKNODE> >::IsEnd(node); node = node->RawNext()) {
        node->m_callback(node->param);
    }
}

void CSimpleFontString::RemoveShadow() {
    if (this->m_styleFlags & TEXTBLOCK_STYLE_FLAGS::TEXTBLOCK_SHADOW) {
        this->m_styleFlags &= ~TEXTBLOCK_STYLE_FLAGS::TEXTBLOCK_SHADOW;

        if (this->m_string) {
            TextBlockRemoveShadow(this->m_string);
        }
    }
}

float CSimpleFontString::GetFontHeight(bool recalculate) {
    float fontHeight = recalculate ? this->m_fontHeight * this->TextScale() : this->m_fontHeight;

    // That font was made with the scale of the text.
    if (recalculate && this->m_fontHandle && (this->m_styleFlags & TEXTBLOCK_STYLE_FLAGS::TEXTBLOCK_FIXED_SIZE)) {
        float ndcHeight = GxuFontGetOneToOneHeight(TextBlockGetFontPtr(this->m_fontHandle)) / this->m_layoutScale;
        NDCToDDC(0.0f, ndcHeight, nullptr, &fontHeight);
    }

    return fontHeight;
}

void CSimpleTexture::StoreAnimPosition() {
    this->CSimpleRegion::StoreAnimPosition();
    this->SetPosition(this->m_rect, this->m_storedPositions);
    memcpy(this->m_positions, this->m_storedPositions, sizeof(this->m_positions));
}

void CSimpleTexture::ResetAnimPosition() {
    this->CSimpleRegion::ResetAnimPosition();
    this->SetPosition(this->m_rect, this->m_positions);
}

/** What the codes of a text are to its letters, from the style of the text. */
static uint32_t IgnoredCodes(uint32_t styleFlags) {
    constexpr std::pair<uint32_t, uint32_t> CODES[] = {
        { TEXTBLOCK_STYLE_FLAGS::TEXTBLOCK_IGNORE_COLOR_CODES, EGxStringFlags_IgnoreColorCodes },
        { TEXTBLOCK_STYLE_FLAGS::TEXTBLOCK_IGNORE_NEWLINE_CODES, EGxStringFlags_IgnoreNewlineCodes },
        { TEXTBLOCK_STYLE_FLAGS::TEXTBLOCK_IGNORE_HYPERLINK_CODES, EGxStringFlags_IgnoreHyperlinkCodes },
        { TEXTBLOCK_STYLE_FLAGS::TEXTBLOCK_IGNORE_PIPE_CODES, EGxStringFlags_IgnorePipeCodes },
        { TEXTBLOCK_STYLE_FLAGS::TEXTBLOCK_IGNORE_TEXTURE_CODES, EGxStringFlags_IgnoreTextureCodes },
    };
    uint32_t ignored = 0;

    for (const auto& [style, flag] : CODES) {
        ignored |= styleFlags & style ? flag : 0;
    }

    return ignored;
}

/** Calls `visit` with each code or letter of the text and the bytes up to its end. */
template <class Visit>
static void ForEachCode(const char* text, uint32_t styleFlags, Visit visit) {
    const uint32_t ignored = IgnoredCodes(styleFlags);
    const char* place = text;

    while (*place) {
        int32_t advance = 0;
        uint32_t wide = 0;
        const QUOTEDCODE code = GxuDetermineQuotedCode(place, advance, nullptr, ignored, wide);
        place += std::max(advance, 1);
        visit(code, static_cast<std::size_t>(place - text));
    }
}

static bool IsLetter(QUOTEDCODE code) {
    return code == CODE_INVALIDCODE || code == CODE_PIPE;
}

const char* CSimpleFontString::CutToLines(uint32_t lines, float width, float height) {
    // A text without a width has the lines it was given.
    constexpr float WIDEST = 1000.0f;
    const float fontHeight = this->GetFontHeight(true);
    const float lineHeight = fontHeight * this->m_layoutScale;
    // As the lines are measured. The part of a line more is for what the roundings leave out.
    constexpr float SLACK = 0.25f;
    const float spacing = CSimpleTop::RoundToPixelHeight(this->m_spacing * this->m_layoutScale);
    const float within = width > 0.0f ? width : WIDEST;
    float most = lineHeight * (static_cast<float>(lines) + SLACK) + spacing * static_cast<float>(lines - 1);

    if (height > 0.0f) {
        most = std::min(most, std::max(height, lineHeight));
    }

    const auto fits = [&](const char* text, std::size_t bytes) {
        const auto count = static_cast<uint32_t>(bytes);
        return TextBlockGetMaxCharsWithinWidthAndHeight(this->m_fontHandle, text, this->m_layoutScale * fontHeight, within, most, count, this->m_layoutScale * this->m_shadowOffset.x, this->m_layoutScale, this->m_layoutScale * this->m_spacing, this->m_styleFlags) >= count;
    };

    if (fits(this->m_text, std::strlen(this->m_text))) {
        return this->m_text;
    }

    struct Cut {
        std::size_t bytes;
        bool isInLink;
    };

    static std::vector<Cut> s_cuts;
    static std::string s_cutText;
    bool isInLink = false;
    s_cuts.assign(1, { 0, false });

    ForEachCode(this->m_text, this->m_styleFlags, [&](QUOTEDCODE code, std::size_t bytes) {
        if (code == CODE_HYPERLINKSTART || code == CODE_HYPERLINKSTOP) {
            isInLink = code == CODE_HYPERLINKSTART;
        } else if (IsLetter(code) || code == CODE_EMBEDDEDTEXTURESTART) {
            s_cuts.push_back({ bytes, isInLink });
        }
    });

    const auto cutAt = [&](const Cut& cut) {
        s_cutText.assign(this->m_text, cut.bytes);
        s_cutText += cut.isInLink ? "...|h" : "...";
    };

    // The more of it there is, the more room it takes. When not even the points fit they are shown alone.
    const auto end = std::ranges::partition_point(s_cuts, [&](const Cut& cut) {
        cutAt(cut);
        return fits(s_cutText.c_str(), s_cutText.size());
    });
    cutAt(end == s_cuts.begin() ? *end : *std::prev(end));
    return s_cutText.c_str();
}

const char* CSimpleFontString::GetDisplayText(float width, float height) {
    const char* text = this->m_text && *this->m_text ? this->m_text : nullptr;

    if (this->m_textLook && this->m_textLook->maxLines && this->m_fontHandle && text) {
        return this->CutToLines(this->m_textLook->maxLines, width, height);
    }

    if (!this->m_fontHandle || !text || !*text || width <= 0.0f) {
        return text;
    }

    const uint32_t maxLines = this->m_textLook ? 0 : this->m_maxLines & MAX_LINES_MASK;

    if (!maxLines && height <= 0.0f) {
        return text;
    }

    float fontHeight = this->GetFontHeight(true);
    float lineHeight = (CSimpleTop::RoundToPixelHeight(this->m_spacing) + fontHeight) * this->m_layoutScale;

    if (maxLines) {
        height = lineHeight * maxLines;
    } else if (lineHeight >= height) {
        height = lineHeight;
    }

    uint32_t numBytes = SStrLen(text);

    if (TextBlockGetMaxCharsWithinWidthAndHeight(this->m_fontHandle, text, this->m_layoutScale * fontHeight, width, height, numBytes, this->m_layoutScale * this->m_shadowOffset.x, this->m_layoutScale, this->m_layoutScale * this->m_spacing, this->m_styleFlags) >= numBytes) {
        return text;
    }

    if (numBytes >= sizeof(s_displayText) - 4) {
        numBytes = sizeof(s_displayText) - 4;
    }

    SStrCopy(s_displayText, text, sizeof(s_displayText));

    uint32_t count;

    do {
        if (numBytes) {
            char ch;

            do {
                ch = s_displayText[numBytes - 1];
                numBytes--;
            } while ((ch & 0xC0) == 0x80 && numBytes);
        }

        SStrCopy(&s_displayText[numBytes], "...", STORM_MAX_STR);
        count = TextBlockGetMaxCharsWithinWidthAndHeight(this->m_fontHandle, s_displayText, this->m_layoutScale * fontHeight, width, height, numBytes + 3, this->m_layoutScale * this->m_shadowOffset.x, this->m_layoutScale, this->m_layoutScale * this->m_spacing, this->m_styleFlags);
    } while (numBytes && count < numBytes + 3);

    return s_displayText;
}

bool CSimpleFontString::SetLayoutScale(float scale, bool force) {
    if (!this->CLayoutFrame::SetLayoutScale(scale, force)) {
        return false;
    }

    this->RemakeFont();
    return true;
}

/** For the scales of now: the letters are drawn at their size, not stretched to it. */
void CSimpleFontString::RemakeFont() {
    if (this->m_fontHandle) {
        char fontName[1024];
        SStrCopy(fontName, this->GetFontName(), sizeof(fontName));

        uint32_t fontFlags = this->GetFontFlags();
        float fontHeight = this->m_fontHeight;
        HTEXTFONT font = nullptr;

        if (fontHeight == 0.0f || (font = TextBlockGenerateFont(fontName, fontFlags, fontHeight * this->TextScale() * this->m_layoutScale)) != nullptr) {
            this->m_fontHeight = fontHeight;

            if (this->m_string) {
                HandleClose(reinterpret_cast<HOBJECT>(this->m_string));
                this->m_string = nullptr;
            }

            if (this->m_fontHandle) {
                HandleClose(reinterpret_cast<HOBJECT>(this->m_fontHandle));
            }

            this->m_fontHandle = font;

            if (font) {
                this->m_cachedWidth = 0.0f;
                this->m_cachedHeight = 0.0f;

                if (this->m_string) {
                    HandleClose(reinterpret_cast<HOBJECT>(this->m_string));
                    this->m_string = nullptr;
                }

                this->m_layoutFlags &= ~CLayoutFrame::LayoutFlags::LAYOUT_RECT_VALID;
                this->Resize(0);
            }
        }
    }
}

void CSimpleFontString::SetTextLook(const std::optional<TextLook>& look) {
    if (this->m_textLook == look) {
        return;
    }

    const TextLook before = this->m_textLook.value_or(TextLook());
    const TextLook after = look.value_or(TextLook());
    const bool isSameText = this->m_textLook.has_value() == look.has_value() && before.maxLines == after.maxLines && before.scale == after.scale;
    this->m_textLook = look;

    // A fade can go on at each frame: the text is not measured again for it.
    if (isSameText && before.fadeStart >= 0 && after.fadeStart >= 0) {
        this->ColourIcons();
    } else if (isSameText && this->m_string) {
        this->UpdateString();
    } else {
        if (before.scale != after.scale) {
            this->RemakeFont();
        }

        this->ClearString();
    }
}

/** A fade of the letters. */
struct LetterFade {
    int32_t length; // To ask the letters for.
    float letters; // After so many of them they are gone.
};

/** The one from `alpha` that ends nearest to so many letters. */
static LetterFade FadeFor(uint8_t alpha, int32_t letters) {
    if (!alpha) {
        return { 1, 1.0f };
    }

    // Each letter takes two steps, and a step is a whole part of 255: with the length asked for, or with one more.
    constexpr int32_t STEPS = 2;
    const auto with = [alpha](int32_t length) { return LetterFade{ length, static_cast<float>(alpha) / static_cast<float>(STEPS * (alpha / length)) }; };
    const int32_t count = std::min<int32_t>(letters, alpha) * STEPS;
    const LetterFade longer = with(std::min<int32_t>(count, alpha));
    const LetterFade shorter = with(std::max(alpha / (alpha / longer.length + 1), 1));
    const auto distance = [letters](const LetterFade& fade) { return std::fabs(fade.letters - static_cast<float>(letters)); };
    return distance(shorter) < distance(longer) ? shorter : longer;
}

void CSimpleFontString::FadeLetters() {
    if (this->m_string && this->HasFade()) {
        TextBlockSetGradient(this->m_string, this->m_textLook->fadeStart, FadeFor(TextBlockGetStringPtr(this->m_string)->m_fontColor.a, this->m_textLook->fadeLength).length);
    }
}

void CSimpleTexture::Draw(CRenderBatch* batch) {
    if (this->m_texture) {
        batch->QueueTexture(this, this->m_subLevel);
    }
}

void CSimpleFontString::QueueTextures(CRenderBatch* batch) {
    for (CSimpleEmbeddedTexture* embedded = this->m_textures.Head(); !TSList<CSimpleEmbeddedTexture, TSGetExplicitLink<CSimpleEmbeddedTexture> >::IsEnd(embedded); embedded = this->m_textures.RawNext(embedded)) {
        if (embedded->m_texture && embedded->m_texture->m_texture) {
            embedded->m_texture->m_look = this->m_look & WHOLE_PIXELS;
            batch->QueueTexture(embedded->m_texture, this->m_subLevel);
        }
    }
}

void CSimpleFontString::Draw(CRenderBatch* batch) {
    if (this->m_fontHandle && this->m_text && *this->m_text) {
        batch->QueueFontString(this);
        this->QueueTextures(batch);
    }
}

void CSimpleFontString::FreeEmbeddedTextures() {
    CSimpleEmbeddedTexture* embedded = this->m_textures.Head();

    while (!TSList<CSimpleEmbeddedTexture, TSGetExplicitLink<CSimpleEmbeddedTexture> >::IsEnd(embedded)) {
        CSimpleEmbeddedTexture* next = this->m_textures.RawNext(embedded);
        this->m_textures.UnlinkNode(embedded);
        embedded->m_texture->m_shown = 0;
        embedded->m_texture->HideThis();

        if (embedded->m_texture->m_animated) {
            embedded->m_texture->m_animated.reset();
            embedded->m_texture->OnAnimatedLook(true);
        }

        s_embeddedTextureStorage.LinkToTail(embedded);
        embedded = next;
    }
}

void CSimpleFontString::FreeEmbededTextureStorage() {
    CSimpleEmbeddedTexture* embedded = s_embeddedTextureStorage.Head();

    while (!TSList<CSimpleEmbeddedTexture, TSGetExplicitLink<CSimpleEmbeddedTexture> >::IsEnd(embedded)) {
        embedded = s_embeddedTextureStorage.DeleteNode(embedded);
    }
}

CSimpleEmbeddedTexture* CSimpleFontString::GetEmbeddedTextureFromStorage() {
    CSimpleEmbeddedTexture* embedded = s_embeddedTextureStorage.Head();

    if (embedded) {
        s_embeddedTextureStorage.UnlinkNode(embedded);
        return embedded;
    }

    return new (SMemAlloc(sizeof(CSimpleEmbeddedTexture), __FILE__, __LINE__, 0)) CSimpleEmbeddedTexture;
}

void CSimpleFontString::RefreshEmbeddedTextures() {
    const GXUEMBEDDEDTEXTUREINFO* info;
    uint32_t count = GxuFontStringEmbeddedTextureInfo(this->m_string ? TextBlockGetStringPtr(this->m_string) : nullptr, info);

    for (uint32_t i = 0; i < count; i++) {
        CSimpleEmbeddedTexture* embedded = CSimpleFontString::GetEmbeddedTextureFromStorage();
        this->m_textures.LinkToTail(embedded);
        embedded->InitEmbeddedTexture(this, &info[i]);
        this->MoveIcon(*embedded->m_texture);
    }
}

void CSimpleFontString::operator delete(void* ptr) {
    if (ptr) {
        CSimpleFontString::s_allocator.PutData(ptr, nullptr, 0);
    }
}

CSimpleFontString::CSimpleFontString(CSimpleFrame* frame, uint32_t drawLayer, bool show) : CSimpleRegion(frame, drawLayer, show) {
    this->m_spacing = 0.0f;
    this->m_cachedWidth = 0.0f;
    this->m_cachedHeight = 0.0f;
    this->m_fontHandle = nullptr;
    this->m_textMaxSize = 0;
    this->m_textCurSize = 0;
    this->m_text = nullptr;
    this->m_string = nullptr;
    this->m_shadowColor.a = 0xFF;
    this->m_alphaGradientStart = -1;
    this->m_styleFlags = TEXTBLOCK_STYLE_FLAGS::TEXTBLOCK_DEFAULT_STYLE;
    this->m_settableStyleFlags = TEXTBLOCK_STYLE_FLAGS::TEXTBLOCK_DEFAULT_SETTABLE_STYLE;
    this->m_maxLines = (this->m_maxLines & ~(MAX_LINES_MASK | MAX_LINES_LOAD_XML_FONT)) | MAX_LINES_LOAD_XML_FONT;
    s_fontStringCount++;
}

CSimpleFontString::~CSimpleFontString() {
    this->FreeEmbeddedTextures();

    if (this->m_text) {
        SMemFree(this->m_text, __FILE__, __LINE__, 0);
        this->m_text = nullptr;
    }

    this->SetFont(nullptr, 0.0f, 0, false);

    s_fontStringCount--;
}

void CSimpleFontString::SetTextLength(uint32_t size) {
    if (size == this->m_textMaxSize) {
        return;
    }

    if (size) {
        char* text = static_cast<char*>(SMemAlloc(size + 1, __FILE__, __LINE__, 0));
        *text = 0;

        STORM_ASSERT(!m_text || !*m_text);

        if (this->m_text) {
            SMemFree(this->m_text, __FILE__, __LINE__, 0);
        }

        this->m_text = text;
        this->m_textCurSize = size;
    }

    this->m_textMaxSize = size;
}

bool CSimpleFontString::SetAlphaGradient(int32_t startChar, int32_t length) {
    this->m_alphaGradientStart = startChar;
    this->m_alphaGradientLength = length;

    return !this->m_string || TextBlockSetGradient(this->m_string, startChar, length) < 2;
}

void CSimpleFontString::SetWidth(float width) {
    this->CLayoutFrame::SetWidth(width);
    this->m_cachedWidth = 0.0f;
    this->m_cachedHeight = 0.0f;
}

void CSimpleFontString::SetHeight(float height) {
    this->CLayoutFrame::SetHeight(height);
    this->m_cachedWidth = 0.0f;
    this->m_cachedHeight = 0.0f;
}

float CSimpleFontString::GetTextWidth(const char* text, uint32_t textBytes) {
    float extent = 0.0f;

    if (!this->m_fontHandle) {
        return extent;
    }

    if (!textBytes) {
        textBytes = SStrLen(text);
    }

    TextBlockGetTextExtent(this->m_fontHandle, text, textBytes, this->m_layoutScale * this->GetFontHeight(true), &extent, this->m_shadowOffset.x * this->m_layoutScale, this->m_layoutScale, 0.0f, this->m_styleFlags);

    return extent / this->m_layoutScale;
}

uint32_t CSimpleFontString::WrapText(const char* text, float maxWidth, uint32_t* lineOffsets, uint32_t maxLines) {
    if (!this->m_fontHandle) {
        return 0;
    }

    return TextBlockWrapText(this->m_fontHandle, text, this->GetFontHeight(true) * this->m_layoutScale, maxWidth * this->m_layoutScale, lineOffsets, maxLines, this->m_shadowOffset.x * this->m_layoutScale, this->m_layoutScale, 0.0f, this->m_styleFlags);
}

uint32_t CSimpleFontString::GetNumCharsWithinWidth(const char* text, uint32_t textBytes, float maxWidth) {
    if (!this->m_fontHandle) {
        return 0;
    }

    if (!textBytes) {
        textBytes = SStrLen(text);
    }

    float extent;

    return TextBlockGetMaxCharsWithinWidth(this->m_fontHandle, text, this->m_layoutScale * this->GetFontHeight(true), this->m_layoutScale * maxWidth, textBytes, &extent, this->m_shadowOffset.x * this->m_layoutScale, this->m_layoutScale, 0.0f, this->m_styleFlags);
}

uint32_t CSimpleFontString::GetNumCharsWithinWidthFromEnd(const char* text, uint32_t textBytes, float maxWidth) {
    if (!this->m_fontHandle) {
        return 0;
    }

    if (!textBytes) {
        textBytes = SStrLen(text);
    }

    float extent;

    return TextBlockGetMaxCharsWithinWidthFromEnd(this->m_fontHandle, text, this->m_layoutScale * this->GetFontHeight(true), this->m_layoutScale * maxWidth, textBytes, &extent, this->m_shadowOffset.x * this->m_layoutScale, this->m_layoutScale, 0.0f, this->m_styleFlags);
}

void CSimpleFontString::OnScreenSizeChanged() {
    this->m_cachedWidth = 0.0f;
    this->m_cachedHeight = 0.0f;
    this->Resize(0);
}

void CSimpleFontString::AddAnimTranslation(const C2Vector& translation) {
    if (this->m_string) {
        C3Vector position = this->m_placedPosition;
        ApplyTranslationAnim(position, translation);
        this->PlaceString(position);
    }
}

void CSimpleFontString::PlaceString(const C3Vector& position) {
    const AnimatedLook* look = this->GetAnimatedLook();
    this->m_placedPosition = position;

    if (look && look->move.isUsed) {
        const float unit = 1.0f / TextureShape::UnitsOf(*this, 1.0f);
        TextBlockSetStringPos(this->m_string, C3Vector(position.x + look->move.Of(0, 0.0f) * unit, position.y + look->move.Of(1, 0.0f) * unit, position.z));
    } else {
        TextBlockSetStringPos(this->m_string, position);
    }
}

void CSimpleFontString::MoveIcon(CSimpleTexture& icon) const {
    const AnimatedLook* look = this->GetAnimatedLook();

    if (look && look->move.isUsed) {
        if (!icon.m_animated) {
            icon.m_animated = std::make_unique<AnimatedTarget>();
        }

        // The icon has no frame, and so not the scale of the text.
        const float scale = this->m_layoutScale / icon.m_layoutScale;
        icon.m_animated->isActive = true;
        icon.m_animated->look.Clear();
        icon.m_animated->look.move.Add({ look->move.Of(0, 0.0f) * scale, look->move.Of(1, 0.0f) * scale }, false);
    } else if (icon.m_animated) {
        icon.m_animated.reset();
    } else {
        return;
    }

    icon.OnAnimatedLook(true);
}

uint8_t CSimpleFontString::IconAlpha() {
    const AnimatedLook* look = this->GetAnimatedLook();
    const uint8_t own = look && look->HasColours() ? this->LookedColors()[0].a : this->GetVertexAlpha();
    const bool hasFrame = this->m_parent && !(this->m_look & OWN_ALPHA);
    const uint32_t atRest = hasFrame ? this->m_parent->DrawnAlphaAtRest() : 0xFF;
    const uint32_t drawn = hasFrame ? this->m_parent->DrawnAlpha() : atRest;

    if (drawn == atRest) {
        return own;
    }

    return static_cast<uint8_t>(std::min<uint32_t>(own * drawn / (atRest ? atRest : 0xFF), 0xFF));
}

void CSimpleFontString::OnAnimatedLook(bool isChanged) {
    if (!isChanged) {
        return;
    }

    this->OnColorChanged(false);

    if (this->m_string) {
        this->PlaceString(this->m_placedPosition);
    }

    bool hasIcons = false;

    for (CSimpleEmbeddedTexture* embedded = this->m_textures.Head(); !TSList<CSimpleEmbeddedTexture, TSGetExplicitLink<CSimpleEmbeddedTexture> >::IsEnd(embedded); embedded = this->m_textures.RawNext(embedded)) {
        this->MoveIcon(*embedded->m_texture);
        hasIcons = true;
    }

    // The batch holds no text beside the screen, and has to know which icons can move.
    const AnimatedTarget& animated = *this->m_animated;
    const bool isMoved = animated.isActive && animated.look.move.isUsed;
    const bool wasMoved = animated.wasActive && animated.last.move.isUsed;

    if (isMoved != wasMoved && (hasIcons || IsRectOffscreen(this->m_rect))) {
        this->OnRegionChanged();
    }
}

void CSimpleFontString::ClearString() {
    this->m_cachedWidth = 0.0f;
    this->m_cachedHeight = 0.0f;

    if (this->m_string) {
        HandleClose(reinterpret_cast<HOBJECT>(this->m_string));
        this->m_string = nullptr;
    }

    this->m_layoutFlags &= ~CLayoutFrame::LayoutFlags::LAYOUT_RECT_VALID;
    this->Resize(0);
}

void CSimpleFontString::PostLoadXML(XMLNode* node, CStatus* status) {
    if (!this->m_parent || this->HasAnyFramepoints()) {
        return;
    }

    if (this->m_styleFlags & TEXTBLOCK_STYLE_FLAGS::TEXTBLOCK_JUSTIFY_LEFT) {
        this->SetPoint(FRAMEPOINT_LEFT, this->m_parent, FRAMEPOINT_LEFT, 0.0f, 0.0f, 1);
    } else if (this->m_styleFlags & TEXTBLOCK_STYLE_FLAGS::TEXTBLOCK_JUSTIFY_RIGHT) {
        this->SetPoint(FRAMEPOINT_RIGHT, this->m_parent, FRAMEPOINT_RIGHT, 0.0f, 0.0f, 1);
    } else {
        this->SetPoint(FRAMEPOINT_CENTER, this->m_parent, FRAMEPOINT_CENTER, 0.0f, 0.0f, 1);
    }
}

int32_t CSimpleFontString::SetFont(const char* fontName, float fontHeight, uint32_t fontFlags, bool force) {
    if (!force) {
        const char* currentName = this->GetFontName();

        if (fontName && currentName && !SStrCmpI(fontName, currentName, STORM_MAX_STR) && fequal(fontHeight, this->m_fontHeight) && fontFlags == this->GetFontFlags()) {
            return 1;
        }
    }

    HTEXTFONT font = nullptr;

    if (fontName && fontHeight != 0.0f) {
        font = TextBlockGenerateFont(fontName, fontFlags, fontHeight * this->TextScale() * this->m_layoutScale);

        if (!font) {
            return 0;
        }
    }

    this->m_fontHeight = fontHeight;

    if (this->m_string) {
        HandleClose(reinterpret_cast<HOBJECT>(this->m_string));
        this->m_string = nullptr;
    }

    if (this->m_fontHandle) {
        HandleClose(reinterpret_cast<HOBJECT>(this->m_fontHandle));
    }

    this->m_fontHandle = font;

    if (font) {
        this->ClearString();
    }

    return 1;
}

void CSimpleFontString::SetTextHeight(float height) {
    STORM_ASSERT(height > 0);

    if (fabsf(height - this->m_fontHeight) >= 0.00000023841858f) {
        this->m_fontHeight = height;
        this->m_styleFlags &= ~TEXTBLOCK_STYLE_FLAGS::TEXTBLOCK_FIXED_SIZE;
        this->ClearString();
    }
}

void CSimpleFontString::SetText(const char* text, int32_t process) {
    if (text && process) {
        text = LanguageProcess(text);
    }

    if ((!text || !*text) && (!this->m_text || !*this->m_text)) {
        return;
    }

    if (text) {
        if (this->m_text && !SStrCmp(text, this->m_text, STORM_MAX_STR)) {
            return;
        }

        if (*text) {
            if (this->m_textMaxSize) {
                SStrCopy(this->m_text, text, this->m_textMaxSize);
            } else {
                uint32_t length = SStrLen(text);

                if (length > this->m_textCurSize) {
                    if (this->m_text) {
                        SMemFree(this->m_text, __FILE__, __LINE__, 0);
                    }

                    this->m_text = SStrDupA(text, __FILE__, __LINE__);
                    this->m_textCurSize = length;
                } else {
                    SStrCopy(this->m_text, text, STORM_MAX_STR);
                }
            }

            this->ClearString();
            return;
        }
    }

    if (this->m_text) {
        *this->m_text = 0;
    }

    this->ClearString();
}

void CSimpleFontString::SetJustificationOffset(float x, float y) {
    if (x == this->m_justificationOffset.x && this->m_justificationOffset.y == y) {
        return;
    }

    this->m_justificationOffset.x = x;
    this->m_justificationOffset.y = y;

    if (this->m_string) {
        C3Vector position;
        position.x = this->m_layoutScale * this->m_justificationOffset.x + this->m_rect.minX;
        position.y = this->m_justificationOffset.y * this->m_layoutScale + this->m_rect.minY;
        position.z = this->m_layoutDepth;
        this->PlaceString(position);
    }
}

void CSimpleFontString::AddShadow(const CImVector& color, const C2Vector& offset) {
    if ((this->m_styleFlags & TEXTBLOCK_STYLE_FLAGS::TEXTBLOCK_SHADOW) && *reinterpret_cast<const uint32_t*>(&color) == *reinterpret_cast<uint32_t*>(&this->m_shadowColor) && this->m_shadowOffset.x == offset.x && this->m_shadowOffset.y == offset.y) {
        return;
    }

    this->m_styleFlags |= TEXTBLOCK_STYLE_FLAGS::TEXTBLOCK_SHADOW;
    this->m_shadowColor = color;
    this->m_shadowOffset = offset;

    if (this->m_string) {
        CImVector shadowColor = this->m_shadowColor;
        C2Vector shadowOffset;
        shadowOffset.x = this->m_shadowOffset.x * this->m_layoutScale;
        shadowOffset.y = this->m_shadowOffset.y * this->m_layoutScale;
        uint8_t alpha = this->FrameAlpha();
        shadowColor.a = this->m_shadowColor.a * alpha / 255;
        TextBlockAddShadow(this->m_string, shadowColor, shadowOffset);
    }
}

void CSimpleFontString::SetShadowOffset(const C2Vector& offset) {
    if (this->m_shadowOffset.x == offset.x && this->m_shadowOffset.y == offset.y) {
        return;
    }

    this->m_shadowOffset = offset;

    if (this->m_shadowOffset.x == 0.0f && this->m_shadowOffset.y == 0.0f) {
        this->RemoveShadow();
    } else {
        this->AddShadow(this->m_shadowColor, this->m_shadowOffset);
    }

    this->ClearString();
}

float CSimpleFontString::GetStringWidth() {
    if (this->m_cachedWidth == 0.0f && this->m_fontHandle) {
        const char* text = this->GetDisplayText(this->CLayoutFrame::GetWidth() * this->m_layoutScale, this->CLayoutFrame::GetHeight() * this->m_layoutScale);

        if (text && *text) {
            TextBlockGetTextExtent(this->m_fontHandle, text, SStrLen(text), this->GetFontHeight(true) * this->m_layoutScale, &this->m_cachedWidth, this->m_shadowOffset.x * this->m_layoutScale, this->m_layoutScale, 0.0f, this->m_styleFlags);
        }
    }

    return this->m_cachedWidth / this->m_layoutScale;
}

float CSimpleFontString::GetWidth() {
    float width = this->CLayoutFrame::GetWidth();

    if (width == 0.0f) {
        width = this->GetStringWidth();
    }

    return width > NDCToDDCWidth(1.0f / (CoordinateGetAspectCompensation() * 1024.0f)) ? width : NDCToDDCWidth(1.0f / (CoordinateGetAspectCompensation() * 1024.0f));
}

float CSimpleFontString::GetStringHeight() {
    if (this->m_cachedHeight == 0.0f && this->m_fontHandle) {
        const char* text = this->GetDisplayText(this->CLayoutFrame::GetWidth() * this->m_layoutScale, this->CLayoutFrame::GetHeight() * this->m_layoutScale);

        if (text && *text) {
            C2Vector shadowOffset;
            shadowOffset.x = this->m_shadowOffset.x * this->m_layoutScale;
            shadowOffset.y = this->m_layoutScale * this->m_shadowOffset.y;
            this->m_cachedHeight = TextBlockGetWrappedTextHeight(this->m_fontHandle, text, this->GetFontHeight(true) * this->m_layoutScale, this->GetWidth() * this->m_layoutScale, shadowOffset, this->m_layoutScale, this->m_spacing * this->m_layoutScale, this->m_styleFlags);
        }
    }

    return this->m_cachedHeight / this->m_layoutScale;
}

float CSimpleFontString::GetHeight() {
    float height = this->CLayoutFrame::GetHeight();

    if (height == 0.0f) {
        height = this->GetStringHeight();
    }

    return height > NDCToDDCWidth(1.0f / (CoordinateGetAspectCompensation() * 1024.0f)) ? height : NDCToDDCWidth(1.0f / (CoordinateGetAspectCompensation() * 1024.0f));
}

bool CSimpleFontString::SetLayoutDepth(float depth, bool force) {
    if (!this->CLayoutFrame::SetLayoutDepth(depth, force)) {
        return false;
    }

    if (this->m_string) {
        C3Vector position;
        position.x = this->m_justificationOffset.x * this->m_layoutScale + this->m_rect.minX;
        position.y = this->m_justificationOffset.y * this->m_layoutScale + this->m_rect.minY;
        position.z = this->m_layoutDepth;
        this->PlaceString(position);
    }

    return true;
}

void CSimpleFontString::PreOnAnimUpdate() {
    if (!this->m_animating) {
        return;
    }

    if (this->m_string) {
        this->PlaceString(this->m_animPosition);
    }

    if (this->m_animAlpha) {
        this->SetVertexAlpha(this->m_animSavedAlpha);
    }
}

void CSimpleFontString::StoreAnimPosition() {
    this->CSimpleRegion::StoreAnimPosition();
    this->m_animPosition.x = this->m_justificationOffset.x * this->m_layoutScale + this->m_rect.minX;
    this->m_animPosition.y = this->m_justificationOffset.y * this->m_layoutScale + this->m_rect.minY;
    this->m_animPosition.z = this->m_layoutDepth;

    if (this->m_string) {
        this->PlaceString(this->m_animPosition);
    }
}

void CSimpleFontString::ResetAnimPosition() {
    this->CSimpleRegion::ResetAnimPosition();
    this->m_animPosition.x = this->m_justificationOffset.x * this->m_layoutScale + this->m_rect.minX;
    this->m_animPosition.y = this->m_justificationOffset.y * this->m_layoutScale + this->m_rect.minY;
    this->m_animPosition.z = this->m_layoutDepth;

    if (this->m_string) {
        this->PlaceString(this->m_animPosition);
    }
}

void CSimpleFontString::OnColorChanged(bool changed) {
    this->CSimpleRegion::OnColorChanged(changed);
    const AnimatedLook* look = this->GetAnimatedLook();
    const bool isLooked = look && look->HasColours();

    if (this->m_string) {
        CImVector color;
        color.b = 0xFF;
        color.g = 0xFF;
        color.r = 0xFF;
        color.a = 0xFF;

        if (isLooked) {
            color = this->DrawnColors()[0];
        } else if (this->m_colorCount == 1) {
            color = this->m_colors[0];
        }

        TextBlockUpdateColor(this->m_string, color);

        if (this->m_styleFlags & TEXTBLOCK_STYLE_FLAGS::TEXTBLOCK_SHADOW) {
            CImVector shadowColor = this->m_shadowColor;
            C2Vector shadowOffset;
            shadowOffset.x = this->m_shadowOffset.x * this->m_layoutScale;
            shadowOffset.y = this->m_shadowOffset.y * this->m_layoutScale;
            uint8_t alpha = this->FrameAlpha();
            shadowColor.a = this->m_shadowColor.a * alpha / 255;
            TextBlockAddShadow(this->m_string, shadowColor, shadowOffset);
        }
    }

    this->ColourIcons();
}

void CSimpleFontString::ColourIcons() {
    // The letters before each icon.
    std::vector<int32_t> places;
    float length = 1.0f;

    if (this->HasFade() && this->m_string && this->m_textures.Head()) {
        length = FadeFor(TextBlockGetStringPtr(this->m_string)->m_fontColor.a, this->m_textLook->fadeLength).letters;
        ForEachCode(TextBlockGetStringPtr(this->m_string)->m_text, this->m_styleFlags, [&places, letters = 0](QUOTEDCODE code, std::size_t) mutable {
            if (code == CODE_EMBEDDEDTEXTURESTART) {
                places.push_back(letters);
            } else if (IsLetter(code)) {
                letters++;
            }
        });
    }

    const auto fade = [this, length](int32_t place) { return 1.0f - std::clamp(static_cast<float>(place - this->m_textLook->fadeStart) / length, 0.0f, 1.0f); };
    std::size_t icon = 0;

    for (CSimpleEmbeddedTexture* embedded = this->m_textures.Head(); !TSList<CSimpleEmbeddedTexture, TSGetExplicitLink<CSimpleEmbeddedTexture> >::IsEnd(embedded); embedded = this->m_textures.RawNext(embedded), icon++) {
        if (embedded->m_texture && embedded->m_texture->m_texture) {
            CSimpleTexture* texture = embedded->m_texture;
            const uint8_t whole = this->IconAlpha();
            const uint8_t alpha = icon < places.size() ? static_cast<uint8_t>(std::lround(static_cast<float>(whole) * fade(places[icon]))) : whole;
            const uint32_t colorCount = texture->m_colorCount;
            CImVector textureColor;
            texture->GetVertexColor(textureColor);
            textureColor.a = alpha;
            texture->SetVertexColor(textureColor);

            // The icon has no frame to tell that it is drawn in colour from now on.
            if (texture->m_colorCount != colorCount && alpha != this->GetVertexAlpha()) {
                this->OnRegionChanged();
            }
        }
    }
}

void CSimpleFontString::UpdateString() {
    if (!(this->m_layoutFlags & CLayoutFrame::LayoutFlags::LAYOUT_RECT_VALID)) {
        return;
    }

    if (this->m_string) {
        HandleClose(reinterpret_cast<HOBJECT>(this->m_string));
        this->m_string = nullptr;
    }

    this->FreeEmbeddedTextures();

    if (!(this->m_rect.maxY > this->m_rect.minY) || !(this->m_rect.maxX > this->m_rect.minX)) {
        return;
    }

    if (this->m_fontHandle && this->m_text && *this->m_text) {
        C3Vector position;
        position.x = this->m_justificationOffset.x * this->m_layoutScale + this->m_rect.minX;
        position.y = this->m_justificationOffset.y * this->m_layoutScale + this->m_rect.minY;
        position.z = this->m_layoutDepth;

        float width = this->CLayoutFrame::GetWidth();
        width = width != 0.0f ? width * this->m_layoutScale : this->m_cachedWidth;

        if (fnotequalz(width, this->m_rect.maxX - this->m_rect.minX, 0.00001f)) {
            width = this->m_rect.maxX - this->m_rect.minX;
        }

        float height = this->CLayoutFrame::GetHeight();
        height = height != 0.0f ? height * this->m_layoutScale : this->m_cachedHeight;

        if (fnotequalz(height, this->m_rect.maxY - this->m_rect.minY, 0.00001f)) {
            height = this->m_rect.maxY - this->m_rect.minY;
        }

        const char* text = this->GetDisplayText(width, height);
        uint32_t styleFlags = this->m_styleFlags;

        CImVector color;
        color.b = 0xFF;
        color.g = 0xFF;
        color.r = 0xFF;
        color.a = 0xFF;

        if (!(styleFlags & TEXTBLOCK_STYLE_FLAGS::TEXTBLOCK_UNIFORM_COLOR)) {
            bool hasColorCode = false;

            for (int32_t i = 0; text[i]; i++) {
                if (text[i] == '|') {
                    if (text[i + 1] == '|') {
                        i++;
                    } else if (text[i + 1] == 'C' || text[i + 1] == 'c') {
                        hasColorCode = true;
                        break;
                    }
                }
            }

            if (!hasColorCode) {
                styleFlags |= TEXTBLOCK_STYLE_FLAGS::TEXTBLOCK_UNIFORM_COLOR;
            }
        }

        const AnimatedLook* look = this->GetAnimatedLook();

        if (look && look->HasColours()) {
            color = this->DrawnColors()[0];
        } else if (this->m_colorCount) {
            color = this->m_colors[0];
        }

        this->m_string = TextBlockCreate(this->m_fontHandle, text, color, position, this->GetFontHeight(true) * this->m_layoutScale, width, height, styleFlags, 0.0f, this->m_spacing * this->m_layoutScale, this->m_layoutScale);

        STORM_ASSERT(m_string);

        if (this->m_styleFlags & TEXTBLOCK_STYLE_FLAGS::TEXTBLOCK_SHADOW) {
            CImVector shadowColor = this->m_shadowColor;
            uint8_t alpha = this->FrameAlpha();
            C2Vector shadowOffset;
            shadowOffset.x = this->m_shadowOffset.x * this->m_layoutScale;
            shadowOffset.y = this->m_shadowOffset.y * this->m_layoutScale;
            shadowColor.a = this->m_shadowColor.a * alpha / 255;
            TextBlockAddShadow(this->m_string, shadowColor, shadowOffset);
        }

        if (this->m_alphaGradientStart >= 0) {
            TextBlockSetGradient(this->m_string, this->m_alphaGradientStart, this->m_alphaGradientLength);
        }

        this->RefreshEmbeddedTextures();

        if (this->HasFade()) {
            this->ColourIcons();
        }

        if (this->m_animating) {
            this->m_animPosition = position;
        }

        this->PlaceString(position);
    }

    this->OnRegionChanged();
}

void CSimpleFontString::OnFrameSizeChanged(const CRect& rect) {
    this->CLayoutFrame::OnFrameSizeChanged(rect);

    if (this->m_string && fabsf((rect.maxX - rect.minX) - (this->m_rect.maxX - this->m_rect.minX)) < 0.00001f && fabsf((rect.maxY - rect.minY) - (this->m_rect.maxY - this->m_rect.minY)) < 0.00001f) {
        C3Vector position;
        position.x = this->m_justificationOffset.x * this->m_layoutScale + this->m_rect.minX;
        position.y = this->m_justificationOffset.y * this->m_layoutScale + this->m_rect.minY;
        position.z = this->m_layoutDepth;
        this->PlaceString(position);

        if (IsRectOffscreen(this->m_rect) != IsRectOffscreen(rect)) {
            this->OnRegionChanged();
        }
    } else {
        this->UpdateString();
    }

    if (this->m_animating) {
        C3Vector previous = this->m_animPosition;
        this->m_animPosition.x = this->m_justificationOffset.x * this->m_layoutScale + this->m_rect.minX;
        this->m_animPosition.y = this->m_justificationOffset.y * this->m_layoutScale + this->m_rect.minY;
        this->m_animPosition.z = this->m_layoutDepth;

        if (this->m_string) {
            C3Vector delta = this->m_animPosition - previous;
            this->PlaceString(this->m_placedPosition + delta);
        }
    }

    if (this->m_parent) {
        this->m_parent->NotifyScrollParent();
    }
}

void CSimpleFontString::SetStyleFlags(uint32_t styleFlags) {
    uint32_t flags = (styleFlags & this->m_settableStyleFlags) | (this->m_styleFlags & ~this->m_settableStyleFlags);

    if (flags != this->m_styleFlags) {
        this->m_styleFlags = flags;

        if (this->m_string) {
            this->UpdateString();
        }
    }
}

void CSimpleFontString::SetSpacing(float spacing) {
    if (spacing < 0.0f) {
        spacing = 0.0f;
    }

    if (fabsf(spacing - this->m_spacing) >= 0.00000023841858f) {
        this->m_spacing = spacing;
        this->m_cachedHeight = 0.0f;

        if (this->m_string) {
            this->UpdateString();
        }
    }
}

void CSimpleFontString::SetShadowColor(const CImVector& color) {
    if (*reinterpret_cast<const uint32_t*>(&color) != *reinterpret_cast<uint32_t*>(&this->m_shadowColor)) {
        this->m_shadowColor = color;

        if (this->m_string) {
            this->UpdateString();
        }
    }
}

void CSimpleFontString::SetJustifyH(uint8_t justify) {
    this->m_settableStyleFlags &= ~TEXTBLOCK_STYLE_FLAGS::TEXTBLOCK_JUSTIFY_H_MASK;
    uint32_t styleFlags = (this->m_styleFlags & ~TEXTBLOCK_STYLE_FLAGS::TEXTBLOCK_JUSTIFY_H_MASK) | (justify & TEXTBLOCK_STYLE_FLAGS::TEXTBLOCK_JUSTIFY_H_MASK);

    if (styleFlags != this->m_styleFlags) {
        this->m_styleFlags = styleFlags;

        if (this->m_string) {
            this->UpdateString();
        }
    }
}

void CSimpleFontString::SetJustifyV(uint8_t justify) {
    this->m_settableStyleFlags &= ~TEXTBLOCK_STYLE_FLAGS::TEXTBLOCK_JUSTIFY_V_MASK;
    uint32_t styleFlags = (this->m_styleFlags & ~TEXTBLOCK_STYLE_FLAGS::TEXTBLOCK_JUSTIFY_V_MASK) | (justify & TEXTBLOCK_STYLE_FLAGS::TEXTBLOCK_JUSTIFY_V_MASK);

    if (styleFlags != this->m_styleFlags) {
        this->m_styleFlags = styleFlags;

        if (this->m_string) {
            this->UpdateString();
        }
    }
}

void CSimpleFontString::SetNonWordWrap(int32_t noWrap) {
    this->m_settableStyleFlags &= ~TEXTBLOCK_STYLE_FLAGS::TEXTBLOCK_NO_WORD_WRAP;
    uint32_t styleFlags = noWrap ? this->m_styleFlags | TEXTBLOCK_STYLE_FLAGS::TEXTBLOCK_NO_WORD_WRAP : this->m_styleFlags & ~TEXTBLOCK_STYLE_FLAGS::TEXTBLOCK_NO_WORD_WRAP;

    if (styleFlags != this->m_styleFlags) {
        this->m_styleFlags = styleFlags;

        if (this->m_string) {
            this->UpdateString();
        }
    }
}

void CSimpleFontString::SetNonSpaceWrap(int32_t wrap) {
    this->m_settableStyleFlags &= ~TEXTBLOCK_STYLE_FLAGS::TEXTBLOCK_NON_SPACE_WRAP;
    uint32_t styleFlags = wrap ? this->m_styleFlags | TEXTBLOCK_STYLE_FLAGS::TEXTBLOCK_NON_SPACE_WRAP : this->m_styleFlags & ~TEXTBLOCK_STYLE_FLAGS::TEXTBLOCK_NON_SPACE_WRAP;

    if (styleFlags != this->m_styleFlags) {
        this->m_styleFlags = styleFlags;

        if (this->m_string) {
            this->UpdateString();
        }
    }
}

void CSimpleFontString::SetIndented(int32_t indented) {
    this->m_settableStyleFlags &= ~TEXTBLOCK_STYLE_FLAGS::TEXTBLOCK_INDENTED;
    uint32_t styleFlags = indented ? this->m_styleFlags | TEXTBLOCK_STYLE_FLAGS::TEXTBLOCK_INDENTED : this->m_styleFlags & ~TEXTBLOCK_STYLE_FLAGS::TEXTBLOCK_INDENTED;

    if (styleFlags != this->m_styleFlags) {
        this->m_styleFlags = styleFlags;

        if (this->m_string) {
            this->UpdateString();
        }
    }
}

void CSimpleFontString::LoadXML(XMLNode* node, CStatus* status) {
    LoadListener::Life life(this);
    const char* inherits = node->GetAttributeByName("inherits");

    if (inherits && *inherits) {
        CSimpleFont* font = CSimpleFont::GetFont(inherits, 0);

        if (font) {
            if (this->m_maxLines & MAX_LINES_LOAD_XML_FONT) {
                this->SetFontObject(font);
            }
        } else {
            const char* taint;
            bool locked;
            XMLNode* inheritNode = FrameXML_AcquireHashNode(inherits, taint, locked);

            if (!inheritNode) {
                status->Add(STATUS_WARNING, "Couldn't find inherited node: %s", inherits);
            } else if (locked) {
                status->Add(STATUS_WARNING, "Recursively inherited node: %s", inherits);
            } else {
                LoadListener::Level(this, inheritNode, status);
                FrameXML_ReleaseHashNode(inherits);

                if (life.Gone()) {
                    return;
                }
            }
        }
    }

    this->CScriptRegion::LoadXML(node, status);

    if (life.Gone() || !LoadListener::Base(this, node, status)) {
        return;
    }

    const char* hidden = node->GetAttributeByName("hidden");

    if (hidden && *hidden) {
        if (StringToBOOL(hidden)) {
            this->m_shown = 0;
            this->HideThis();
        } else {
            this->m_shown = 1;
            this->ShowThis();
        }
    }

    const char* textAttr = node->GetAttributeByName("text");

    if (textAttr && *textAttr) {
        const char* text = FrameScript_GetText(textAttr, -1, GENDER_NOT_APPLICABLE);

        if (!text || !*text) {
            text = textAttr;
        }

        this->SetText(text, 1);
    }

    const char* nonSpaceWrap = node->GetAttributeByName("nonspacewrap");

    if (nonSpaceWrap && *nonSpaceWrap) {
        this->SetNonSpaceWrap(StringToBOOL(nonSpaceWrap));
    }

    const char* wordWrap = node->GetAttributeByName("wordwrap");

    if (wordWrap && *wordWrap) {
        this->SetNonWordWrap(StringToBOOL(wordWrap) == 0);
    }

    const char* bytes = node->GetAttributeByName("bytes");

    if (bytes && *bytes) {
        this->SetTextLength(SStrToInt(bytes));
    }

    const char* maxLines = node->GetAttributeByName("maxLines");

    if (maxLines && *maxLines) {
        this->m_maxLines = (this->m_maxLines & ~MAX_LINES_MASK) | (SStrToUnsigned(maxLines) & MAX_LINES_MASK);
    }

    if (!(this->m_maxLines & MAX_LINES_LOAD_XML_FONT)) {
        return;
    }

    const char* fontName = node->GetAttributeByName("font");

    if (fontName && *fontName) {
        CSimpleFont* font = CSimpleFont::GetFont(fontName, 0);

        if (font) {
            this->SetFontObject(font);
        } else {
            float fontHeight = 0.0f;
            XMLNode* heightNode = node->GetChildByName("FontHeight");

            if (heightNode) {
                LoadXML_Value(heightNode, fontHeight, status);
            }

            if (fontHeight <= 0.00000011920929f) {
                status->Add(STATUS_WARNING, "FontString %s: invalid font height %f in %s element", this->GetDisplayName(), fontHeight, node->m_name.m_str);
                return;
            }

            uint32_t fontFlags = 0;
            const char* outline = node->GetAttributeByName("outline");

            if (outline && *outline) {
                if (!SStrCmpI(outline, "NORMAL", STORM_MAX_STR)) {
                    fontFlags = TEXTBLOCK_FONT_OUTLINE;
                } else if (!SStrCmpI(outline, "THICK", STORM_MAX_STR)) {
                    fontFlags = TEXTBLOCK_FONT_OUTLINE | TEXTBLOCK_FONT_THICKOUTLINE;
                }
            }

            const char* monochrome = node->GetAttributeByName("monochrome");

            if (monochrome && *monochrome && StringToBOOL(monochrome)) {
                fontFlags |= TEXTBLOCK_FONT_MONOCHROME;
            }

            if (this->SetFont(fontName, fontHeight, fontFlags, false)) {
                this->m_fontableFlags &= ~FONT_ATTRIBUTE_UPDATE_FLAGS::FLAG_FONT_UPDATE;
            } else {
                status->Add(STATUS_WARNING, "FontString %s: Unable to load font file %s", this->GetDisplayName(), fontName);
            }
        }
    }

    const char* spacing = node->GetAttributeByName("spacing");

    if (spacing && *spacing) {
        float value = SStrToFloat(spacing);
        this->SetSpacing(NDCToDDCWidth(value / (CoordinateGetAspectCompensation() * 1024.0f)));
        this->m_fontableFlags &= ~FONT_ATTRIBUTE_UPDATE_FLAGS::FLAG_SPACING_UPDATE;
    }

    uint32_t justify;
    const char* justifyV = node->GetAttributeByName("justifyV");

    if (justifyV && *justifyV && StringToJustify(justifyV, justify)) {
        this->SetJustifyV(justify);
        this->m_fontableFlags &= ~FONT_ATTRIBUTE_UPDATE_FLAGS::FLAG_STYLE_UPDATE;
    }

    const char* justifyH = node->GetAttributeByName("justifyH");

    if (justifyH && *justifyH && StringToJustify(justifyH, justify)) {
        this->SetJustifyH(justify);
        this->m_fontableFlags &= ~FONT_ATTRIBUTE_UPDATE_FLAGS::FLAG_STYLE_UPDATE;
    }

    const char* indented = node->GetAttributeByName("indented");

    if (indented && *indented) {
        this->SetIndented(StringToBOOL(indented));
    }

    const char* alphaAttr = node->GetAttributeByName("alpha");

    if (alphaAttr && *alphaAttr) {
        float alpha = SStrToFloat(alphaAttr);

        if (alpha < 0.0f) {
            alpha = 0.0f;
        } else if (alpha >= 1.0f) {
            alpha = 1.0f;
        }

        this->SetVertexAlpha(static_cast<uint8_t>(alpha * 255.0f));
    }

    for (XMLNode* child = node->m_child; child; child = child->m_next) {
        if (!SStrCmpI(child->m_name.m_str, "Color", STORM_MAX_STR)) {
            CImVector color;
            LoadXML_Color(child, color, status);
            this->SetVertexColor(color);
            this->m_fontableFlags &= ~FONT_ATTRIBUTE_UPDATE_FLAGS::FLAG_COLOR_UPDATE;
        } else if (!SStrCmpI(child->m_name.m_str, "Shadow", STORM_MAX_STR)) {
            float offsetX = 0.001f;
            float offsetY = -0.001f;
            CImVector color;
            color.a = 0xFF;

            XMLNode* colorNode = child->GetChildByName("Color");

            if (colorNode) {
                LoadXML_Color(colorNode, color, status);
            }

            XMLNode* offsetNode = child->GetChildByName("Offset");

            if (offsetNode) {
                LoadXML_Dimensions(offsetNode, offsetX, offsetY, status);
            }

            C2Vector offset;
            offset.x = offsetX;
            offset.y = offsetY;
            this->AddShadow(color, offset);
            this->m_fontableFlags &= ~FONT_ATTRIBUTE_UPDATE_FLAGS::FLAG_SHADOW_UPDATE;
        }
    }
}

void CSimpleFontString::FontObjectUpdated(CSimpleFontStringAttributes& attributes) {
    attributes.Update(this, this->m_fontableFlags);
}

int32_t CSimpleTexture::GetObjectType() {
    if (!CSimpleTexture::s_objectType) {
        CSimpleTexture::s_objectType = ++FrameScript_Object::s_objectTypes;
    }

    return CSimpleTexture::s_objectType;
}

void CSimpleTexture::operator delete(void* ptr) {
    if (ptr) {
        CSimpleTexture::s_allocator.PutData(ptr, nullptr, 0);
    }
}

int32_t CSimpleTexture::SetTexture(HTEXTURE texture) {
    if (!this->m_texture || !texture || HandleCompare(reinterpret_cast<HOBJECT>(this->m_texture), reinterpret_cast<HOBJECT>(texture))) {
        HTEXTURE newTexture = nullptr;

        if (texture) {
            newTexture = reinterpret_cast<HTEXTURE>(HandleDuplicate(reinterpret_cast<HOBJECT>(texture)));
        }

        if (this->m_texture) {
            HandleClose(reinterpret_cast<HOBJECT>(this->m_texture));
        }

        this->m_texture = newTexture;
        this->DropKeptCell();
        this->OnRegionChanged();
    }

    this->m_askedName.reset();

    return 1;
}

int32_t CSimpleTexture::SetTexture(const CImVector& color) {
    HTEXTURE texture = TextureCreateSolid(color);
    this->m_askedName.reset();

    if (this->m_texture) {
        HandleClose(reinterpret_cast<HOBJECT>(this->m_texture));
    }

    this->m_texture = texture;
    this->DropKeptCell();
    this->OnRegionChanged();

    return 1;
}

int32_t CSimpleTexture::GetTexture(char* buffer, uint32_t bufferLen) {
    if (!this->m_texture) {
        return 0;
    }

    const char* filename = this->m_askedName ? this->m_askedName->c_str() : TextureGetFilename(this->m_texture);

    if (!filename || !*filename) {
        return 0;
    }

    SStrCopy(buffer, filename, bufferLen);
    return 1;
}

void CSimpleTexture::KeepAskedName(const char* fileName) {
    this->m_askedName.reset();

    const FileKey file(fileName);

    if (!this->m_texture || file.IsEmpty()) {
        return;
    }

    std::string name = FileText(file).Get();

    if (!file.IsNumber()) {
        // As the textures are called: without the extension.
        name.resize(OsPathFindExtensionWithDot(name.c_str()) - name.c_str());
    }

    if (SStrCmpI(name.c_str(), TextureGetFilename(this->m_texture), STORM_MAX_STR)) {
        this->m_askedName = std::make_unique<std::string>(std::move(name));
    }
}

void CSimpleTexture::SetBlendMode(EGxBlend mode) {
    if (mode != this->m_alphaMode) {
        this->m_alphaMode = mode;
        this->OnRegionChanged();
    }
}

void CSimpleTexture::SetTexCoord(const C2Vector* texCoord) {
    const std::span<const C2Vector, 4> corners(texCoord, 4);

    if (std::ranges::equal(corners, this->m_texCoords, [](const C2Vector& one, const C2Vector& other) { return one.x == other.x && one.y == other.y; })) {
        return;
    }

    std::ranges::copy(corners, this->m_texCoords);
    this->DropKeptCell();
}

void CSimpleTexture::GetTexCoord(C2Vector* texCoords) {
    texCoords[0] = this->m_texCoords[0];
    texCoords[1] = this->m_texCoords[1];
    texCoords[2] = this->m_texCoords[2];
    texCoords[3] = this->m_texCoords[3];
}

void CSimpleTexture::SetShader(CGxShader* shader) {
    if (shader != this->m_shader) {
        this->m_shader = shader;
        this->OnRegionChanged();
    }
}

CGxTex* CSimpleTexture::GetGxTex() {
    return this->m_texture ? TextureGetGxTex(this->m_texture, 1, nullptr) : nullptr;
}

void CSimpleTexture::AddAnimTranslation(const C2Vector& translation) {
    ApplyTranslationAnim(this->m_positions, translation);
    this->OnRegionChanged();
}

void CSimpleTexture::AddAnimRotation(FRAMEPOINT origin, const C2Vector& offset, float radians) {
    ApplyRotationAnim(this->m_positions, origin, offset, radians);
    this->OnRegionChanged();
}

void CSimpleTexture::AddAnimScale(FRAMEPOINT origin, const C2Vector& offset, const C2Vector& scale) {
    ApplyScaleAnim(this->m_positions, origin, offset, scale);
    this->OnRegionChanged();
}

float CSimpleTexture::GetWidth() {
    float width = this->CLayoutFrame::GetWidth();

    if (width == 0.0f && this->m_texture) {
        uint32_t textureWidth;

        if (TextureGetDimensions(this->m_texture, &textureWidth, nullptr, 0)) {
            return NDCToDDCWidth(static_cast<float>(textureWidth) / (CoordinateGetAspectCompensation() * 1024.0f));
        }
    }

    return width;
}

float CSimpleTexture::GetHeight() {
    float height = this->CLayoutFrame::GetHeight();

    if (height == 0.0f && this->m_texture) {
        uint32_t textureHeight;

        if (TextureGetDimensions(this->m_texture, nullptr, &textureHeight, 0)) {
            return NDCToDDCWidth(static_cast<float>(textureHeight) / (CoordinateGetAspectCompensation() * 1024.0f));
        }
    }

    return height;
}

BOOL CSimpleTexture::IsObjectLoaded() {
    if (this->m_texture && !TextureIsLoaded(this->m_texture)) {
        return 0;
    }

    return 1;
}

bool CSimpleTexture::IsA(int32_t type) {
    return type == CSimpleTexture::s_objectType || type == CScriptRegion::s_objectType || type == CScriptObject::s_objectType;
}

bool CSimpleTexture::IsA(const char* typeName) {
    return !SStrCmpI(typeName, CSimpleTexture::s_objectTypeName, STORM_MAX_STR) || !SStrCmpI(typeName, CScriptRegion::s_objectTypeName, STORM_MAX_STR) || !SStrCmpI(typeName, CScriptObject::s_objectTypeName, STORM_MAX_STR);
}

const char* CSimpleTexture::GetObjectTypeName() {
    return CSimpleTexture::s_objectTypeName;
}

int32_t CSimpleTexture::GetScriptMetaTable() {
    return CSimpleTexture::s_metatable;
}

CSimpleTexture::~CSimpleTexture() {
    this->LeaveMasks();

    if (this->m_texture) {
        HandleClose(reinterpret_cast<HOBJECT>(this->m_texture));
    }

    CSimpleTexture::s_count--;
}

void CSimpleTexture::Init() {
    for (uint32_t i = 0; i < 2; i++) {
        if (CSimpleTexture::s_imageModePixelShaderNames[i]) {
            g_theGxDevicePtr->ShaderCreate(&CSimpleTexture::s_imageModePixelShaders[i], GxSh_Pixel, "Shaders\\Pixel", CSimpleTexture::s_imageModePixelShaderNames[i], 1);
        }
    }
}

void CSimpleTexture::Destroy() {
    for (int32_t i = 0; i < 2; i++) {
        if (CSimpleTexture::s_imageModePixelShaders[i]) {
            g_theGxDevicePtr->ShaderDestroy(CSimpleTexture::s_imageModePixelShaders[i]);
        }
    }
}

void CSimpleTexture::PostLoadXML(XMLNode* node, CStatus* status) {
    CSimpleFrame* parent = this->m_parent;

    if (!parent) {
        return;
    }

    for (uint32_t i = 0; i < FRAMEPOINT_NUMPOINTS; i++) {
        if (this->m_points[i] && !(this->m_points[i]->GetFlags() & CFramePoint::POINT_FLAGS::FLAG_UNUSED)) {
            return;
        }
    }

    this->SetAllPoints(parent, 1);
}

void CSimpleTexture::SetRotation(float radians, float centerX, float centerY) {
    float angle = radians - 0.78539819f;
    float s = sin(angle);
    float c = cos(angle);

    this->m_texCoords[0].x = s + centerX;
    this->m_texCoords[0].y = centerY - c;
    this->m_texCoords[1].x = centerX - c;
    this->m_texCoords[1].y = centerY - s;
    this->m_texCoords[2].x = c + centerX;
    this->m_texCoords[2].y = s + centerY;
    this->m_texCoords[3].x = centerX - s;
    this->m_texCoords[3].y = centerY + c;
}

// The batch reads the shape at each draw: it is only built again when a texture gets one or loses it.
TextureShape& CSimpleTexture::Shape() {
    if (!this->m_shape) {
        this->m_shape = std::make_unique<TextureShape>();
        this->OnRegionChanged();
    }

    return *this->m_shape;
}

void CSimpleTexture::DropStockShape() {
    if (this->m_shape && this->m_shape->IsStock()) {
        this->m_shape.reset();
        this->OnRegionChanged();
    }
}

bool CSimpleTexture::IsDrawnInColour() const {
    const AnimatedLook* look = this->GetAnimatedLook();

    if (!look || !look->HasColours()) {
        return this->m_colorCount != 0;
    }

    return std::ranges::any_of(this->DrawnColors(), [](const CImVector& color) { return color.a < 0xFE || color.r != 0xFF || color.g != 0xFF || color.b != 0xFF; });
}

void CSimpleTexture::OnAnimatedLook(bool isChanged) {
    const bool isActive = this->GetAnimatedLook() != nullptr;

    if (isActive) {
        this->Shape().SetAnimated(true);
    } else if (!this->m_shape) {
        return;
    }

    // The batch sorts by whether there are colours. All else is read at each draw.
    if (this->m_shape->SetInColour(this->IsDrawnInColour())) {
        this->OnRegionChanged();
    }

    if (!isActive) {
        this->m_shape->SetAnimated(false);
        this->DropStockShape();
    }
}

void CSimpleTexture::SetPicture(const TexturePicture* picture) {
    const std::optional<TexturePicture> before = this->m_shape ? this->m_shape->Picture() : std::nullopt;

    if (picture ? before != *picture : before.has_value()) {
        this->DropKeptCell();
    }

    if (picture) {
        this->Shape().SetPicture(*picture);
    } else if (this->m_shape) {
        this->m_shape->SetPicture(std::nullopt);
        this->DropStockShape();
    }
}

void CSimpleTexture::SetTurn(const TextureTurn& turn) {
    if (turn.turns != 0.0f) {
        this->Shape().SetTurn(turn);
    } else if (this->m_shape) {
        this->m_shape->SetTurn(turn);
        this->DropStockShape();
    }
}

void CSimpleTexture::SetCorners(const TextureCorners& corners) {
    if (!corners.IsAtRest()) {
        this->Shape().SetCorners(corners);
    } else if (this->m_shape) {
        this->m_shape->SetCorners(corners);
        this->DropStockShape();
    }
}

void CSimpleTexture::SetEffect(const TextureEffect& effect) {
    if (effect != TextureEffect{}) {
        this->Shape().SetEffect(effect);
    } else if (this->m_shape) {
        this->m_shape->SetEffect(effect);
        this->DropStockShape();
    }
}

void CSimpleTexture::SetMasks(std::span<const TextureMask> masks) {
    if (masks.empty() && (!this->m_shape || this->m_shape->m_masks.empty())) {
        return;
    }

    // The new ones first: one that stays in the list is a mask all along.
    for (const TextureMask& mask : masks) {
        TextureShape& shape = mask.texture->Shape();
        shape.m_masked.push_back(this);

        if (shape.m_masked.size() == 1) {
            mask.texture->OnRegionChanged();
        }
    }

    std::vector<TextureMask> old(masks.begin(), masks.end());
    this->Shape().m_masks.swap(old);

    for (const TextureMask& mask : old) {
        mask.texture->StopMasking(*this);
    }

    this->DropStockShape();
}

void CSimpleTexture::StopMasking(const CSimpleTexture& texture) {
    std::vector<CSimpleTexture*>& masked = this->m_shape->m_masked;
    masked.erase(std::ranges::find(masked, &texture));

    if (masked.empty()) {
        this->OnRegionChanged();
        this->DropStockShape();
    }
}

void CSimpleTexture::LeaveMasks() {
    this->SetMasks({});

    while (this->m_shape && !this->m_shape->m_masked.empty()) {
        CSimpleTexture* masked = this->m_shape->m_masked.back();
        std::vector<TextureMask> others = masked->m_shape->m_masks;
        std::erase_if(others, [this](const TextureMask& mask) { return mask.texture == this; });
        masked->SetMasks(others);
    }
}

void CSimpleTexture::SetTexCoord(const CRect& rect) {
    const std::array<C2Vector, 4> corners = { C2Vector(rect.minX, rect.minY), C2Vector(rect.minX, rect.maxY), C2Vector(rect.maxX, rect.minY), C2Vector(rect.maxX, rect.maxY) };
    this->SetTexCoord(corners.data());
}

void CSimpleTexture::SetPosition(const CRect& rect, C3Vector* position) {
    position[0].x = rect.minX;
    position[0].y = rect.maxY;
    position[0].z = this->m_layoutDepth;
    position[1].x = rect.minX;
    position[1].y = rect.minY;
    position[1].z = this->m_layoutDepth;
    position[2].x = rect.maxX;
    position[2].y = rect.maxY;
    position[2].z = this->m_layoutDepth;
    position[3].x = rect.maxX;
    position[3].y = rect.minY;
    position[3].z = this->m_layoutDepth;
}

CGxShader* CSimpleTexture::GetImageModePixelShader(TextureImageMode mode) {
    if (CSimpleTexture::s_imageModePixelShaders[mode] && CSimpleTexture::s_imageModePixelShaders[mode]->Valid()) {
        return CSimpleTexture::s_imageModePixelShaders[mode];
    }

    return nullptr;
}

void CSimpleTexture::OnFrameSizeChanged(const CRect& rect) {
    this->CLayoutFrame::OnFrameSizeChanged(rect);

    if (this->m_animating) {
        C3Vector positions[4];
        memcpy(positions, this->m_storedPositions, sizeof(positions));
        this->SetPosition(this->m_rect, this->m_storedPositions);

        this->m_positions[0].x += this->m_storedPositions[0].x - positions[0].x;
        this->m_positions[0].y += this->m_storedPositions[0].y - positions[0].y;
        this->m_positions[0].z += this->m_storedPositions[0].z - positions[0].z;
        this->m_positions[1].x += this->m_storedPositions[1].x - positions[1].x;
        this->m_positions[1].y += this->m_storedPositions[1].y - positions[1].y;
        this->m_positions[1].z += this->m_storedPositions[1].z - positions[1].z;
        this->m_positions[2].x += this->m_storedPositions[2].x - positions[2].x;
        this->m_positions[2].y += this->m_storedPositions[2].y - positions[2].y;
        this->m_positions[2].z += this->m_storedPositions[2].z - positions[2].z;
        this->m_positions[3].x += this->m_storedPositions[3].x - positions[3].x;
        this->m_positions[3].y += this->m_storedPositions[3].y - positions[3].y;
        this->m_positions[3].z += this->m_storedPositions[3].z - positions[3].z;
    } else {
        this->SetPosition(this->m_rect, this->m_positions);
    }

    if ((this->m_textureFlags & TEXTURE_FLAGS::FLAG_HORIZ_TILE) || (this->m_textureFlags & TEXTURE_FLAGS::FLAG_VERT_TILE)) {
        this->m_textureFlags |= TEXTURE_FLAGS::FLAG_TEXCOORDS_DIRTY;
        this->OnRegionChanged();
    }

    if (this->m_parent) {
        this->m_parent->NotifyScrollParent();
    }
}

void CSimpleTexture::PreOnAnimUpdate() {
    if (this->m_animating) {
        memcpy(this->m_positions, this->m_storedPositions, sizeof(this->m_positions));

        if (this->m_animAlpha) {
            this->SetVertexAlpha(this->m_animSavedAlpha);
        }
    }
}

CSimpleTexture::CSimpleTexture(CSimpleFrame* frame, uint32_t drawlayer, BOOL show) : CSimpleRegion(frame, drawlayer, show) {
    this->m_texture = nullptr;
    this->m_alphaMode = GxBlend_Alpha;
    this->m_shader = CSimpleTexture::s_imageModePixelShaders[ImageMode_Normal];
    this->m_textureFlags &= ~TEXTURE_FLAGS::FLAG_INITIALIZATION_MASK;
    this->m_shader = CSimpleTexture::GetImageModePixelShader(ImageMode_Normal);
    CSimpleTexture::s_count++;
    this->m_texCoords[0].x = 0.0f;
    this->m_texCoords[0].y = 0.0f;
    this->m_texCoords[1].x = 0.0f;
    this->m_texCoords[1].y = 1.0f;
    this->m_texCoords[2].x = 1.0f;
    this->m_texCoords[2].y = 0.0f;
    this->m_texCoords[3].x = 1.0f;
    this->m_texCoords[3].y = 1.0f;
}

int32_t CSimpleTexture::SetTexture(const char* fileName, int32_t wrapU, int32_t wrapV, EGxTexFilter filter, TextureImageMode mode) {
    if (this->m_texture && fileName && TextureIsSame(this->m_texture, fileName)) {
        this->KeepAskedName(fileName);
        return 1;
    }

    HTEXTURE texture = nullptr;

    if (fileName && *fileName) {
        CStatus status;
        texture = TextureCreate(fileName, CGxTexFlags(filter, wrapU, wrapV, 0, 0, 0, 1), &status, 0x17);

        if (status.m_highestSeverity >= STATUS_ERROR) {
            HandleClose(reinterpret_cast<HOBJECT>(texture));
            SysMsgAdd(&status);
            return 0;
        }

        this->m_shader = CSimpleTexture::GetImageModePixelShader(mode);
    }

    if (this->m_texture) {
        HandleClose(reinterpret_cast<HOBJECT>(this->m_texture));
    }

    this->m_texture = texture;
    this->KeepAskedName(fileName);
    this->DropKeptCell();
    this->OnRegionChanged();

    return 1;
}

void CSimpleEmbeddedTexture::InitEmbeddedTexture(CSimpleFontString* string, const GXUEMBEDDEDTEXTUREINFO* info) {
    if (string && info) {
        if (!this->m_texture) {
            return;
        }

        char path[256];
        SStrCopy(path, info->m_path, info->m_pathLength + 1);

        if (this->m_texture->SetTexture(path, 0, 0, CSimpleTexture::s_textureFilterMode, ImageMode_Normal)) {
            float top = 0.0f;
            float left = 0.0f;
            float baseLine = 0.0f;
            float right = 0.0f;
            NDCToDDC(info->m_left, info->m_baseLineHeight, &left, &baseLine);
            NDCToDDC(info->m_right, info->m_lineHeight, &right, &top);

            float offsetX = NDCToDDCWidth(info->m_offsetX) * string->TextScale();
            float offsetY = NDCToDDCHeight(info->m_offsetY) * string->TextScale();
            float width = NDCToDDCWidth(info->m_width);
            float height = NDCToDDCHeight(info->m_height);

            uint32_t styleFlags = string->m_styleFlags;
            float x = 0.0f;
            float y = 0.0f;
            uint32_t point = FRAMEPOINT_TOPLEFT;

            switch (styleFlags & TEXTBLOCK_STYLE_FLAGS::TEXTBLOCK_JUSTIFY_H_MASK) {
                case TEXTBLOCK_STYLE_FLAGS::TEXTBLOCK_JUSTIFY_LEFT:
                    x = left + offsetX;
                    break;

                case TEXTBLOCK_STYLE_FLAGS::TEXTBLOCK_JUSTIFY_CENTER:
                    point = FRAMEPOINT_TOP;
                    x = (right + left) * 0.5f + offsetX;
                    break;

                case TEXTBLOCK_STYLE_FLAGS::TEXTBLOCK_JUSTIFY_RIGHT:
                    point = FRAMEPOINT_TOPRIGHT;
                    x = right + offsetX;
                    break;
            }

            switch (styleFlags & TEXTBLOCK_STYLE_FLAGS::TEXTBLOCK_JUSTIFY_V_MASK) {
                case TEXTBLOCK_STYLE_FLAGS::TEXTBLOCK_JUSTIFY_TOP:
                    y = top + offsetY;
                    break;

                case TEXTBLOCK_STYLE_FLAGS::TEXTBLOCK_JUSTIFY_MIDDLE:
                    point += 3;
                    y = (string->GetStringHeight() * string->m_layoutScale + height) * 0.5f + baseLine + offsetY;
                    break;

                case TEXTBLOCK_STYLE_FLAGS::TEXTBLOCK_JUSTIFY_BOTTOM:
                    point += 6;
                    y = string->GetStringHeight() + baseLine + offsetY;
                    break;
            }

            this->m_texture->MarkFramePointsUnused();
            this->m_texture->SetPoint(static_cast<FRAMEPOINT>(point), string, static_cast<FRAMEPOINT>(point), x, y, 1);
            this->m_texture->SetWidth(width);
            this->m_texture->SetHeight(height);
            this->m_texture->SetVertexAlpha(string->IconAlpha());

            if (info->m_hasTexCoords) {
                this->m_texture->SetTexCoord(info->m_texCoords);
            } else {
                CRect texRect = { 0.0f, 0.0f, 1.0f, 1.0f };
                this->m_texture->SetTexCoord(texRect);
            }

            this->m_texture->m_shown = 1;
            this->m_texture->ShowThis();
            return;
        }
    }

    if (this->m_texture) {
        this->m_texture->m_shown = 0;
        this->m_texture->HideThis();
    }
}

void CSimpleTexture::LoadXML(XMLNode* node, CStatus* status) {
    LoadListener::Life life(this);
    const char* inherits = node->GetAttributeByName("inherits");

    if (inherits && *inherits) {
        const char* taint;
        bool locked;
        XMLNode* inheritNode = FrameXML_AcquireHashNode(inherits, taint, locked);

        if (!inheritNode) {
            status->Add(STATUS_WARNING, "Couldn't find inherited node: %s", inherits);
        } else if (locked) {
            status->Add(STATUS_WARNING, "Recursively inherited node: %s", inherits);
        } else {
            LoadListener::Level(this, inheritNode, status);
            FrameXML_ReleaseHashNode(inherits);

            if (life.Gone()) {
                return;
            }
        }
    }

    this->CScriptRegion::LoadXML(node, status);

    if (life.Gone() || !LoadListener::Base(this, node, status)) {
        return;
    }

    CImVector color;
    int32_t wrapU = 0;
    int32_t wrapV = 0;

    const char* hidden = node->GetAttributeByName("hidden");

    if (hidden && *hidden) {
        if (StringToBOOL(hidden)) {
            this->m_shown = 0;
            this->HideThis();
        } else {
            this->m_shown = 1;
            this->ShowThis();
        }
    }

    const char* horizTile = node->GetAttributeByName("horizTile");

    if (horizTile && *horizTile) {
        this->m_textureFlags ^= (((StringToBOOL(horizTile) != 0) << CSimpleTexture::FLAG_HORIZ_TILE_BIT_INDEX) ^ this->m_textureFlags) & TEXTURE_FLAGS::FLAG_HORIZ_TILE;
        wrapU = 1;
    }

    const char* vertTile = node->GetAttributeByName("vertTile");

    if (vertTile && *vertTile) {
        this->m_textureFlags ^= (((StringToBOOL(vertTile) != 0) << CSimpleTexture::FLAG_VERT_TILE_BIT_INDEX) ^ this->m_textureFlags) & TEXTURE_FLAGS::FLAG_VERT_TILE;
        wrapV = 1;
    }

    for (XMLNode* child = node->m_child; child; child = child->m_next) {
        if (!SStrCmpI(child->m_name.m_str, "TexCoords", STORM_MAX_STR)) {
            float ulx = 0.0f;
            float uly = 0.0f;
            float llx = 0.0f;
            float lly = 1.0f;
            float urx = 1.0f;
            float ury = 0.0f;
            float lrx = 1.0f;
            float lry = 1.0f;
            BOOL valid = 1;

            XMLNode* rectNode = child->GetChildByName("Rect");

            if (rectNode) {
                const char* value = rectNode->GetAttributeByName("ULx");

                if (value && *value) {
                    ulx = SStrToFloat(value);

                    if (ulx < -10000.0f || ulx > 10000.0f) {
                        const char* name = this->GetName();
                        status->Add(STATUS_ERROR, "Texture %s: Invalid rect value (out of range)", name ? name : "<unnamed>");
                        valid = 0;
                    }
                }

                value = rectNode->GetAttributeByName("ULy");

                if (value && *value) {
                    uly = SStrToFloat(value);

                    if (uly < -10000.0f || uly > 10000.0f) {
                        const char* name = this->GetName();
                        status->Add(STATUS_ERROR, "Texture %s: Invalid rect value (out of range)", name ? name : "<unnamed>");
                        valid = 0;
                    }
                }

                value = rectNode->GetAttributeByName("LLx");

                if (value && *value) {
                    llx = SStrToFloat(value);

                    if (llx < -10000.0f || llx > 10000.0f) {
                        const char* name = this->GetName();
                        status->Add(STATUS_ERROR, "Texture %s: Invalid rect value (out of range)", name ? name : "<unnamed>");
                        valid = 0;
                    }
                }

                value = rectNode->GetAttributeByName("LLy");

                if (value && *value) {
                    lly = SStrToFloat(value);

                    if (lly < -10000.0f || lly > 10000.0f) {
                        const char* name = this->GetName();
                        status->Add(STATUS_ERROR, "Texture %s: Invalid rect value (out of range)", name ? name : "<unnamed>");
                        valid = 0;
                    }
                }

                value = rectNode->GetAttributeByName("URx");

                if (value && *value) {
                    urx = SStrToFloat(value);

                    if (urx < -10000.0f || urx > 10000.0f) {
                        const char* name = this->GetName();
                        status->Add(STATUS_ERROR, "Texture %s: Invalid rect value (out of range)", name ? name : "<unnamed>");
                        valid = 0;
                    }
                }

                value = rectNode->GetAttributeByName("URy");

                if (value && *value) {
                    ury = SStrToFloat(value);

                    if (ury < -10000.0f || ury > 10000.0f) {
                        const char* name = this->GetName();
                        status->Add(STATUS_ERROR, "Texture %s: Invalid rect value (out of range)", name ? name : "<unnamed>");
                        valid = 0;
                    }
                }

                value = rectNode->GetAttributeByName("LRx");

                if (value && *value) {
                    lrx = SStrToFloat(value);

                    if (lrx < -10000.0f || lrx > 10000.0f) {
                        const char* name = this->GetName();
                        status->Add(STATUS_ERROR, "Texture %s: Invalid rect value (out of range)", name ? name : "<unnamed>");
                        valid = 0;
                    }
                }

                value = rectNode->GetAttributeByName("LRy");

                if (value && *value) {
                    lry = SStrToFloat(value);

                    if (lry < -10000.0f || lry > 10000.0f) {
                        const char* name = this->GetName();
                        status->Add(STATUS_ERROR, "Texture %s: Invalid rect value (out of range)", name ? name : "<unnamed>");
                        valid = 0;
                    }
                }
            }

            const char* left = child->GetAttributeByName("left");

            if (left && *left) {
                if (this->m_textureFlags & TEXTURE_FLAGS::FLAG_HORIZ_TILE) {
                    const char* name = this->GetName();
                    status->Add(STATUS_ERROR, "Texture %s: Invalid TexCoords value (horizTile is on)", name ? name : "<unnamed>");
                } else {
                    llx = SStrToFloat(left);
                    ulx = llx;

                    if (llx < -10000.0f || llx > 10000.0f) {
                        const char* name = this->GetName();
                        status->Add(STATUS_ERROR, "Texture %s: Invalid TexCoords value (out of range)", name ? name : "<unnamed>");
                        valid = 0;
                    }
                }
            }

            const char* right = child->GetAttributeByName("right");

            if (right && *right) {
                if (this->m_textureFlags & TEXTURE_FLAGS::FLAG_HORIZ_TILE) {
                    const char* name = this->GetName();
                    status->Add(STATUS_ERROR, "Texture %s: Invalid TexCoords value (horizTile is on)", name ? name : "<unnamed>");
                } else {
                    lrx = SStrToFloat(right);
                    urx = lrx;

                    if (lrx < -10000.0f || lrx > 10000.0f) {
                        const char* name = this->GetName();
                        status->Add(STATUS_ERROR, "Texture %s: Invalid TexCoords value (out of range)", name ? name : "<unnamed>");
                        valid = 0;
                    }
                }
            }

            const char* top = child->GetAttributeByName("top");

            if (top && *top) {
                if (this->m_textureFlags & TEXTURE_FLAGS::FLAG_VERT_TILE) {
                    const char* name = this->GetName();
                    status->Add(STATUS_ERROR, "Texture %s: Invalid TexCoords value (vertTile is on)", name ? name : "<unnamed>");
                } else {
                    ury = SStrToFloat(top);
                    uly = ury;

                    if (ury < -10000.0f || ury > 10000.0f) {
                        const char* name = this->GetName();
                        status->Add(STATUS_ERROR, "Texture %s: Invalid TexCoords value (out of range)", name ? name : "<unnamed>");
                        valid = 0;
                    }
                }
            }

            const char* bottom = child->GetAttributeByName("bottom");

            if (bottom && *bottom) {
                if (this->m_textureFlags & TEXTURE_FLAGS::FLAG_VERT_TILE) {
                    const char* name = this->GetName();
                    status->Add(STATUS_ERROR, "Texture %s: Invalid TexCoords value (vertTile is on)", name ? name : "<unnamed>");
                } else {
                    lly = SStrToFloat(bottom);
                    lry = lly;

                    if (lly < -10000.0f || lly > 10000.0f) {
                        const char* name = this->GetName();
                        status->Add(STATUS_ERROR, "Texture %s: Invalid TexCoords value (out of range)", name ? name : "<unnamed>");
                        continue;
                    }
                }
            }

            if (valid) {
                this->m_texCoords[0].x = ulx;
                this->m_texCoords[0].y = uly;
                this->m_texCoords[1].x = llx;
                this->m_texCoords[1].y = lly;
                this->m_texCoords[2].x = urx;
                this->m_texCoords[2].y = ury;
                this->m_texCoords[3].x = lrx;
                this->m_texCoords[3].y = lry;

                if (ulx < 0.0f || ulx > 1.0f || llx < 0.0f || llx > 1.0f || urx < 0.0f || urx > 1.0f || lrx < 0.0f || lrx > 1.0f) {
                    wrapU = 1;
                }

                if (uly < 0.0f || uly > 1.0f || lly < 0.0f || lly > 1.0f || ury < 0.0f || ury > 1.0f || lry < 0.0f || lry > 1.0f) {
                    wrapV = 1;
                }
            }
        } else if (!SStrCmpI(child->m_name.m_str, "Color", STORM_MAX_STR)) {
            LoadXML_Color(child, color, status);
            this->SetTexture(color);
        } else if (!SStrCmpI(child->m_name.m_str, "Gradient", STORM_MAX_STR)) {
            ORIENTATION orientation;
            CImVector minColor;
            CImVector maxColor;
            LoadXML_Gradient(child, orientation, minColor, maxColor, status);
            this->SetVertexGradient(orientation, minColor, maxColor);
        }
    }

    const char* file = node->GetAttributeByName("file");

    if (file && *file) {
        if (this->SetTexture(file, wrapU, wrapV, CSimpleTexture::s_textureFilterMode, ImageMode_Normal)) {
            if (*reinterpret_cast<uint32_t*>(&color)) {
                this->SetVertexColor(color);
            }
        } else {
            const char* name = this->GetName();
            status->Add(STATUS_WARNING, "Texture %s: Unable to load texture file %s", name ? name : "<unnamed>", file);

            CImVector missingColor;
            missingColor.b = 0x00;
            missingColor.g = 0xFF;
            missingColor.r = 0x00;
            missingColor.a = 0xFF;
            this->SetTexture(missingColor);
        }
    }

    const char* alphaMode = node->GetAttributeByName("alphaMode");
    EGxBlend blend;

    if (alphaMode && *alphaMode && StringToBlendMode(alphaMode, blend)) {
        this->SetBlendMode(blend);
    }

    const char* alpha = node->GetAttributeByName("alpha");

    if (alpha && *alpha) {
        float value = SStrToFloat(alpha);
        value = value < 0.0f ? 0.0f : (value >= 1.0f ? 1.0f : value);

        CImVector vertexColor;
        this->GetVertexColor(vertexColor);
        vertexColor.a = static_cast<uint8_t>(value * 255.0f);
        this->SetVertexColor(vertexColor);
    }

    const char* nonBlocking = node->GetAttributeByName("nonBlocking");

    if (nonBlocking && *nonBlocking) {
        this->m_textureFlags ^= ((StringToBOOL(nonBlocking) != 0) ^ this->m_textureFlags) & TEXTURE_FLAGS::FLAG_NONBLOCKING;
    }
}

static uint16_t s_quadIndices[6] = { 0, 1, 2, 2, 1, 3 };

static int32_t SortByTexture(const void* elem1, const void* elem2) {
    const CSimpleBatchedMesh* mesh1 = static_cast<const CSimpleBatchedMesh*>(elem1);
    const CSimpleBatchedMesh* mesh2 = static_cast<const CSimpleBatchedMesh*>(elem2);

    // The order of two addresses, not their difference cut to 32 bits, which can be zero or of the wrong sign.
    if (mesh1->m_texSort != mesh2->m_texSort) {
        return reinterpret_cast<uintptr_t>(mesh1->m_texSort) < reinterpret_cast<uintptr_t>(mesh2->m_texSort) ? -1 : 1;
    }

    int32_t alphaMode1 = (mesh1->m_color && mesh1->m_alphaMode < GxBlend_Alpha) ? GxBlend_Alpha : mesh1->m_alphaMode;
    int32_t alphaMode2 = (mesh2->m_color && mesh2->m_alphaMode < GxBlend_Alpha) ? GxBlend_Alpha : mesh2->m_alphaMode;

    if (alphaMode1 != alphaMode2) {
        return alphaMode1 - alphaMode2;
    }

    uintptr_t shader1 = reinterpret_cast<uintptr_t>(mesh1->m_shader);
    uintptr_t shader2 = reinterpret_cast<uintptr_t>(mesh2->m_shader);
    return shader1 == shader2 ? 0 : shader1 < shader2 ? -1 : 1;
}

void CRenderBatch::Finish() {
    if (this->m_special && this->m_special->HasSubLevels()) {
        const std::span meshes(this->m_texturelist.Ptr(), this->m_texturelist.Count());
        std::ranges::stable_sort(meshes, [](const CSimpleBatchedMesh& first, const CSimpleBatchedMesh& second) {
            return first.m_subLevel != second.m_subLevel ? first.m_subLevel < second.m_subLevel : SortByTexture(&first, &second) < 0;
        });
    } else if (this->m_texturelist.Count() > 1) {
        qsort(this->m_texturelist.Ptr(), this->m_texturelist.Count(), sizeof(CSimpleBatchedMesh), &SortByTexture);
    }
}

void CRenderBatch::Queue(HTEXTURE texture, EGxBlend alphaMode, int32_t posCount, const C3Vector* position, const C2Vector* texCoord, int32_t colorCount, const CImVector* color, int32_t idxCount, const uint16_t* indices, CGxShader* shader, int32_t subLevel) {
    STORM_ASSERT(texture);
    STORM_ASSERT(position);
    STORM_ASSERT(texCoord);
    STORM_ASSERT(indices);

    CGxTex* gxTex = TextureGetGxTex(texture, 1, nullptr);

    if (!gxTex) {
        return;
    }

    uint32_t index = this->m_texturelist.Count();
    this->m_texturelist.SetCount(index + 1);

    CSimpleBatchedMesh* mesh = &this->m_texturelist[index];
    mesh->m_texture = texture;
    mesh->m_texSort = gxTex;
    mesh->m_alphaMode = alphaMode;
    mesh->m_shader = shader;
    mesh->m_positionCount = posCount;
    mesh->m_position = position;
    mesh->m_texCoord = texCoord;
    mesh->m_color = color;
    mesh->m_colorCount = colorCount;
    mesh->m_indices = indices;
    mesh->m_indexCount = idxCount;
    mesh->m_onAtlas = TextureOnAtlas(texture);

    if (mesh->m_onAtlas) {
        TextureGetAtlasOffsetAndScale(mesh->m_texture, mesh->m_atlasOffset, mesh->m_atlasScale);
    }

    mesh->m_clip = this->m_clip;
    mesh->m_subLevel = subLevel;
    mesh->m_shaped = nullptr;

    if (subLevel) {
        this->Special().SetHasSubLevels();
    }

    this->m_count++;
}

CRenderBatch::CRenderBatch() {
    this->m_count = 0;
    this->m_stringbatch = nullptr;
    this->m_clip = 0;
    this->m_isPlaced = false;
}

SpecialBatch& CRenderBatch::Special() {
    if (!this->m_special) {
        this->m_special = std::make_unique<SpecialBatch>();
    }

    return *this->m_special;
}

void CRenderBatch::BeginFrame(CSimpleFrame* frame) {
    if (!CSimpleFrame::s_clippingFrames && !CSimpleFrame::s_placedFrames) {
        return;
    }

    CSimpleFrame* clipper = CSimpleFrame::s_clippingFrames ? frame->GetClipper() : nullptr;
    CSimpleFrame* placer = CSimpleFrame::s_placedFrames ? frame->GetPlacer() : nullptr;
    this->m_clip = clipper || placer ? this->Special().AddClip(clipper, placer) : 0;
    this->m_isPlaced = placer != nullptr;
}

void CRenderBatch::QueueCallback(void (*callback)(void*), void* param) {
    RENDERCALLBACKNODE* node = this->m_callbacks.NewNode(TSLIST_LINK_BEFORE, 0, 0);
    node->m_callback = callback;
    node->param = param;
    node->m_clip = this->m_clip;
    this->m_count++;
}

void CRenderBatch::Clear() {
    this->m_texturelist.SetCount(0);

    if (this->m_stringbatch) {
        GxuFontDestroyBatch(this->m_stringbatch);
        this->m_stringbatch = nullptr;
    }

    this->m_callbacks.Clear();
    this->m_count = 0;
    this->m_special.reset();
    this->m_clip = 0;
    this->m_isPlaced = false;
}

CRenderBatch::~CRenderBatch() {
    this->Clear();
}

void CRenderBatch::QueueFontString(CSimpleFontString* string) {
    CRect rect;

    if (!string->GetRect(&rect)) {
        return;
    }

    // An animation can bring one that lies beside the screen onto it.
    const AnimatedLook* look = string->GetAnimatedLook();

    if (IsRectOffscreen(rect) && !this->m_isPlaced && !(look && look->move.isUsed)) {
        return;
    }

    if (!string->m_string) {
        return;
    }

    CGxString* gxString = TextBlockGetStringPtr(string->m_string);

    if (!gxString) {
        return;
    }

    if (string->HasFade()) {
        this->Special().AddFaded(string);
    }

    const uint32_t clip = this->m_isPlaced && (string->m_look & CSimpleRegion::WHOLE_PIXELS) ? this->Special().OnWholePixels(this->m_clip) : this->m_clip;

    if (string->m_subLevel) {
        GxuFontAddToBatch(this->Special().TextsOf(string->m_subLevel), gxString, clip);
        this->m_count++;
        return;
    }

    if (!this->m_stringbatch) {
        this->m_stringbatch = GxuFontCreateBatch(false, false);
        STORM_ASSERT(m_stringbatch);
    }

    GxuFontAddToBatch(this->m_stringbatch, gxString, clip);
    this->m_count++;
}

void CRenderBatch::QueueTexture(CSimpleTexture* texture, int32_t subLevel) {
    CGxTex* texturedata = TextureGetGxTex(texture->m_texture, (texture->m_textureFlags & CSimpleTexture::TEXTURE_FLAGS::FLAG_NONBLOCKING) ? 0 : 2, nullptr);

    if (!texturedata) {
        texture->NotifyDelayedLoad();
        return;
    }

    if (texture->IsResizePending()) {
        texture->Resize(1);
    }

    uint32_t flags = texture->m_textureFlags;

    if (flags & CSimpleTexture::TEXTURE_FLAGS::FLAG_TEXCOORDS_DIRTY) {
        C2Vector texCoords[4];
        texture->GetTexCoord(texCoords);

        float left = texture->m_positions[0].x;
        float right = texture->m_positions[2].x;
        float bottom = texture->m_positions[1].y;
        float top = texture->m_positions[0].y;

        if (flags & CSimpleTexture::TEXTURE_FLAGS::FLAG_HORIZ_TILE) {
            uint32_t width = texturedata->m_width;
            float ndcWidth = DDCToNDCWidth(CoordinateGetAspectCompensation() * 1024.0f * (right - left));

            if (width && ndcWidth > 0.0f) {
                if (texCoords[0].x != 0.0f) {
                    texCoords[0].x = ndcWidth / width;
                }

                if (texCoords[1].x != 0.0f) {
                    texCoords[1].x = ndcWidth / width;
                }

                if (texCoords[2].x != 0.0f) {
                    texCoords[2].x = ndcWidth / width;
                }

                if (texCoords[3].x != 0.0f) {
                    texCoords[3].x = ndcWidth / width;
                }
            }
        }

        if (texture->m_textureFlags & CSimpleTexture::TEXTURE_FLAGS::FLAG_VERT_TILE) {
            uint32_t height = texturedata->m_height;
            float ndcHeight = DDCToNDCWidth(CoordinateGetAspectCompensation() * 1024.0f * (top - bottom));

            if (height && ndcHeight > 0.0f) {
                if (texCoords[0].y != 0.0f) {
                    texCoords[0].y = ndcHeight / height;
                }

                if (texCoords[1].y != 0.0f) {
                    texCoords[1].y = ndcHeight / height;
                }

                if (texCoords[2].y != 0.0f) {
                    texCoords[2].y = ndcHeight / height;
                }

                if (texCoords[3].y != 0.0f) {
                    texCoords[3].y = ndcHeight / height;
                }
            }
        }

        texture->m_textureFlags &= ~CSimpleTexture::TEXTURE_FLAGS::FLAG_TEXCOORDS_DIRTY;
        texture->SetTexCoord(texCoords);
    }

    // Its file is asked for and its place is known: that is all the textures it is a mask of need.
    if (texture->m_shape && !texture->m_shape->Masked().empty()) {
        return;
    }

    uint32_t colorCount = texture->m_colorCount;
    const CImVector* colors = colorCount ? texture->m_colors : nullptr;

    if (texture->GetAnimatedLook()) {
        // The shape lays those of now.
        colors = texture->IsDrawnInColour() ? texture->m_colors : nullptr;
    }

    if (texture->m_shape) {
        texture->m_shape->SetInColour(colors != nullptr);
    }

    const uint32_t queued = this->m_texturelist.Count();
    this->Queue(texture->m_texture, texture->m_alphaMode, 4, texture->m_positions, texture->m_texCoords, colorCount > 1 ? 4 : 0, colors, 6, s_quadIndices, texture->m_shader, subLevel);

    if ((texture->m_shape || (texture->m_look & CSimpleRegion::WHOLE_PIXELS)) && this->m_texturelist.Count() > queued) {
        this->m_texturelist[queued].m_shaped = texture;
        this->Special();
    }
}
