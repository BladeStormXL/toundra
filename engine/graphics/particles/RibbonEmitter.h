#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>
#include <windows.h>
#include "engine/graphics/device/gpu-resources/CGxVertexPCT.h"
#include "engine/storm/stpl.h"
#include "engine/math/C3Vector.h"
#include "engine/math/geometry/CAaBox.h"
#include "engine/math/geometry/CAaRect.h"
#include "engine/math/CImVector.h"
#include "engine/services/Types.h"

class C44Matrix;

struct CRibbonMat {
    uint32_t lit : 1;
    uint32_t m_fogged : 1;
    uint32_t m_depthTest : 1;
    uint32_t m_depthWrite : 1;
    uint32_t m_cull : 1;
    uint32_t blendMode;

    CRibbonMat();
};

class CRibbonEmitter {
    public:
    // Runtime word, separate from on-disk M2 flags. Bit 0x20 is cleared on update;
    // its distinct meaning is unproved. Keep raw storage and partial masks.
    enum RUNTIME_FLAGS : int32_t {
        POSITION_SET = 0x1,
        INITIALIZED = 0x2,
        DATA_ENABLED = 0x4,
        USER_ENABLED = 0x8,
        UPDATED = 0x10,
        UNKNOWN_0020 = 0x20,
        UPDATE_STATE_MASK = 0x30,
        CONSTRUCTOR_RESET_MASK = 0x12,
        INITIAL_ENABLED_MASK = 0xE,
    };

    /** What the tracks of the file say of a ribbon at a moment, from 0 to 1. The fading of its whole model is no part of it. */
    struct Tint {
        C3Vector colour = C3Vector(1.0f, 1.0f, 1.0f);
        float alpha = 1.0f;
    };

    /** A place of the trail. */
    struct Edge {
        C3Vector below;
        C3Vector above;
        /// In seconds.
        float age;
        /// That of its birth.
        Tint tint;
    };

    private:
    int32_t m_refCount;
    TSGrowableArray<float> m_edges; // Ring of edge ages in seconds; newly interpolated ages can be negative.
    uint32_t m_writePos; // Next emitted edge's slot.
    uint32_t m_readPos; // Oldest live edge's slot.
    float m_edgeFraction; // Fractional edge emission carried between updates.
    C3Vector m_prevPos;
    C3Vector m_localPos; // Translation subtracted from the render world matrix.
    TSGrowableArray<CGxVertexPCT0> m_gxVertices;
    TSGrowableArray<uint16_t> m_gxIndices;
    float m_ooLifeSpan; // "oo" = "one over": 1 / edge lifetime in seconds.
    float m_tmpDU; // U span of one texture-atlas column.
    float m_tmpDV; // V span of one texture-atlas row.
    float m_ooTmpDU; // Reciprocal of the column's U span (1 / m_tmpDU).
    float m_ooTmpDV; // Reciprocal of the row's V span (1 / m_tmpDV).
    CAaRect m_texSlotBox; // UV bounds of the selected atlas cell.
    C3Vector m_prevVertical; // Previous orientation B-axis, used for ribbon width offsets.
    C3Vector m_currVertical; // Current orientation B-axis, not necessarily world-up.
    C3Vector m_prevDir;
    C3Vector m_currDir;
    C3Vector m_prevDirScaled; // Previous orientation C-axis scaled by distance between emission positions.
    C3Vector m_currDirScaled; // Current orientation C-axis scaled by the same distance.
    C3Vector m_below0; // Previous position minus previous vertical * m_below.
    C3Vector m_below1; // Current position minus current vertical * m_below.
    C3Vector m_above0; // Previous position plus previous vertical * m_above.
    C3Vector m_above1; // Current position plus current vertical * m_above.
    CAaBox m_worldBounds;
    float m_edgesPerSec;
    float m_edgeLifeSpan;
    TSGrowableArray<CRibbonMat> m_materials;
    TSGrowableArray<HTEXTURE> m_textures;
    TSGrowableArray<uint32_t> m_replaces; // Texture replacement-type IDs, parallel to m_textures.
    CImVector m_diffuseClr; // Packed diffuse vertex color; "Clr" abbreviates color.
    CAaRect m_texBox; // UV bounds of the complete atlas, before row/column subdivision.
    uint32_t m_rows;
    uint32_t m_cols;
    uint32_t m_flags;
    C3Vector m_currPos;
    uint32_t m_texSlot;
    float m_above;
    float m_below;
    float m_gravity;
    bool m_isNewer = false;
    bool m_hasMovingTint = false;
    /// Of now, and of the update before.
    Tint m_tint;
    Tint m_tintBefore;
    /// Of each edge, parallel to m_edges. A newer ribbon alone has them: the others have theirs in m_gxVertices.
    std::vector<Tint> m_tints;

