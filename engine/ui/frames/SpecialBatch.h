#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>
#include "engine/graphics/fonts/GxuFontString.h"
#include "engine/math/C3Vector.h"
#include "engine/math/geometry/CRect.h"
#include "engine/ui/frames/DrawnPlace.h"
#include "engine/ui/frames/ShapeCut.h"

class CRenderBatch;
class CSimpleFontString;
class CSimpleFrame;
struct CGxStringBatch;
struct CSimpleBatchedMesh;

/**
 * What a batch holds beyond the shapes, texts and callbacks of the stock interface: the frames that cut them, those that
 * animations grow, turn or move, the textures with slices, a turn, masks or an effect, and the texts drawn between two shapes.
 * A batch without any of it has none of these, and is drawn as before.
 */
class SpecialBatch {
    public:
    SpecialBatch() = default;
    SpecialBatch(const SpecialBatch&) = delete;
    SpecialBatch& operator=(const SpecialBatch&) = delete;
    ~SpecialBatch();

    /**
     * The number, from 1, of what comes next: the frame whose rectangle cuts it, and the one that says where it is drawn. Not both
     * are null.
     */
    uint32_t AddClip(CSimpleFrame* frame, CSimpleFrame* placer);
    /** The number of the same clip for a text whose letters stay on whole pixels while its frame moves. */
    uint32_t OnWholePixels(uint32_t clip);
    void AddFaded(CSimpleFontString* string) { m_faded.push_back(string); }
    /** Draws the batch: each sub-level with its shapes, then its texts, and the callbacks at the end. */
    void Draw(CRenderBatch& batch);
    bool HasSubLevels() const { return m_hasSubLevels; }
    void SetHasSubLevels() { m_hasSubLevels = true; }
    /** The texts of a sub-level that is not 0. */
    CGxStringBatch* TextsOf(int32_t subLevel);

    private:
    struct Clip {
        CSimpleFrame* frame;
        CSimpleFrame* placer;
        bool isOnPixels = false;
        /** Of now, when there is a placer. */
        DrawnPlace place;
        bool isPlaced = false;
        /** Where the frame, and those that cut it, are drawn. */
        CRect rect = {};
        /** What else cuts: the rectangles that animations have turned, by their corners in a row. */
        std::vector<std::array<C2Vector, 4>> turned;
        std::vector<ShapeCut::Edges> turnedEdges;
        /** The upright rectangle around all that stays, in parts of the screen, as the scissor wants it. */
        CRect screenRect = {};
        bool isEmpty = true;
        /** The scissor already cuts to it: what is across an edge is drawn whole. */
        bool isScissored = false;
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
    /** The corners of the shape, where they are drawn, with its sides on whole pixels. */
    void SettleOnPixels(const CSimpleBatchedMesh& mesh) const;
    /** The rectangles of the frames that cut, where they are drawn. */
    static void MeasurePlaced(Clip& clip);
    /** The place its frame has now. */
    const DrawnPlace& PlaceOf(const CSimpleBatchedMesh& mesh) const;

    std::vector<Clip> m_clips;
    /** In the order they are drawn. */
    std::vector<Texts> m_texts;
    /** The same for the texts, in the order of the clips. */
    std::vector<GxuStringPlace> m_textPlaces;
    std::vector<CSimpleFontString*> m_faded;
    bool m_hasSubLevels = false;
};
