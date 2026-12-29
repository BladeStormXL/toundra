#pragma once

#include <cstdint>
#include <span>
#include "engine/graphics/device/modern-programs/Frame.h"

class C44Matrix;
class CGxTex;
struct CGxBuf;

/** How a thing is shown by its line. */
enum class OutlineWay : uint8_t {
    /// Around what is seen of it, hidden by what stands nearer.
    Around,
    /// No line: where something stands before it, its shape in one colour.
    HiddenShape,
};

/** The matrices of a model, in view space: every vertex names some of them. */
struct OutlineBones {
    const C44Matrix* matrices = nullptr;
    uint32_t count = 0;
};

/** The triangles of a batch, all solid or cut out. */
struct OutlinePart {
    /// Of GxVBF_PBNT2.
    CGxBuf* vertexBuffer = nullptr;
    /// Of 16 bits.
    CGxBuf* indices = nullptr;
    uint32_t firstIndex = 0;
    uint32_t indexCount = 0;
    /// In OutlineView::bones.
    uint32_t bones = 0;
    /// The vertices follow several bones by their weights. If not they follow the first one they name.
    bool blendsBones = false;
    /// Where its alpha is under a half there is nothing. Null for a whole surface.
    CGxTex* cutOut = nullptr;
};

/** What has a line of its own. */
struct OutlineThing {
    /// As it is shown, 0 to 1.
    ModernPrograms::Vector3 colour;
    /// 0 to 1: how much of the line is seen.
    float strength = 1.0f;
    OutlineWay way = OutlineWay::Around;
    /// In OutlineView::parts.
    uint32_t firstPart = 0;
    uint32_t partCount = 0;
};

/** The lines of a view. It is read during the call alone. */
struct OutlineView {
    /// To the clip space of the game.
    ModernPrograms::Matrix viewToClip;
    /// Where two things meet the nearer one keeps its line.
    bool sortsByDepth = true;
    /// The most important first: past MAX_OUTLINES, or what a frame has room for, a thing has no line at all. Where two are at the same place the
    /// earlier one is seen.
    std::span<const OutlineThing> things;
    std::span<const OutlinePart> parts;
    std::span<const OutlineBones> bones;
};

/// The programs count no further.
constexpr uint32_t MAX_OUTLINES = 63;

/**
 * Draws lines around things, over the finished picture of the world, by the programs of the player's files.
 *
 * It never waits: while something is missing nothing is drawn. It takes no memory before the first line, and gives its pictures back some
 * seconds after the last one. On the main thread, outside of jobs.
 */
class OutlineRenderer {
    public:
    /**
     * After WorldPictureEnd and before the interface, in the viewport the world had.
     *
     * @return false when nothing was drawn
     */
    virtual bool Draw(const OutlineView& view) = 0;
    /// For the tools: what its pictures take.
    virtual uint64_t Bytes() const = 0;

    protected:
    ~OutlineRenderer() = default;
};