    void AdvanceEdge(uint32_t& edge, uint32_t amount) const; // (inferred)

    public:
    const CAaBox& GetWorldBounds() const { // (inferred)
        return this->m_worldBounds;
    }

    /// Where its newest edge is, in its frame of reference.
    const C3Vector& GetPos() const { return this->m_currPos; }
    /// Its trail, from the newest place to the oldest, in its frame of reference. In place of what `to` has.
    void GetEdges(std::vector<Edge>& to) const;
    /// The least alpha in the trail of a newer ribbon, without the fading of its model. 1 for one without a trail.
    float GetLeastAlpha() const;
    float GetLifeSpan() const { return this->m_edgeLifeSpan; }
    /// The part of the texture it shows: along the trail from minY to maxY, across it from minX to maxX.
    const CAaRect& GetTextureCell() const { return this->m_texSlotBox; }

    CRibbonEmitter();
    ~CRibbonEmitter();
    void ChangeFrameOfReference(const C44Matrix* matrix);
    void DecRef();
    uint32_t GetNumBatches() const;
    uint32_t GetNumPrimitives() const;
    void Initialize(float edgesPerSec, float edgeLifeSpanInSec, const CImVector& color, const TSGrowableArray<HTEXTURE>& textures, const TSGrowableArray<CRibbonMat>& materials, const TSGrowableArray<uint32_t>& replaces, const CAaRect& texCoords, uint32_t rows, uint32_t cols);
    BOOL IsDead() const;
    /// @param share  of its alpha that is seen in this frame. The trail keeps the alphas it was born with, and these do not have it.
    int32_t Render(const C44Matrix* frameOfReference, float share);
    int32_t ReplaceTexture(uint32_t type, HTEXTURE texture);
    /// The settings of the newer ribbons in the console and in the file of the settings.
    static void RegisterSettings();
    /// In how many steps a piece of the curve of a newer ribbon is drawn.
    static uint32_t CurveSteps();
    void SetAbove(float above);
    /// @param fade  of the whole model. The edges of a newer ribbon do not keep it: it is that of the moment they are drawn in
    void SetAlpha(float alpha, float fade);
    void SetBelow(float below);
    void SetColor(float r, float g, float b);
    void SetDataEnabled(BOOL enabled);
    void SetGravity(float gravity);
    /**
     * Before Initialize. The ribbon of a newer file lives as long as the file says, however short, leaves enough edges in that time for a
     * curve, keeps the edge its end lies before, and goes on ageing when it gets no new ones.
     *
     * @param hasMovingTint  its colour or its alpha changes: where the file asks for too few edges, there are enough for the keys of these
     */
    void SetNewer(bool newer, bool hasMovingTint) {
        this->m_isNewer = newer;
        this->m_hasMovingTint = newer && hasMovingTint;
    }
    void SetPos(const C44Matrix& transform, const C3Vector& position, const C44Matrix* frameOfReference);
    void SetTexSlot(uint32_t slot);
    void SetUserEnabled(uint32_t enabled);
    void Update(float elapsedSec, int32_t suppressNewEdges);

    protected:
    void CloseTextureHandles();
    void ConvertTexSlotToTexCoords();
    void InitInterpDeltas();
    void InterpEdge(float age, float t, uint32_t advance);
};
