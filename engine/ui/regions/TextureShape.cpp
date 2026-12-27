#include "engine/ui/regions/TextureShape.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <span>
#include <string>
#include "engine/base/Coordinate.h"
#include "engine/graphics/textures/Texture.h"
#include "engine/ui/frames/CSimpleBatchedMesh.h"
#include "engine/ui/regions/CSimpleTexture.h"

namespace {
    // A pixel samples its neighbours when the picture is larger than the file: half a pixel is where that starts.
    constexpr float HALF_PIXEL = 0.5f;

    // Shorter than what can be seen of a pixel of the file.
    constexpr float NOTHING = 0.001f;

    /** The corners of a texture in the order of its arrays. */
    enum Corner : std::size_t {
        UPPER_LEFT,
        LOWER_LEFT,
        UPPER_RIGHT,
        LOWER_RIGHT,
        CORNERS,
    };

    // Exact at both ends, so that pieces keep the corners of the layout.
    C3Vector Between(const C3Vector& from, const C3Vector& to, float part) {
        return C3Vector(std::lerp(from.x, to.x, part), std::lerp(from.y, to.y, part), std::lerp(from.z, to.z, part));
    }

    C3Vector PlaceIn(std::span<const C3Vector, CORNERS> corners, float x, float y) {
        return Between(Between(corners[UPPER_LEFT], corners[UPPER_RIGHT], x), Between(corners[LOWER_LEFT], corners[LOWER_RIGHT], x), y);
    }

    CImVector ColorIn(std::span<const CImVector, CORNERS> corners, float x, float y) {
        const auto channel = [&](uint8_t CImVector::* value) {
            const float upper = std::lerp(static_cast<float>(corners[UPPER_LEFT].*value), static_cast<float>(corners[UPPER_RIGHT].*value), x);
            const float lower = std::lerp(static_cast<float>(corners[LOWER_LEFT].*value), static_cast<float>(corners[LOWER_RIGHT].*value), x);
            return static_cast<uint8_t>(std::lround(std::lerp(upper, lower, y)));
        };

        return CImVector(channel(&CImVector::b), channel(&CImVector::g), channel(&CImVector::r), channel(&CImVector::a));
    }

    /** Turns places given in parts of a rectangle that is not square. */
    class Turning {
        public:
        Turning(const TextureTurn& turn, float width, float height) : m_origin(turn.originX, turn.originY), m_ratio(width / height) {
            // The quarters are exact: a texture turned by one lies on the same pixels.
            const float part = turn.turns - std::floor(turn.turns);
            const auto quarter = static_cast<int>(std::lround(part * 4.0f));
            const float rest = (part - static_cast<float>(quarter) * 0.25f) * 2.0f * std::numbers::pi_v<float>;
            m_cos = std::cos(rest);
            m_sin = std::sin(rest);

            for (int i = 0; i < quarter; i++) {
                const float cos = m_cos;
                m_cos = -m_sin;
                m_sin = cos;
            }
        }

        C2Vector Of(float x, float y) const {
            const float across = x - m_origin.x;
            const float down = y - m_origin.y;
            return C2Vector(m_origin.x + across * m_cos - down * m_sin / m_ratio, m_origin.y + across * m_sin * m_ratio + down * m_cos);
        }

        private:
        C2Vector m_origin;
        float m_ratio;
        float m_cos;
        float m_sin;
    };

    /** Where the parts of a texture are drawn: 0, 0 is its upper left. The animations have moved the corners, and all of it follows. */
    class Laying {
        public:
        Laying(const CSimpleTexture& texture, const TextureTurn& turn) : m_corners(texture.m_positions) {
            const float width = texture.m_rect.maxX - texture.m_rect.minX;
            const float height = texture.m_rect.maxY - texture.m_rect.minY;

            if (turn.turns != 0.0f && width > 0.0f && height > 0.0f) {
                m_turning.emplace(turn, width, height);
            }
        }

        C3Vector Of(float x, float y) const {
            if (m_turning) {
                const C2Vector turned = m_turning->Of(x, y);
                return PlaceIn(m_corners, turned.x, turned.y);
            }

            return PlaceIn(m_corners, x, y);
        }

