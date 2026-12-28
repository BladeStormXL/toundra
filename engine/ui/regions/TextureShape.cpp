#include "engine/ui/regions/TextureShape.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <span>
#include <string>
#include "engine/base/Coordinate.h"
#include "engine/graphics/device/gpu-resources/CGxTex.h"
#include "engine/graphics/textures/Texture.h"
#include "engine/ui/animations/AnimatedLook.h"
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
        Turning(const TextureTurn& turn, float width, float height)
            : m_origin(turn.originX, turn.originY), m_ratio(width / height), m_direction(Placing::DirectionOf(turn.turns)) {}

        C2Vector Of(float x, float y) const {
            const float across = x - m_origin.x;
            const float down = y - m_origin.y;
            return C2Vector(m_origin.x + across * m_direction.x - down * m_direction.y / m_ratio, m_origin.y + across * m_direction.y * m_ratio + down * m_direction.x);
        }

        private:
        C2Vector m_origin;
        float m_ratio;
        /** The cosine and the sine. */
        C2Vector m_direction;
    };

    /**
     * Where the parts of a texture are drawn: 0, 0 is its upper left. The animations of the client have moved the corners, and all of
     * it follows. Those of an extension place it within these corners.
     */
    class Laying {
        public:
        /** @param corners  null for the rectangle alone */
        Laying(const CSimpleTexture& texture, const TextureTurn& turn, const TextureCorners* corners = nullptr)
            : m_corners(texture.m_positions), m_size(texture.m_rect.maxX - texture.m_rect.minX, texture.m_rect.maxY - texture.m_rect.minY) {
            if (!(m_size.x > 0.0f) || !(m_size.y > 0.0f)) {
                return;
            }

            const AnimatedLook* look = texture.GetAnimatedLook();
            const float unit = 1.0f / TextureShape::UnitsOf(texture, 1.0f);

            if (corners) {
                // In parts of the rectangle, and down as all of them.
                m_moved.emplace();
                std::ranges::transform(corners->moved, m_moved->begin(), [&](const C2Vector& corner) { return C2Vector(corner.x * unit / m_size.x, -corner.y * unit / m_size.y); });
            }

            if (look && look->IsPlaced()) {
                m_placing = look->PlacingIn(m_size.x, m_size.y, unit, { { turn.originX, turn.originY }, { turn.turns } });
            } else if (turn.turns != 0.0f) {
                m_turning.emplace(turn, m_size.x, m_size.y);
            }
        }

        C3Vector Of(float x, float y) const {
            if (m_moved) {
                const C2Vector moved = this->MovedAt(x, y);
                x += moved.x;
                y += moved.y;
            }

            if (m_placing) {
                const C2Vector placed = m_placing->Of(C2Vector(x * m_size.x, y * m_size.y));
                return PlaceIn(m_corners, placed.x / m_size.x, placed.y / m_size.y);
            }

            if (m_turning) {
                const C2Vector turned = m_turning->Of(x, y);
                return PlaceIn(m_corners, turned.x, turned.y);
            }

            return PlaceIn(m_corners, x, y);
        }

        private:
        /** Between the corners a place is moved by its share of each. */
        C2Vector MovedAt(float x, float y) const {
            const auto between = [x, y](float upperLeft, float lowerLeft, float upperRight, float lowerRight) {
                return std::lerp(std::lerp(upperLeft, upperRight, x), std::lerp(lowerLeft, lowerRight, x), y);
            };
            const auto& [upperLeft, lowerLeft, upperRight, lowerRight] = *m_moved;
            return C2Vector(between(upperLeft.x, lowerLeft.x, upperRight.x, lowerRight.x), between(upperLeft.y, lowerLeft.y, upperRight.y, lowerRight.y));
        }

        std::span<const C3Vector, CORNERS> m_corners;
        C2Vector m_size;
        std::optional<std::array<C2Vector, CORNERS>> m_moved;
        std::optional<Turning> m_turning;
        std::optional<Placing> m_placing;
    };

    /** The cell of a sheet, by the order of the file, also when the part is mirrored: each cell is then mirrored by itself. */
    void CutCell(float& first, float& last, uint32_t cell, uint32_t cells) {
        const float start = std::min(first, last);
        const float length = std::fabs(last - first) / static_cast<float>(cells);
        const float from = start + static_cast<float>(cell) * length;
        const float to = start + static_cast<float>(cell + 1) * length;
        const bool isMirrored = last < first;
        first = isMirrored ? to : from;
        last = isMirrored ? from : to;
    }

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

