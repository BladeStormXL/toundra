#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <windows.h>
#include "engine/memory/CDataAllocator.h"
#include "engine/ui/regions/CSimpleRegion.h"
#include "engine/ui/frames/Types.h"
#include "engine/graphics/device/Types.h"
#include "engine/math/C2Vector.h"
#include "engine/math/C3Vector.h"
#include "engine/services/Types.h"

class CImVector;
class CRect;
class CRenderBatch;
class CSimpleFrame;
class CGxShader;
class CGxTex;
class CStatus;
class TextureShape;
class XMLNode;
struct TextureCorners;
struct TextureEffect;
struct TextureMask;
struct TexturePicture;
struct TextureTurn;

class CSimpleTexture : public CSimpleRegion {
    public:
    // Boolean tile values are inserted at these positions in m_textureFlags.
    enum FlagBitIndices : int32_t {
        FLAG_HORIZ_TILE_BIT_INDEX = 2,
        FLAG_VERT_TILE_BIT_INDEX = 3,
    };

    enum TEXTURE_FLAGS : uint32_t {
        FLAG_NONBLOCKING = 0x1,
        FLAG_TEXCOORDS_DIRTY = 0x2,
        FLAG_HORIZ_TILE = 0x4,
        FLAG_VERT_TILE = 0x8,
        FLAG_INITIALIZATION_MASK = 0xF,
    };

    static CDataAllocator s_allocator;
    static int32_t s_count;
    static CGxShader* s_imageModePixelShaders[2];
    static const char* s_imageModePixelShaderNames[2];
    static int32_t s_metatable;
    static int32_t s_objectType;
    static const char* s_objectTypeName;
    static EGxTexFilter s_textureFilterMode;

    static void* Allocate(std::size_t bytes) { // (inferred)
        STORM_ASSERT(bytes <= s_allocator.BytesPerData());
        return s_allocator.GetData(0, typeid(CSimpleTexture).name(), SLOG_OBJECT);
    }
    static void operator delete(void* ptr);
    static void CreateScriptMetaTable();
    static void Destroy();
    static void DestroyScriptMetaTable();
    static CGxShader* GetImageModePixelShader(TextureImageMode mode);
    static int32_t GetObjectType();
    static void Init();
    static void RegisterScriptMethods(lua_State* L);

    HTEXTURE m_texture;
    EGxBlend m_alphaMode;
    CGxShader* m_shader;
    C3Vector m_positions [4];
    C3Vector m_storedPositions [4];
    C2Vector m_texCoords [4];
    uint32_t m_textureFlags;
    std::unique_ptr<TextureShape> m_shape; // Null for all the stock interface can ask for.

    ~CSimpleTexture() override;
    int32_t GetScriptMetaTable() override;
    bool IsA(int32_t type) override;
    bool IsA(const char* typeName) override;
    const char* GetObjectTypeName() override;
    void PreOnAnimUpdate() override;
    void AddAnimTranslation(const C2Vector& translation) override;
    void AddAnimRotation(FRAMEPOINT origin, const C2Vector& offset, float radians) override;
    void AddAnimScale(FRAMEPOINT origin, const C2Vector& offset, const C2Vector& scale) override;
    void Draw(CRenderBatch* batch) override;
    void StoreAnimPosition() override;
    void ResetAnimPosition() override;
    void LoadXML(XMLNode* node, CStatus* status) override;
    float GetWidth() override;
    float GetHeight() override;
    BOOL IsObjectLoaded() override;
    void OnFrameSizeChanged(const CRect& rect) override;
    void OnAnimatedLook(bool isChanged) override;

    CSimpleTexture(CSimpleFrame* frame, uint32_t drawlayer, BOOL show);
    CGxTex* GetGxTex();
    void GetTexCoord(C2Vector* texCoords);
    int32_t GetTexture(char* buffer, uint32_t bufferLen);
    bool IsDrawnInColour() const; // By another than white.
    void PostLoadXML(XMLNode* node, CStatus* status);
    void SetBlendMode(EGxBlend mode);
    void SetCorners(const TextureCorners& corners); // The layout does not change.
    void SetEffect(const TextureEffect& effect);
    void SetMasks(std::span<const TextureMask> masks); // Each of them is no longer drawn itself. None of them is this texture.
    void SetPicture(const TexturePicture* picture); // In place of the coordinates; null gives them back.
    void SetPosition(const CRect& rect, C3Vector* position);
    void SetRotation(float radians, float centerX, float centerY);
    void SetShader(CGxShader* shader);
    void SetTexCoord(const C2Vector* texCoord);
    void SetTexCoord(const CRect& rect);
    int32_t SetTexture(HTEXTURE texture);
    int32_t SetTexture(const CImVector& color);
    int32_t SetTexture(const char* fileName, int32_t wrapU, int32_t wrapV, EGxTexFilter filter, TextureImageMode mode);
    void SetTurn(const TextureTurn& turn);

    private:
    /// What its file was asked by, when that is not what the texture is called: other regions share it and asked in another way.
    std::unique_ptr<std::string> m_askedName;

    void KeepAskedName(const char* fileName);
    TextureShape& Shape();
    void DropStockShape();
    void LeaveMasks(); // Its own list, and those it is in.
    void StopMasking(const CSimpleTexture& texture); // For one place in the list of that texture.
};
