#pragma once

#include <cstddef>
#include <cstdint>
#include <algorithm>
#include <array>
#include <optional>
#include <utility>
#include <vector>
#include "engine/graphics/device/modern-programs/Interface.h"
#include "engine/math/C2Vector.h"
#include "engine/math/C3Vector.h"
#include "engine/math/CImVector.h"

class CLayoutFrame;
class CSimpleTexture;
struct CSimpleBatchedMesh;

/** The part of a file a texture shows, its borders, and what is repeated. */
struct TexturePicture {
    bool isRepeatedX;
    bool isRepeatedY;
    /** Parts of the file. A left above the right mirrors it, and so does a top above the bottom. */
    float left;
    float top;
    float right;
    float bottom;
    /** In pixels of the file, by the side of the texture they are drawn on. */
    float marginLeft;
    float marginTop;
    float marginRight;
    float marginBottom;
    /** Units of the interface for one pixel of the file. */
    float scale;

    bool operator==(const TexturePicture&) const = default;
};

/** What a texture shows of its file now, along the sides of the file. */
struct ShownPart {
    /** That of the texture, or one made of the coordinates of the scripts while animations cut or move them. */
    TexturePicture picture = { .left = 0.0f, .top = 0.0f, .right = 1.0f, .bottom = 1.0f, .scale = 1.0f };
    /** How far the coordinates are moved, in parts of the part. */
    float moveX = 0.0f;
    float moveY = 0.0f;
    /** Going over the texture goes down the file. Only from the coordinates of the scripts. */
    bool isOnItsSide = false;
    /** The file comes again and again by itself: the whole of it is the part, and there is no neighbour. */
    bool isEndlessX = false;
    bool isEndlessY = false;

    bool operator==(const ShownPart&) const = default;
};

/** A texture whose alpha multiplies that of another one, by where the two lie on the screen. */
struct TextureMask {
    CSimpleTexture* texture;
    /** What holds beside its rectangle. */
    ModernPrograms::InterfaceOutside across;
    ModernPrograms::InterfaceOutside down;
};

/** What only the newer program of the interface draws, but for the masks. The defaults ask for nothing. */
struct TextureEffect {
    float grey = 0.0f;
    float sharp = 0.0f;
    /** The sweep, in turns, clockwise from the top: what lies from the first angle to the second is drawn. */
    float from = 0.0f;
    float to = 1.0f;
    float softEnds = 0.0f;
    /** The width of each soft edge, in units of the interface. */
    float softLeft = 0.0f;
    float softTop = 0.0f;
    float softRight = 0.0f;
    float softBottom = 0.0f;

    bool IsSweep() const { return from != 0.0f || to != 1.0f; }
    bool HasSoftEdges() const { return softLeft > 0.0f || softTop > 0.0f || softRight > 0.0f || softBottom > 0.0f; }
    bool operator==(const TextureEffect&) const = default;
};

/** Clockwise on the screen, around a point of the rectangle of the texture: 0, 0 is its upper left. */
struct TextureTurn {
    float turns = 0.0f;
    float originX = 0.0f;
    float originY = 0.0f;
};

/**
 * How far each corner is from its place, to the right and up, in units of the interface. In the order of the client: the left
 * side, then the right one, each from the top.
 */
struct TextureCorners {
    std::array<C2Vector, 4> moved = {};

    bool IsAtRest() const {
        return std::ranges::all_of(moved, [](const C2Vector& corner) { return corner.x == 0.0f && corner.y == 0.0f; });
    }
};

/**
 * How a texture is drawn when the stock interface could not ask for it: in slices, with a repeated piece, turned, with
 * moved corners, masks or an effect, or not at all because it is a mask. The corners of the layout and the coordinates of the
 * scripts are only read, so both are there again once this is gone.
 */
class TextureShape {
    public:
    /** Takes the lines for the log. */
    static inline void (*s_note)(const char* text) = nullptr;

    /** Units of the interface in a length of the layout, at the scale of the texture. */
    static float UnitsOf(const CLayoutFrame& frame, float length);
    /** Where the upper left, lower left and upper right corners of the rectangle are drawn, animations and turn included. Those SetCorners moves are not. */
    static std::array<C3Vector, 3> CornersOf(const CSimpleTexture& texture);

    bool IsStock() const { return !m_isAnimated && !m_picture && m_turn.turns == 0.0f && m_corners.IsAtRest() && m_masks.empty() && m_masked.empty() && m_effect == TextureEffect{}; }
    /** Of the pieces of a picture. */
    static constexpr float MOST_PIECES = 1024.0f;