float TextureShape::UnitsOf(const CLayoutFrame& frame, float length) {
    return DDCToNDCWidth(CoordinateGetAspectCompensation() * 1024.0f * length) / frame.m_layoutScale;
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

    // A move cuts one piece in two. It does not count, or a picture near the most would change its look on the way.
    return borders + (this->isRepeated && middle > NOTHING ? std::max(std::ceil(drawn / middle - NOTHING), 1.0f) : 1.0f);
}

void TextureShape::Side::MoveBy(float parts) {
    const float middle = this->isEndless ? this->pixels : std::max(this->Part() - this->marginFirst - this->marginLast, 0.0f);
    const float whole = this->isEndless ? this->Part() : middle;
    this->moved = parts * whole * (this->last < this->first ? -1.0f : 1.0f);

    if ((this->isRepeated || this->isEndless) && middle > NOTHING) {
        this->moved -= std::floor(this->moved / middle) * middle;

        // As good as whole pieces.
        if (this->moved < NOTHING || middle - this->moved < NOTHING) {
            this->moved = 0.0f;
        }
    }
}

std::vector<TextureShape::Stop> TextureShape::StopsOf(const Side& side) {
    std::vector<Stop> stops;
    const float direction = side.last < side.first ? -1.0f : 1.0f;

    if (side.isEndless) {
        const float moved = side.first + direction * side.moved / side.pixels;
        return { { 0.0f, moved, false }, { 1.0f, moved + side.last - side.first, true } };
    }

    // A piece from `from` to `to`, that shows the pixels `start` to `start + pixels` over a length of `whole`, the first of them at
    // `first`. Half a pixel before its ends the coordinate stands still, so that no piece shows a pixel beside its own.
    const auto add = [&](float from, float to, float first, float start, float pixels, float whole) {
        if (to <= from) {
            return;
        }

        const float inside = std::min(HALF_PIXEL, pixels * 0.5f);
        const float edge = inside * whole / std::max(pixels, NOTHING);
        const auto stop = [&](float at) {
            const float pixel = start + std::clamp((at - first) * pixels / whole, inside, pixels - inside);
            stops.push_back({ at / side.drawn, side.first + direction * pixel / side.pixels, false });
        };

        stop(from);

        for (const float at : { first + edge, first + whole - edge }) {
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
        add(0.0f, end > start || side.marginLast > 0.0f ? start : side.drawn, 0.0f, 0.0f, side.marginFirst, side.marginFirst);
    }

    if (end > start) {
        if (side.isRepeated && middle > NOTHING) {
            const float first = start - side.moved;
            const auto count = static_cast<int>(std::max(std::ceil((end - first) / middle - NOTHING), 1.0f));

            for (int i = 0; i < count; i++) {
                const float from = first + static_cast<float>(i) * middle;
                add(std::max(from, start), i + 1 < count ? first + static_cast<float>(i + 1) * middle : end, from, start, middle, middle);
            }
        } else {
            const float whole = end - start;
            add(start, end, start - side.moved * whole / std::max(middle, NOTHING), start, middle, whole);
        }
    }

    if (side.marginLast > 0.0f) {
        add(end, side.drawn, end, part - side.marginLast, side.marginLast, side.drawn - end);
    }

    return stops;
}

void TextureShape::SetPicture(const std::optional<TexturePicture>& picture) {
    m_picture = picture;
}

bool TextureShape::HasLook(const CSimpleTexture& texture) const {
    return !m_masks.empty() || (m_picture && (m_picture->isRepeatedX || m_picture->isRepeatedY)) || this->EffectOf(texture) != TextureEffect{};
}

TextureEffect TextureShape::EffectOf(const CSimpleTexture& texture) const {
    TextureEffect effect = m_effect;
    const AnimatedLook* look = m_isAnimated ? texture.GetAnimatedLook() : nullptr;

    // A sweep has no middle to turn around in a picture that was cut.
    if (look && look->angles.isUsed && !this->IsSliced()) {
        effect.from = look->angles.Of(0, m_effect.from);
        effect.to = look->angles.Of(1, m_effect.to);
    }

    return effect;
}

bool TextureShape::HasMovedCorners(const CSimpleTexture& texture) const {
    if (m_corners.IsAtRest() || !m_masked.empty() || this->IsSliced()) {
        return false;
    }

    const TextureEffect effect = this->EffectOf(texture);
    return !effect.IsSweep() && !effect.HasSoftEdges();
}

std::optional<ShownPart> TextureShape::ShownOf(const CSimpleTexture& texture) const {
    const AnimatedLook* look = m_isAnimated ? texture.GetAnimatedLook() : nullptr;
    // The angles of a sweep go by the coordinates of the picture: they would move with them.
    const bool isMoved = look && look->coordinates.isUsed && !this->EffectOf(texture).IsSweep();
    const bool isCut = look && look->cell;
    ShownPart shown;

    if (m_picture) {
        shown.picture = *m_picture;
    } else if (isMoved || isCut) {
        const auto& [upperLeft, lowerLeft, upperRight, lowerRight] = texture.m_texCoords;
        const auto isSame = [](float one, float other) {
            constexpr float SAME_COORDINATE = 0.00001f;
            return std::fabs(one - other) < SAME_COORDINATE;
        };
        const bool isUpright = isSame(upperLeft.x, lowerLeft.x) && isSame(upperLeft.y, upperRight.y) && isSame(lowerRight.x, upperRight.x) && isSame(lowerRight.y, lowerLeft.y);
        shown.isOnItsSide = !isUpright && isSame(upperLeft.y, lowerLeft.y) && isSame(upperLeft.x, upperRight.x) && isSame(lowerRight.x, lowerLeft.x) && isSame(lowerRight.y, upperRight.y);

        // Coordinates turned by another angle leave no upright part of the file.
        if (!isUpright && !shown.isOnItsSide) {
            return std::nullopt;
        }

        TexturePicture& picture = shown.picture;
        picture.left = upperLeft.x;
        picture.top = upperLeft.y;
        picture.right = lowerRight.x;
        picture.bottom = lowerRight.y;
        const CGxTex* file = isCut || !texture.m_texture || TextureOnAtlas(texture.m_texture) ? nullptr : TextureGetGxTex(texture.m_texture, 0, nullptr);

        if (file) {
            const auto isWhole = [&](uint32_t tileFlag, float first, float last) {
                return (texture.m_textureFlags & tileFlag) || std::fabs(last - first) >= 1.0f;
            };
            shown.isEndlessX = file->m_flags.m_wrapU && isWhole(CSimpleTexture::FLAG_HORIZ_TILE, picture.left, picture.right);
            shown.isEndlessY = file->m_flags.m_wrapV && isWhole(CSimpleTexture::FLAG_VERT_TILE, picture.top, picture.bottom);
        }
    } else {
        return std::nullopt;
    }

    if (isCut) {
        CutCell(shown.picture.left, shown.picture.right, look->cell->column, look->cell->columns);
        CutCell(shown.picture.top, shown.picture.bottom, look->cell->row, look->cell->rows);
    }

    if (isMoved) {
        shown.moveX = look->coordinates.Of(0, 0.0f);
        shown.moveY = look->coordinates.Of(1, 0.0f);
    }

    return shown;
}

bool TextureShape::IsSliced() const {
    return m_picture && (m_picture->isRepeatedX || m_picture->isRepeatedY || m_picture->marginLeft > 0.0f || m_picture->marginTop > 0.0f || m_picture->marginRight > 0.0f || m_picture->marginBottom > 0.0f);
}

TextureShape::Sides TextureShape::SidesOf(const ShownPart& shown, const C2Vector& file, const C2Vector& size) {
    const TexturePicture& picture = shown.picture;
    Side across = { picture.left, picture.right, picture.marginLeft, picture.marginRight, file.x, 0.0f, picture.isRepeatedX, shown.isEndlessX, 0.0f };
    Side down = { picture.top, picture.bottom, picture.marginTop, picture.marginBottom, file.y, 0.0f, picture.isRepeatedY, shown.isEndlessY, 0.0f };

    if (shown.isOnItsSide) {
        std::swap(across, down);
    }

    if (!(size.x > 0.0f) || !(size.y > 0.0f) || !(file.x > 0.0f) || !(file.y > 0.0f)) {
        return { across, down, shown.isOnItsSide, false };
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
    (shown.isOnItsSide ? down : across).MoveBy(shown.moveX);
    (shown.isOnItsSide ? across : down).MoveBy(shown.moveY);
    return { across, down, shown.isOnItsSide, true };
}

ModernPrograms::InterfaceSlices TextureShape::SlicesOf(const CSimpleTexture& texture) const {
    ModernPrograms::InterfaceSlices slices;

    if (!this->IsSliced()) {
        return slices;
    }

    // The program knows no move of the middle.
    const Sides sides = SidesOf(*this->ShownOf(texture), FileOf(texture), SizeOf(texture));

    if (!sides.hasArea) {
        return slices;
    }

    const auto& [across, down] = std::pair(sides.across, sides.down);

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
    const std::optional<ShownPart> shown = this->ShownOf(texture);

    if (!shown) {
        return 1.0f;
    }

    this->MeasurePicture(texture, *shown);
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
        for (Side* side : { &across, &down }) {
            side->isRepeated = false;
            side->moved = 0.0f;
        }
    }

    m_across = StopsOf(across);
    m_down = StopsOf(down);
    const std::size_t width = m_across.size();

    for (const Stop& row : m_down) {
        for (const Stop& column : m_across) {
            m_coordinates.emplace_back(sides.isOnItsSide ? row.coordinate : column.coordinate, sides.isOnItsSide ? column.coordinate : row.coordinate);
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

void TextureShape::MeasurePicture(const CSimpleTexture& texture, const ShownPart& shown) {
    const C2Vector file = FileOf(texture);
    const C2Vector size = SizeOf(texture);

    if (m_cut == shown && file.x == m_file.x && file.y == m_file.y && size.x == m_size.x && size.y == m_size.y) {
        return;
    }

    this->Cut(SidesOf(shown, file, size));
    m_file = file;
    m_size = size;
    m_cut = shown;
}

void TextureShape::LayColors(const CSimpleTexture& texture, CSimpleBatchedMesh& mesh) {
    const AnimatedLook* look = texture.GetAnimatedLook();

    if (mesh.m_color && look && look->HasColours()) {
        m_cornerColors = texture.DrawnColors();
        mesh.m_color = m_cornerColors.data();
        mesh.m_colorCount = texture.m_colorCount > 1 ? CORNERS : 0;
    }
}

void TextureShape::LayCorners(CSimpleTexture& texture, CSimpleBatchedMesh& mesh) {
    const Laying laying(texture, m_turn, this->HasMovedCorners(texture) ? &m_corners : nullptr);
    m_places = { laying.Of(0.0f, 0.0f), laying.Of(0.0f, 1.0f), laying.Of(1.0f, 0.0f), laying.Of(1.0f, 1.0f) };
    mesh.m_position = m_places.data();
    this->LayColors(texture, mesh);
}

void TextureShape::LayWhole(CSimpleTexture& texture, CSimpleBatchedMesh& mesh) {
    const TexturePicture picture = this->ShownOf(texture)->picture;
    this->LayCorners(texture, mesh);
    m_wholeCoordinates = { C2Vector(picture.left, picture.top), C2Vector(picture.left, picture.bottom), C2Vector(picture.right, picture.top), C2Vector(picture.right, picture.bottom) };
    mesh.m_texCoord = m_wholeCoordinates.data();
}

void TextureShape::Lay(CSimpleTexture& texture, CSimpleBatchedMesh& mesh) {
    const std::optional<ShownPart> shown = this->ShownOf(texture);

    if (!shown) {
        // The coordinates and the colours of the scripts stay those of the four corners.
        this->LayCorners(texture, mesh);
        return;
    }

    this->MeasurePicture(texture, *shown);
    this->LayColors(texture, mesh);

    if (m_pieces > MOST_PIECES) {
        this->NoteStretched(texture);
    }

    const Laying laying(texture, m_turn, this->HasMovedCorners(texture) ? &m_corners : nullptr);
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
        const std::span<const CImVector, CORNERS> colors(mesh.m_color, CORNERS);
        m_colors.clear();

        for (const Stop& row : m_down) {
            for (const Stop& column : m_across) {
                m_colors.push_back(ColorIn(colors, column.place, row.place));
            }
        }

        mesh.m_color = m_colors.data();
    }
}
