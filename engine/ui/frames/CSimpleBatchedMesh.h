#pragma once

#include <cstddef>
#include <cstdint>
#include "engine/graphics/device/Types.h"
#include "engine/math/C2Vector.h"
#include "engine/services/Types.h"

class C3Vector;
class CGxShader;
class CGxTex;
class CImVector;
class CSimpleTexture;

struct CSimpleBatchedMesh {
    public:
    HTEXTURE m_texture;
    CGxTex* m_texSort;
    EGxBlend m_alphaMode;
    CGxShader* m_shader;
    uint32_t m_positionCount;
    const C3Vector* m_position;
    const C2Vector* m_texCoord;
    const CImVector* m_color;
    uint32_t m_colorCount;
    const uint16_t* m_indices;
    uint32_t m_indexCount;
    int32_t m_onAtlas;
    float m_atlasScale;
    C2Vector m_atlasOffset;
    uint32_t m_clip : 24; // The number of the clip in the special part of the batch, 0 for none.
    int32_t m_subLevel : 8;
    CSimpleTexture* m_shaped; // The texture whose own shape is laid at each draw, null for the corners above.
};