    void SetPicture(const std::optional<TexturePicture>& picture);
    void SetTurn(const TextureTurn& turn) { m_turn = turn; }
    void SetCorners(const TextureCorners& corners) { m_corners = corners; }
    /** The corners are moved, and nothing that goes by the rectangle of the texture holds them at rest. */
    bool HasMovedCorners(const CSimpleTexture& texture) const;
    const std::optional<TexturePicture>& Picture() const { return m_picture; }
    bool IsTurned() const { return m_turn.turns != 0.0f; }
    /** The picture has borders or a repeated piece, so that its coordinates do not go evenly over the texture. */
    bool IsSliced() const;

    const TextureEffect& Effect() const { return m_effect; }
    /** With the angles an animation gives. */
    TextureEffect EffectOf(const CSimpleTexture& texture) const;
    void SetEffect(const TextureEffect& effect) { m_effect = effect; }

    const std::vector<TextureMask>& Masks() const { return m_masks; }
    /** The textures that have this one as a mask, once for each place in their lists. It is not drawn itself while there is one. */
    const std::vector<CSimpleTexture*>& Masked() const { return m_masked; }

    /** An animation of an extension changes how the texture is drawn: it needs a shape all the time. */
    void SetAnimated(bool isAnimated) { m_isAnimated = isAnimated; }
    /** Whether the texture is queued with colours. @return true when it was not so before */
    bool SetInColour(bool isInColour) { return std::exchange(m_isInColour, isInColour) != isInColour; }

    /** There may be something for the newer program. */
    bool HasLook(const CSimpleTexture& texture) const;
    /** Null when the coordinates of the scripts hold as they are. */
    std::optional<ShownPart> ShownOf(const CSimpleTexture& texture) const;
    /** As many as the picture asks for at rest: past the most a texture may have they are not laid, and the picture is stretched. */
    float PiecesOf(const CSimpleTexture& texture);
    /** The slices of the picture as the newer program cuts them, by the coordinates of the file. */
    ModernPrograms::InterfaceSlices SlicesOf(const CSimpleTexture& texture) const;

    /** Puts the corners, coordinates and colours of now in place of those of the mesh, until the next call. */
    void Lay(CSimpleTexture& texture, CSimpleBatchedMesh& mesh);
    /** The same with four corners for the whole part of the file: the newer program cuts the slices. */
    void LayWhole(CSimpleTexture& texture, CSimpleBatchedMesh& mesh);

    private:
    // It keeps both ends of each list.
    friend class CSimpleTexture;

    /** A place along one side of the texture, 0 to 1, and what of the file is there. */
    struct Stop {
        float place;
        float coordinate;
        /** The piece ends here: the next stop is at the same place and belongs to the next piece. */
        bool isLast;
    };

    /** One side of the picture, all lengths in pixels of the file. */
    struct Side {
        float first;
        float last;
        float marginFirst;
        float marginLast;
        float pixels;
        float drawn;
        bool isRepeated;
        bool isEndless;
        /** What the middle, or all of an endless file, shows is this much further on: up to one length of it when it is repeated. */
        float moved;

        float Part() const;
        float Pieces() const;
        /** In parts of the file, from its first side to its last one. */
        void MoveBy(float parts);
    };

    struct Sides {
        Side across;
        Side down;
        bool isOnItsSide;
        /** Neither the file nor the texture is empty. */
        bool hasArea;
    };

    static std::vector<Stop> StopsOf(const Side& side);

    void Cut(const Sides& sides);
    void LayColors(const CSimpleTexture& texture, CSimpleBatchedMesh& mesh);
    void LayCorners(CSimpleTexture& texture, CSimpleBatchedMesh& mesh);
    void MeasurePicture(const CSimpleTexture& texture, const ShownPart& shown);
    void NoteStretched(CSimpleTexture& texture);
    static Sides SidesOf(const ShownPart& shown, const C2Vector& file, const C2Vector& size);

    std::optional<TexturePicture> m_picture;
    TextureTurn m_turn;
    TextureCorners m_corners;
    std::vector<TextureMask> m_masks;
    std::vector<CSimpleTexture*> m_masked;
    TextureEffect m_effect;
    bool m_isAnimated = false;
    bool m_isInColour = false;

    // What the picture was cut for.
    std::optional<ShownPart> m_cut;
    float m_pieces = 0.0f;
    bool m_isNoted = false;
    C2Vector m_file;
    C2Vector m_size;

    std::vector<Stop> m_across;
    std::vector<Stop> m_down;
    std::vector<C3Vector> m_places;
    std::vector<C2Vector> m_coordinates;
    std::array<C2Vector, 4> m_wholeCoordinates;
    std::vector<CImVector> m_colors;
    std::array<CImVector, 4> m_cornerColors;
    std::vector<uint16_t> m_indices;
};
