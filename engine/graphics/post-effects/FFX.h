#pragma once

#include <cstddef>
#include <cstdint>
#include "engine/graphics/device/gpu-resources/Types.h"
#include "engine/graphics/device/Types.h"
#include "engine/storm/stpl.h"
#include "engine/math/C2iVector.h"
#include "engine/math/C2Vector.h"
#include "engine/math/C3Vector.h"
#include "engine/math/C44Matrix.h"
#include "engine/math/CImVector.h"
#include "engine/services/Types.h"

struct CVar;
class CGxTex;
class CRect;

namespace FFX {
    enum SHADER_TEXCOORD : int32_t {
        NORMALIZED_COORDS = 0,
        RECTANGLE_COORDS = 1,
        TEXCOORD_COUNT = 2,
    };

    struct Tex {
        HTEXTURE texture;
        C2iVector texSize;
        C2iVector size;
        C2Vector texelSize;
        EGxTexFormat format;
    };

    struct VertexPCT2 {
        C3Vector p;
        CImVector c;
        C2Vector tc[2];
    };

    struct VertexPCT3 {
        C3Vector p;
        CImVector c;
        C2Vector tc[3];
    };

    struct VertexPCT4 {
        C3Vector p;
        CImVector c;
        C2Vector tc[4];
    };

    class Pass {
        public:
        Tex* m_inputs[8];
        Tex* m_output;
        EGxBlend m_blend;

        virtual ~Pass();
        virtual bool Valid() = 0;
        virtual void Execute() = 0;

        Pass(Tex** inputs, uint32_t count, Tex* output, EGxBlend blend);
    };

    class Effect {
        public:
        CVar* m_cvar;
        TSGrowableArray<Pass*> m_passes;
        bool m_defaultEnabled;

        virtual ~Effect();
        virtual bool Valid();
        virtual void Execute();
        virtual void End();
        virtual void SetParameters(int32_t count, const int32_t* params);

        Effect();
    };

    extern CGxBatch s_quadBatch;
    extern CGxBatch s_gridBatch;
    extern bool s_useRECT;
    extern CVar* s_cvarMultisample;
    extern CVar* s_cvarFFXRectangle;
    extern CVar* s_cvarFFX;
    /// How many times the pictures of the glow are halved.
    extern CVar* s_cvarGlowDownscale;
    /// Null before Init.
    extern CVar* s_cvarBlurRounds;
    extern uint16_t s_quadIndices[4];
    extern Effect* s_effect;
    extern Tex s_screen;
    extern Tex s_full;
    /// The small pictures of the glow, a quarter of the screen each way with ffxGlowDownscale 2.
    extern Tex s_quart[2];
    /// What the copies of the main picture were last made for.
    extern EGxTexFormat s_sceneFormat;
    extern int32_t s_glowDownscale;
    /// CGxDevice::PictureScale.
    extern float s_pictureScale;
    extern C3Vector s_gridPos[36];
    extern C2Vector s_gridTex[36];
    extern uint16_t s_gridIndices[150];
    extern C44Matrix s_oldProjMtx;
    extern C44Matrix s_oldViewMtx;

    void AllocTex();
    /**
     * Blurs a part of the colour target in use, in place: the pixels inside mix with one another alone, those outside keep their bytes, and the
     * opacity in the target stays as it is. The depth, the transforms, the viewport, the targets and the render states are given back as they
     * were; the vertex and index buffers are not, since each draw names its own. It needs no effect, and of the variables ffxBlurRounds alone, once
     * there is one.
     *
     * Nothing happens without the memory for its pictures, nor when the target is a side of a cube map, or the back buffer with a texture as
     * its depth.
     *
     * @param area    as GxXformSetViewport takes it: in parts of the colour target, 0 to 1, y from the bottom of the screen. In
     *                CSimpleModel::RenderModel this is `screen`, not `viewRect`. What lies past the sides of the target is left out
     * @param radius  the standard deviation of the bell the blur follows, in parts of the height of the target, so that it looks the same in
     *                every resolution: of a sharp edge, two thirds of the change lie within one radius to each side. 0 or less does nothing,
     *                more than 1 counts as 1
     */
    void BlurPicture(const CRect& area, float radius);
    /// @param wanted  the format when it can be drawn into, else and by default one of 8 bits a colour
    void CreateTex(Tex& tex, const C2iVector& size, bool bit8, bool renderTarget, EGxTexFormat wanted = GxTex_Unknown);
    bool CVarCallback(CVar* var, const char* oldValue, const char* value, void* arg);
    void Destroy();
    /// Closes the texture, if there is one, and forgets its size.
    void DestroyTex(Tex& tex);
    /// Gives back what BlurPicture made.
    void DestroyBlur();
    void Finish();
    C44Matrix* GetOldViewMtx();
    EGxTexTarget GetTexTarget();
    void Init();
    void SetEffect(Effect* effect);
    void SetupGeo_Grid(const C2iVector& dstSize, const C2iVector& srcSize, const C2iVector& srcTexSize, C3Vector* pos, C2Vector* tex, int32_t count);
    void SetupGeo_Quad(const C2iVector& dstSize, const C2iVector& srcSize, const C2iVector& srcTexSize, C3Vector* pos, C2Vector* tex);
    void SetupGx(Tex* target);
    void SetupIB();
    void SetupIB(int32_t cols, int32_t rows);
    void SetupIB(const uint16_t* indices, uint32_t count);
    void SetupReset();
    /// Has the four reads of FFXBox4 and FFXGauss4 all take their texels from one texture.
    void SetupTextures(CGxTex* texture);
    void SetupVB_PCT(uint32_t count, const C3Vector* pos, const C2Vector* tex, const float* shade);
    void SetupVB_PCT4(const C3Vector* pos, CImVector color, const C2Vector* tex, const C2Vector* offsets, const C2Vector& scale);
    void SetupVB_PCT4(const VertexPCT4* vertices, uint32_t count);
    void Start();
    /// Once a frame: gives back the pictures BlurPicture has not used for a while.
    void UpdateBlur();
}