        private:
        std::span<const C3Vector, CORNERS> m_corners;
        std::optional<Turning> m_turning;
    };

    C2Vector FileOf(const CSimpleTexture& texture) {
        uint32_t width = 0;
        uint32_t height = 0;

        if (texture.m_texture) {
            TextureGetDimensions(texture.m_texture, &width, &height, 0);
        }

        return C2Vector(static_cast<float>(width), static_cast<float>(height));
    }

    C2Vector SizeOf(const CSimpleTexture& texture) {
        return C2Vector(TextureShape::UnitsOf(texture, texture.m_rect.maxX - texture.m_rect.minX), TextureShape::UnitsOf(texture, texture.m_rect.maxY - texture.m_rect.minY));
    }
}

float TextureShape::UnitsOf(const CSimpleTexture& texture, float length) {
    return DDCToNDCWidth(CoordinateGetAspectCompensation() * 1024.0f * length) / texture.m_layoutScale;
}

std::array<C3Vector, 3> TextureShape::CornersOf(const CSimpleTexture& texture) {
    const Laying laying(texture, texture.m_shape ? texture.m_shape->m_turn : TextureTurn{});
    return { laying.Of(0.0f, 0.0f), laying.Of(0.0f, 1.0f), laying.Of(1.0f, 0.0f) };
}

float TextureShape::Side::Part() const {
    return std::fabs(this->last - this->first) * this->pixels;
}

float TextureShape::Side::Pieces() const {
    const float middle = this->Part() - this->marginFirst - this->marginLast;
    const float drawn = this->drawn - this->marginFirst - this->marginLast;
    const float borders = (this->marginFirst > 0.0f ? 1.0f : 0.0f) + (this->marginLast > 0.0f ? 1.0f : 0.0f);

    if (drawn <= NOTHING) {
        return std::max(borders, 1.0f);
    }

    return borders + (this->isRepeated && middle > NOTHING ? std::max(std::ceil(drawn / middle - NOTHING), 1.0f) : 1.0f);
}

std::vector<TextureShape::Stop> TextureShape::StopsOf(const Side& side) {
    std::vector<Stop> stops;
    const float direction = side.last < side.first ? -1.0f : 1.0f;

    // A piece from `from` to `to`, that shows the pixels `start` to `start + pixels` over a length of `whole`. Half a pixel before
    // its ends the coordinate stands still, so that no piece shows a pixel beside its own.
    const auto add = [&](float from, float to, float start, float pixels, float whole) {
        if (to <= from) {
            return;
        }

        const float inside = std::min(HALF_PIXEL, pixels * 0.5f);
        const float edge = inside * whole / std::max(pixels, NOTHING);
        const auto stop = [&](float at) {
            const float pixel = start + std::clamp((at - from) * pixels / whole, inside, pixels - inside);
            stops.push_back({ at / side.drawn, side.first + direction * pixel / side.pixels, false });
        };

        stop(from);

        for (const float at : { from + edge, from + whole - edge }) {
            if (at / side.drawn > stops.back().place && at < to) {
                stop(at);
            }
        }

        stop(to);
        stops.back().isLast = true;
    };

    const float part = side.Part();
    const float middle = std::max(part - side.marginFirst - side.marginLast, 0.0f);
    const float start = side.marginFirst;
    // Without a middle the two borders meet.
    const float rest = side.drawn - side.marginLast;
    const float end = side.marginFirst + side.marginLast <= 0.0f || rest > start + NOTHING ? rest : start;

    if (side.marginFirst > 0.0f) {
        add(0.0f, end > start || side.marginLast > 0.0f ? start : side.drawn, 0.0f, side.marginFirst, side.marginFirst);
    }

    if (end > start) {
        if (side.isRepeated && middle > NOTHING) {
            const auto count = static_cast<int>(std::max(std::ceil((end - start) / middle - NOTHING), 1.0f));

            for (int i = 0; i < count; i++) {
                const float from = start + static_cast<float>(i) * middle;
                add(from, i + 1 < count ? start + static_cast<float>(i + 1) * middle : end, start, middle, middle);
            }
        } else {
            add(start, end, start, middle, end - start);
        }
    }

    if (side.marginLast > 0.0f) {
        add(end, side.drawn, part - side.marginLast, side.marginLast, side.drawn - end);
    }

    return stops;
}

