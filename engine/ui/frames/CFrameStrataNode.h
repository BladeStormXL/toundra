#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>
#include "engine/ui/frames/CRenderBatch.h"
#include "engine/ui/frames/CSimpleFrame.h"
#include "engine/storm/stpl.h"

class CFrameStrataNode {
    private:
    friend class CFrameStrata; // Access inferred from frame insertion and batch construction.
    friend class CSimpleTop; // Access inferred from batch invalidation.

    TSExplicitList<CSimpleFrame, offsetof(CSimpleFrame, m_strataLink)> m_pendingFrames;
    public:
    TSExplicitList<CSimpleFrame, offsetof(CSimpleFrame, m_strataLink)> frames;
    private:
    CSimpleFrame* pendingFrame;
    CRenderBatch batches [NUM_SIMPLEFRAME_DRAWLAYERS];
    int32_t batchDirty;
    std::vector<std::unique_ptr<CRenderBatch>> m_flatBatches; // In the order they are drawn, after those above.
    public:
    TSExplicitList<CRenderBatch, offsetof(CRenderBatch, m_renderLink)> renderList;

    CFrameStrataNode();
    ~CFrameStrataNode();
    int32_t BuildBatches();
    void OnLayerUpdate(float elapsedSec);
    int32_t RemoveFrame(CSimpleFrame* frame);

    private:
    void AddFlatFrame(CSimpleFrame& root);
    void BuildFlatBatches(bool isDirty);
};
