#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include "engine/ui/frames/CSimpleBatchedMesh.h"
#include "engine/graphics/device/Types.h"
#include "engine/storm/stpl.h"
#include "engine/services/Types.h"

class C2Vector;
class C3Vector;
class CGxShader;
struct CGxStringBatch;
class CImVector;
class CSimpleFontString;
class CSimpleFrame;
class CSimpleTexture;
class SpecialBatch;

struct RENDERCALLBACKNODE : public TSLinkedNode<RENDERCALLBACKNODE> {
    void (*m_callback)(void* param);
    void* param;
    uint32_t m_clip; // The number of the clip in the special part of the batch, 0 for none.
};

class CRenderBatch {
    public:
    uint32_t m_count;
    TSGrowableArray<CSimpleBatchedMesh> m_texturelist;
    CGxStringBatch* m_stringbatch;
    TSList<RENDERCALLBACKNODE, TSGetLink<RENDERCALLBACKNODE> > m_callbacks;
    TSLink<CRenderBatch> m_renderLink;
    std::unique_ptr<SpecialBatch> m_special; // Null for all the stock interface can ask for.

    virtual ~CRenderBatch();

    CRenderBatch();
    void BeginFrame(CSimpleFrame* frame); // What is queued next belongs to this frame.
    void Clear();
    void Finish();
    void Queue(HTEXTURE texture, EGxBlend alphaMode, int32_t posCount, const C3Vector* position, const C2Vector* texCoord, int32_t colorCount, const CImVector* color, int32_t idxCount, const uint16_t* indices, CGxShader* shader, int32_t subLevel = 0);
    void QueueCallback(void (*callback)(void*), void* param);
    void QueueFontString(CSimpleFontString* string);
    void QueueTexture(CSimpleTexture* texture, int32_t subLevel);

    private:
    SpecialBatch& Special();

    uint32_t m_clip; // Of what is queued next.
    bool m_isPlaced; // The frame of it is drawn elsewhere than the layout has it.
};