void TextureShape::SetPicture(const std::optional<TexturePicture>& picture) {
    if (m_picture != picture) {
        m_picture = picture;
        m_isCut = false;
    }
}

bool TextureShape::IsSliced() const {
    return m_picture && (m_picture->isRepeatedX || m_picture->isRepeatedY || m_picture->marginLeft > 0.0f || m_picture->marginTop > 0.0f || m_picture->marginRight > 0.0f || m_picture->marginBottom > 0.0f);
}

TextureShape::Sides TextureShape::SidesOf(const C2Vector& file, const C2Vector& size) const {
    const TexturePicture& picture = *m_picture;
    Side across = { picture.left, picture.right, picture.marginLeft, picture.marginRight, file.x, 0.0f, picture.isRepeatedX };
    Side down = { picture.top, picture.bottom, picture.marginTop, picture.marginBottom, file.y, 0.0f, picture.isRepeatedY };

    if (!(size.x > 0.0f) || !(size.y > 0.0f) || !(file.x > 0.0f) || !(file.y > 0.0f)) {
        return { across, down, false };
    }

    float scale = picture.scale;

    for (const auto& [side, length] : { std::pair(&across, size.x), std::pair(&down, size.y) }) {
        // A file smaller than the one the borders were given for: they share the part.
        const float share = side->Part() / std::max(side->marginFirst + side->marginLast, side->Part());
        for (float* margin : { &side->marginFirst, &side->marginLast }) {
            *margin = *margin * share > NOTHING ? *margin * share : 0.0f;
        }

        const float margins = side->marginFirst + side->marginLast;

        // One scale for all four borders: the corners keep their form when they have to shrink.
        if (margins > 0.0f) {
            scale = std::min(scale, length / margins);
        }
    }

    // Far beyond these the numbers stop to add up, and there is nothing left to see.
    constexpr float MOST_DRAWN = 1000000.0f;
    across.drawn = std::clamp(size.x / scale, NOTHING, MOST_DRAWN);
    down.drawn = std::clamp(size.y / scale, NOTHING, MOST_DRAWN);
    return { across, down, true };
}

ModernPrograms::InterfaceSlices TextureShape::SlicesOf(const CSimpleTexture& texture) const {
    ModernPrograms::InterfaceSlices slices;

    if (!this->IsSliced()) {
        return slices;
    }

    const auto [across, down, hasArea] = this->SidesOf(FileOf(texture), SizeOf(texture));

    if (!hasArea) {
        return slices;
    }

    // Two textures of one size in two places of the layout differ by a rounding: they are to have the same numbers.
    const auto round = [](float texels) {
        constexpr float STEPS = 64.0f;
        return std::max(std::round(texels * STEPS), 1.0f) / STEPS;
    };
    const auto times = [](const Side& side, float drawn) {
        return side.isRepeated ? ModernPrograms::InterfaceTimes(drawn, side.marginFirst + side.marginLast, side.Part()) : 1.0f;
    };
    // The part lies upright in the program. The coordinates of the corners mirror it, borders included.
    const bool isMirroredX = across.last < across.first;
    const bool isMirroredY = down.last < down.first;
    slices.on = 1;
    slices.repeats = across.isRepeated || down.isRepeated;
    slices.part = { std::min(across.first, across.last), std::min(down.first, down.last), std::max(across.first, across.last), std::max(down.first, down.last) };
    slices.borders = { isMirroredX ? across.marginLast : across.marginFirst, isMirroredY ? down.marginLast : down.marginFirst, isMirroredX ? across.marginFirst : across.marginLast, isMirroredY ? down.marginFirst : down.marginLast };
    slices.drawnAcross = round(across.drawn);
    slices.drawnDown = round(down.drawn);
    slices.timesAcross = times(across, slices.drawnAcross);
    slices.timesDown = times(down, slices.drawnDown);
    return slices;
}

void TextureShape::NoteStretched(CSimpleTexture& texture) {
    if (m_isNoted || !s_note) {
        return;
    }

    const char* name = texture.GetName();
    const char* path = TextureGetFilename(texture.m_texture);
    m_isNoted = true;
    s_note((std::string("drawing: ") + (name ? name : "a texture without a name") + ", " + (path && *path ? path : "no file") + ": more than 1024 pieces, stretched instead").c_str());
}

