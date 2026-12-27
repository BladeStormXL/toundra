#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>
#include "engine/graphics/fonts/GxuFontString.h"
#include "engine/math/geometry/CRect.h"

class CRenderBatch;
class CSimpleFrame;
struct CGxStringBatch;
struct CSimpleBatchedMesh;

/**
 * What a batch holds beyond the shapes, texts and callbacks of the stock interface: the frames that cut them, the textures
 * with slices, a turn, masks or an effect, and the texts drawn between two shapes. A batch without any of it has none of
 * these, and is drawn as before.
 */
class SpecialBatch {
    public:
    SpecialBatch() = default;
    SpecialBatch(const SpecialBatch&) = delete;
    SpecialBatch& operator=(const SpecialBatch&) = delete;
    ~SpecialBatch();

    /** The number, from 1, of the frame whose rectangle cuts what comes next. */
    uint32_t AddClip(CSimpleFrame* frame);
    /** Draws the batch: each sub-level with its shapes, then its texts, and the callbacks at the end. */
    void Draw(CRenderBatch& batch);
    bool HasSubLevels() const { return m_hasSubLevels; }
    void SetHasSubLevels() { m_hasSubLevels = true; }
    /** The texts of a sub-level that is not 0. */
    CGxStringBatch* TextsOf(int32_t subLevel);

    private:
    struct Clip {
        CSimpleFrame* frame;
        CRect rect;
        /** The same in parts of the screen, as the texts and the scissor want it. */
        CRect screenRect;
        bool isEmpty;
        /** The scissor already cuts to it: what is across an edge is drawn whole. */
        bool isScissored;
    };

    struct Texts {
        int32_t subLevel;
        CGxStringBatch* batch;
    };

    /** Adds what the frame that cuts it leaves of a shape to the corners of a draw. */
    template <typename Corners>
    void AddLaid(const CSimpleBatchedMesh& mesh, Corners& corners) const;
    /** Adds a texture whose masks and effect the newer program draws. False when it is to be drawn the plain way. */
    bool AddLook(const CSimpleBatchedMesh& mesh) const;
    /** Lays a texture that has a shape of its own first. */
    void AddShape(const CSimpleBatchedMesh& mesh) const;
    /** The same, or later in the stock grey when the effect of the texture is nearer to it. */
    void AddStock(const CSimpleBatchedMesh& mesh) const;
    void DrawCallbacks(CRenderBatch& batch) const;
    /** Draws what was added since the last call: the plain shapes, then those of the newer program. They share file, blend and sub-level. */
    void DrawAdded(const CSimpleBatchedMesh& like) const;
    void DrawGreyed() const;
    void MeasureClips();

    std::vector<Clip> m_clips;
    /** In the order they are drawn. */
    std::vector<Texts> m_texts;
    /** The same for the texts, in the order of the clips. */
    std::vector<GxuStringPlace> m_textPlaces;
    bool m_hasSubLevels = false;
};
