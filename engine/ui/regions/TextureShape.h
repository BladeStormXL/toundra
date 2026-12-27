#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>
#include "engine/math/C2Vector.h"
#include "engine/math/C3Vector.h"
#include "engine/math/CImVector.h"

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

/** Clockwise on the screen, around a point of the rectangle of the texture: 0, 0 is its upper left. */
struct TextureTurn {
    float turns = 0.0f;
    float originX = 0.0f;
    float originY = 0.0f;
};

/**
 * How a texture is drawn when the stock interface could not ask for it: in slices, with a repeated piece, turned. The
 * corners of the layout and the coordinates of the scripts are only read, so both are there again once this is gone.
 */
class TextureShape {
    public:
    /** Takes the lines for the log. */
    static inline void (*s_note)(const char* text) = nullptr;

    bool IsStock() const { return !m_picture && m_turn.turns == 0.0f; }
    void SetPicture(const std::optional<TexturePicture>& picture);
    void SetTurn(const TextureTurn& turn) { m_turn = turn; }

    /** Puts the corners, coordinates and colours of now in place of those of the mesh, until the next call. */
    void Lay(CSimpleTexture& texture, CSimpleBatchedMesh& mesh);

    private:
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

        float Part() const;
        float Pieces() const;
    };

    static std::vector<Stop> StopsOf(const Side& side);

    void Cut(CSimpleTexture& texture, const C2Vector& file, const C2Vector& size);
    void MeasurePicture(CSimpleTexture& texture);

    std::optional<TexturePicture> m_picture;
    TextureTurn m_turn;

    // What the picture was cut for.
    bool m_isCut = false;
    bool m_isNoted = false;
    C2Vector m_file;
    C2Vector m_size;

    std::vector<Stop> m_across;
    std::vector<Stop> m_down;
    std::vector<C3Vector> m_places;
    std::vector<C2Vector> m_coordinates;
    std::vector<CImVector> m_colors;
    std::vector<uint16_t> m_indices;
};