float TextureShape::PiecesOf(const CSimpleTexture& texture) {
    if (!m_picture) {
        return 1.0f;
    }

    this->MeasurePicture(texture);
    return m_pieces;
}

void TextureShape::Cut(const Sides& sides) {
    m_across.clear();
    m_down.clear();
    m_coordinates.clear();
    m_indices.clear();
    m_pieces = 0.0f;

    if (!sides.hasArea) {
        return;
    }

    Side across = sides.across;
    Side down = sides.down;

    m_pieces = across.Pieces() * down.Pieces();

    if (m_pieces > MOST_PIECES) {
        across.isRepeated = false;
        down.isRepeated = false;
    }

    m_across = StopsOf(across);
    m_down = StopsOf(down);
    const std::size_t width = m_across.size();

    for (const Stop& row : m_down) {
        for (const Stop& column : m_across) {
            m_coordinates.emplace_back(column.coordinate, row.coordinate);
        }
    }

    for (std::size_t row = 0; row < m_down.size(); row++) {
        for (std::size_t column = 0; column < width; column++) {
            if (m_down[row].isLast || m_across[column].isLast) {
                continue;
            }

            const std::size_t first = row * width + column;

            for (const std::size_t corner : { first, first + width, first + 1, first + 1, first + width, first + width + 1 }) {
                m_indices.push_back(static_cast<uint16_t>(corner));
            }
        }
    }
}

void TextureShape::MeasurePicture(const CSimpleTexture& texture) {
    const C2Vector file = FileOf(texture);
    const C2Vector size = SizeOf(texture);

    if (m_isCut && file.x == m_file.x && file.y == m_file.y && size.x == m_size.x && size.y == m_size.y) {
        return;
    }

    this->Cut(this->SidesOf(file, size));
    m_file = file;
    m_size = size;
    m_isCut = true;
}

void TextureShape::LayCorners(CSimpleTexture& texture, CSimpleBatchedMesh& mesh) {
    const Laying laying(texture, m_turn);
    m_places = { laying.Of(0.0f, 0.0f), laying.Of(0.0f, 1.0f), laying.Of(1.0f, 0.0f), laying.Of(1.0f, 1.0f) };
    mesh.m_position = m_places.data();
}

void TextureShape::LayWhole(CSimpleTexture& texture, CSimpleBatchedMesh& mesh) {
    const TexturePicture& picture = *m_picture;
    this->LayCorners(texture, mesh);
    m_wholeCoordinates = { C2Vector(picture.left, picture.top), C2Vector(picture.left, picture.bottom), C2Vector(picture.right, picture.top), C2Vector(picture.right, picture.bottom) };
    mesh.m_texCoord = m_wholeCoordinates.data();
}

void TextureShape::Lay(CSimpleTexture& texture, CSimpleBatchedMesh& mesh) {
    if (!m_picture) {
        // The coordinates and the colours of the scripts stay those of the four corners.
        this->LayCorners(texture, mesh);
        return;
    }

    this->MeasurePicture(texture);

    if (m_pieces > MOST_PIECES) {
        this->NoteStretched(texture);
    }

    const Laying laying(texture, m_turn);
    m_places.clear();

    for (const Stop& row : m_down) {
        for (const Stop& column : m_across) {
            m_places.push_back(laying.Of(column.place, row.place));
        }
    }

    mesh.m_positionCount = static_cast<uint32_t>(m_places.size());
    mesh.m_position = m_places.data();
    mesh.m_texCoord = m_coordinates.data();
    mesh.m_indices = m_indices.data();
    mesh.m_indexCount = static_cast<uint32_t>(m_indices.size());

    if (mesh.m_color && mesh.m_colorCount) {
        const std::span<const CImVector, CORNERS> colors(texture.m_colors);
        m_colors.clear();

        for (const Stop& row : m_down) {
            for (const Stop& column : m_across) {
                m_colors.push_back(ColorIn(colors, column.place, row.place));
            }
        }

        mesh.m_color = m_colors.data();
    }
}
