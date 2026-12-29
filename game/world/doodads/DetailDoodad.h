#pragma once

#include <cstddef>
#include <cstdint>
#include <windows.h>
#include "engine/graphics/device/gpu-resources/CGxTex.h"
#include "engine/storm/stpl.h"
#include "engine/graphics/device/gpu-resources/CGxBuf.h"
#include "engine/graphics/device/Gx.h"
#include "engine/math/C3Vector.h"
#include "engine/math/C44Matrix.h"
#include "engine/math/c4vector.h"
#include "engine/math/CImVector.h"
#include "engine/services/Types.h"

struct CGxPool;
class CMapChunk;
class CGxShader;
class CDetailDoodadData;
class CDetailDoodadInst;

class CDetailDoodad {
    struct SShaderConstants;
    friend class CDetailDoodadInstBatch;

    static void CreateAlphaRampTexture(const void*& texels);
    static void DestroyModels();
    static void InitializeShaderConstants();
    static void UpdateAlphaRampTexture(EGxTexCommand command, uint32_t width, uint32_t h, uint32_t d, uint32_t mipLevel, void* userArg, uint32_t& texelStrideInBytes, const void*& texels);
    static void SetPixelShader(uint32_t shadow);

    static int32_t s_bUseShaders;
    static uint32_t* s_instHeap;
    static CGxShader* s_pixelShader[8];
    static SShaderConstants s_shaderConstants;
    static CGxShader* s_vertexShader[6];

    public:
    /// The farthest and the thickest grass the game draws itself: its buffers and its time are made for no more. Where the programs of the newer
    /// client draw the grass (GrassDraw), the player's settings go farther.
    static constexpr float MOST_DIST = 140.0f;
    static constexpr int32_t MOST_DENSITY = 64;

    static int32_t s_bPoolsDirty;
    /// What the settings give this view, as UpdatePools found it: how far there is grass, and how many plants the game sets on a chunk.
    static float s_dist;
    static int32_t s_density;
    static TSGrowableArray<CDetailDoodadData*> s_doodadList;
    static CGxPool* gxIdxPool;
    static CGxPool* gxVtxPool;
    static TSGrowableArray<CGxBuf*> gxBufFreeList;
    static uint32_t s_idxBufItems;
    static uint32_t s_vtxBufItems;

    static CDetailDoodadInst* AllocInst();
    static void Destroy();
    static void FreeInst(CDetailDoodadInst* inst);
    static void FreeGxBufMat();
    static void Initialize();
    static int32_t InitializeRenderState();
    /// Whether a model will never be there: no row names it, or its file is refused.
    static bool IsRefused(uint32_t id);
    /// Whether the file of a model could not be opened when LoadModel asked for it last. It asks again some time later.
    static bool IsAbsent(uint32_t id);
    static int32_t LoadModel(uint32_t id);
    static void SetupVertexShader(const C44Matrix& world, uint32_t index);
    static void UpdatePools();
    static CGxTex* alphaRampTexture;
};

struct CDetailDoodad::SShaderConstants {
    struct SPointLight {
        C3Vector m_position;
        float m_positionW;
        C3Vector m_color;
        float m_colorW;
        C3Vector m_attenuation;
        float m_attenuationW;
    };

    C44Matrix m_worldView;
    C44Matrix m_projection;
    C4Vector m_fog;
    C4Vector m_fade;
    C4Vector m_sunDir;
    C3Vector m_sunAmbient;
    float m_sunAmbientW;
    C3Vector m_sunDiffuse;
    float m_sunDiffuseW;
    C3Vector m_sunSpecular;
    float m_sunSpecularW;
    SPointLight m_pointLights [3];
};

class CDetailDoodadInstAdd {
    public:
    uint16_t unused_0000;
    uint16_t m_triIndex;
    uint32_t m_doodadId;
    C3Vector m_position;
    float m_rotation;
    float m_scale;
    C3Vector m_normal;
    CImVector m_color;

    CDetailDoodadInstAdd();
};

class CDetailDoodadInstBatch {
    public:
    HTEXTURE m_texture;
    uint32_t m_vertexCount;
    uint32_t m_indexCount;
    CGxBuf* m_vertexBuf;
    CGxBuf* m_indexBuf;
    TSGrowableArray<CDetailDoodadInstAdd> m_adds;
    /// The start of m_adds that the game draws when the newer programs do not: that of MOST_DENSITY plants, whatever the settings say.
    uint32_t m_drawnAdds = 0;
    uint32_t m_drawnVertices = 0;
    uint32_t m_drawnIndices = 0;

    CDetailDoodadInstBatch();
    ~CDetailDoodadInstBatch();
    void Draw();
    void FillIndices();
    void FillVertices();
    void Free();
    void FreeBuffers();
};

class CDetailDoodadInst {
    public:
    int32_t objectIndex;
    CDetailDoodadInstBatch batches[4];
    uint32_t age;
    CMapChunk* chunk;
    TSLink<CDetailDoodadInst> link;
    /// The plants of the chunk are not set in it: it only says that the chunk is in view.
    bool isBare = false;

    CDetailDoodadInst();
    ~CDetailDoodadInst();
    void AddDoodad(uint32_t id, const C3Vector& position, float rotation, float scale, const C3Vector& normal, uint16_t triIndex, const CImVector& color, bool isDrawn);
    void DrawBatches();
    BOOL HasBatches();
    void FreeBuffers();
    void Free();
    /// Gives back what is set in it, with its memory.
    void Strip();
};

inline CDetailDoodadInstAdd::CDetailDoodadInstAdd() = default;

inline void CDetailDoodadInstBatch::FreeBuffers() {
    if (!this->m_vertexBuf) {
        return;
    }

    if (this->m_vertexBuf->m_pool == CDetailDoodad::gxVtxPool) {
#if defined(TOUNDRA_ASSERTIONS)
        const CGxBuf* idxBuf = this->m_indexBuf;
        CGxPool* gxIdxPool = CDetailDoodad::gxIdxPool;
        STORM_ASSERT(GxBufPool(idxBuf) == gxIdxPool);
#endif
        *CDetailDoodad::gxBufFreeList.New() = this->m_vertexBuf;
        *CDetailDoodad::gxBufFreeList.New() = this->m_indexBuf;
    }

    this->m_indexBuf = nullptr;
    this->m_vertexBuf = nullptr;
}

inline void CDetailDoodadInstBatch::Free() {
    this->m_texture = nullptr;
    this->m_vertexCount = 0;
    this->m_indexCount = 0;
    this->m_adds.SetCount(0);
    this->m_adds.m_chunk = 64;
    this->m_drawnAdds = 0;
    this->m_drawnVertices = 0;
    this->m_drawnIndices = 0;
    this->FreeBuffers();
}

inline CDetailDoodadInstBatch::~CDetailDoodadInstBatch() {
    this->Free();
    STORM_ASSERT(m_vertexBuf == nullptr);
    STORM_ASSERT(m_indexBuf == nullptr);
}
