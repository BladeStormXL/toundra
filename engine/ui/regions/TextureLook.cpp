#include "engine/ui/regions/TextureLook.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <utility>
#include "engine/graphics/textures/Texture.h"
#include "engine/ui/frames/CSimpleFrame.h"
#include "engine/ui/frames/DrawnPlace.h"
#include "engine/ui/regions/CSimpleTexture.h"
#include "engine/ui/regions/TextureShape.h"

namespace {
    using ModernPrograms::InterfaceLook;
    using ModernPrograms::InterfaceMask;
    using ModernPrograms::InterfaceOutside;
    using ModernPrograms::InterfaceSides;
    using ModernPrograms::InterfaceSlices;

    /** Coordinates that differ by less are the same: far under a pixel of any file. */
    constexpr float SAME_COORDINATE = 0.00001f;

    /** The same for places: the animations bring corners of one side to it each by a sum of its own. */
    constexpr float SAME_PLACE = 0.00001f;

    /** What a texture shows of its file: the coordinates at its upper left corner, and what they change by to the right side and to the lower one. */
    struct FilePart {
        C2Vector first;
        C2Vector across;
        C2Vector down;
    };

    /** Where a file is on the picture the card has: the client puts small ones together. */
    struct Atlas {
        C2Vector offset = C2Vector(0.0f, 0.0f);
        float scale = 1.0f;

        explicit Atlas(HTEXTURE texture) {
            if (TextureOnAtlas(texture)) {
                TextureGetAtlasOffsetAndScale(texture, offset, scale);
            }
        }

        InterfaceSides Of(const InterfaceSides& sides) const {
            return { scale * sides.left + offset.x, scale * sides.top + offset.y, scale * sides.right + offset.x, scale * sides.bottom + offset.y };
        }

        InterfaceSlices Of(InterfaceSlices slices) const {
            slices.part = this->Of(slices.part);
            return slices;
        }

        FilePart Of(const FilePart& part) const {
            return {
                C2Vector(scale * part.first.x + offset.x, scale * part.first.y + offset.y),
                C2Vector(scale * part.across.x, scale * part.across.y),
                C2Vector(scale * part.down.x, scale * part.down.y),
            };
        }
    };

    FilePart PartOf(const CSimpleTexture& texture) {
        if (const auto shown = texture.m_shape->ShownOf(texture)) {
            const TexturePicture& picture = shown->picture;
            const C2Vector alongX(picture.right - picture.left, 0.0f);
            const C2Vector alongY(0.0f, picture.bottom - picture.top);
            return { C2Vector(picture.left, picture.top), shown->isOnItsSide ? alongY : alongX, shown->isOnItsSide ? alongX : alongY };
        }

        const auto& corners = texture.m_texCoords;
        return { corners[0], C2Vector(corners[2].x - corners[0].x, corners[2].y - corners[0].y), C2Vector(corners[1].x - corners[0].x, corners[1].y - corners[0].y) };
    }

    bool IsNothing(float coordinate) {
        return std::fabs(coordinate) < SAME_COORDINATE;
    }

    MaskPlane PlaneOf(const std::array<C3Vector, 3>& corners, const FilePart& part) {
        const auto& [upperLeft, lowerLeft, upperRight] = corners;
        const C2Vector across(upperRight.x - upperLeft.x, upperRight.y - upperLeft.y);
        const C2Vector down(lowerLeft.x - upperLeft.x, lowerLeft.y - upperLeft.y);
        const float area = across.x * down.y - across.y * down.x;

        // Far under a pixel. Below it the numbers could grow past what a float holds.
        constexpr float NO_AREA = 1e-12f;

        if (!(std::fabs(area) > NO_AREA) || !std::isfinite(area)) {
            // Without a size every place is beside it.
            const C2Vector beside(part.first.x - part.across.x - part.down.x, part.first.y - part.across.y - part.down.y);
            return { C3Vector(0.0f, 0.0f, 0.0f), beside, C2Vector(0.0f, 0.0f), C2Vector(0.0f, 0.0f) };
        }

        return {
            upperLeft,
            part.first,
            C2Vector((part.across.x * down.y - part.down.x * across.y) / area, (part.across.y * down.y - part.down.y * across.y) / area),
            C2Vector((part.down.x * across.x - part.across.x * down.x) / area, (part.down.y * across.x - part.across.y * down.x) / area),
        };
    }

    std::array<C3Vector, 3> PlacedCorners(const CSimpleTexture& texture, const DrawnPlace& place) {
        std::array<C3Vector, 3> corners = TextureShape::CornersOf(texture);

        for (C3Vector& corner : corners) {
            corner = place.Of(corner);
        }

        return corners;
    }

    /** The plane for the places of a texture before its frame is placed, from the one for where they are drawn. */
    MaskPlane BeforePlace(const MaskPlane& plane, const DrawnPlace& place) {
        const auto along = [&plane](const C2Vector& way) {
            return C2Vector(way.x * plane.right.x + way.y * plane.up.x, way.x * plane.right.y + way.y * plane.up.y);
        };
        return { C3Vector(0.0f, 0.0f, 0.0f), plane.Of(place.Of(C3Vector(0.0f, 0.0f, 0.0f))), along(place.right), along(place.up) };
    }

    /**
     * Moves a side of the rectangle of a mask half a pixel inside when the picture goes on behind it: the card mixes that pixel
     * with the next one, which is not of the mask.
     */
    void KeepNeighboursOut(float& first, float& last, InterfaceOutside outside, uint32_t pixels, bool isAlone) {
        const float inside = pixels ? 0.5f / static_cast<float>(pixels) : 0.0f;

        if (outside == InterfaceOutside::Repeats || last - first <= 2.0f * inside) {
            return;
        }

        // At its own end a file has no neighbour.
        if (first > 0.0f || (first == 0.0f && !isAlone)) {
            first += inside;
        }

        if (last < 1.0f || (last == 1.0f && !isAlone)) {
            last -= inside;
        }
    }

    bool IsCutAtItsSides(InterfaceOutside outside) {
        return outside == InterfaceOutside::AllShows || outside == InterfaceOutside::NothingShows;
    }

    /**
     * Brings the coordinates of one axis from the sides `first` and `last` to the moved ones. Where a rule begins beside the
     * rectangle, the sides of the mask have to fall on those of the rectangle, or the rule would hold in a strip of the mask too.
     */
    void MoveWithSides(FilePart& part, float C2Vector::* axis, float first, float last, float movedFirst, float movedLast) {
        if (first == movedFirst && last == movedLast) {
            return;
        }

        const float scale = (movedLast - movedFirst) / (last - first);
        part.first.*axis = movedFirst + (part.first.*axis - first) * scale;
        part.across.*axis *= scale;
        part.down.*axis *= scale;
    }

    struct LaidMask {
        InterfaceMask mask;
        /** What its corners show, on the picture the card has. */
        FilePart part;
    };

    /** The rectangle of a mask stays where it is in the file. Its rule holds for what the coordinates find beside it. */
    void MoveInFile(float& coordinate, float parts, float first, float last, InterfaceOutside outside) {
        // Whole pieces of what repeats are left out: far from 0 the numbers have no pixels.
        coordinate += (outside == InterfaceOutside::Repeats ? parts - std::floor(parts) : parts) * (last - first);
    }

    LaidMask MaskOf(const TextureMask& given) {
        const CSimpleTexture& texture = *given.texture;
        const Atlas atlas(texture.m_texture);
        FilePart part = PartOf(texture);
        InterfaceMask mask;
        mask.across = given.across;
        mask.down = given.down;
        mask.slices = texture.m_shape->SlicesOf(texture);

        if (mask.slices.on) {
            mask.rectangle = atlas.Of(mask.slices.part);
            mask.slices = atlas.Of(mask.slices);
            return { mask, atlas.Of(part) };
        }

        const bool isUpright = IsNothing(part.across.y) && IsNothing(part.down.x);
        const bool isOnItsSide = IsNothing(part.across.x) && IsNothing(part.down.y);

        // Coordinates turned by another angle leave no upright rectangle in the file: the whole file stands for it.
        if (isUpright || isOnItsSide) {
            const float right = part.first.x + part.across.x + part.down.x;
            const float bottom = part.first.y + part.across.y + part.down.y;
            mask.rectangle = { std::min(part.first.x, right), std::min(part.first.y, bottom), std::max(part.first.x, right), std::max(part.first.y, bottom) };

            if (isOnItsSide) {
                std::swap(mask.across, mask.down);
            }
        }

        uint32_t width = 0;
        uint32_t height = 0;
        TextureGetDimensions(texture.m_texture, &width, &height, 0);
        const bool isAlone = !TextureOnAtlas(texture.m_texture);
        const InterfaceSides whole = mask.rectangle;

        if (const auto shown = texture.m_shape->ShownOf(texture)) {
            MoveInFile(part.first.x, shown->moveX, whole.left, whole.right, mask.across);
            MoveInFile(part.first.y, shown->moveY, whole.top, whole.bottom, mask.down);
        }

        KeepNeighboursOut(mask.rectangle.left, mask.rectangle.right, mask.across, width, isAlone);
        KeepNeighboursOut(mask.rectangle.top, mask.rectangle.bottom, mask.down, height, isAlone);

        if (IsCutAtItsSides(mask.across)) {
            MoveWithSides(part, &C2Vector::x, whole.left, whole.right, mask.rectangle.left, mask.rectangle.right);
        }

        if (IsCutAtItsSides(mask.down)) {
            MoveWithSides(part, &C2Vector::y, whole.top, whole.bottom, mask.rectangle.top, mask.rectangle.bottom);
        }

        mask.rectangle = atlas.Of(mask.rectangle);
        return { mask, atlas.Of(part) };
    }

    /**
     * The sweep goes by the coordinates of the picture. Those may be turned, mirrored, or the part of a sheet: the rectangle takes
     * the mirror and the part, the angles move back by the turn.
     */
    void AddSweep(const TextureEffect& effect, const FilePart& part, InterfaceLook& look) {
        const C2Vector middle(part.first.x + (part.across.x + part.down.x) * 0.5f, part.first.y + (part.across.y + part.down.y) * 0.5f);
        const bool isMirrored = part.across.x * part.down.y - part.across.y * part.down.x < 0.0f;
        const float halfWidth = std::hypot(part.across.x, part.down.x) * (isMirrored ? -0.5f : 0.5f);
        const float halfHeight = std::hypot(part.across.y, part.down.y) * 0.5f;
        float turns = 0.0f;

        if (halfWidth != 0.0f && halfHeight != 0.0f) {
            constexpr float SAME_ANGLE = 0.0001f;
            turns = std::atan2(part.across.y / halfHeight, part.across.x / halfWidth) / (2.0f * std::numbers::pi_v<float>);
            const float quarters = std::round(turns * 4.0f) * 0.25f;
            turns = std::fabs(turns - quarters) < SAME_ANGLE ? quarters : turns;
        }

        look.from = effect.from + turns;
        look.to = effect.to + turns;
        look.softEnds = effect.softEnds;
        look.swept = { middle.x - halfWidth, middle.y - halfHeight, middle.x + halfWidth, middle.y + halfHeight };
    }

    /** How many pixels of the screen one of the file covers, along the side where it covers fewer. */
    float PixelsOfOne(const CSimpleTexture& texture, const FilePart& part, const std::array<C3Vector, 3>& corners, float pixels) {
        const float width = std::hypot(corners[2].x - corners[0].x, corners[2].y - corners[0].y) * pixels;
        const float height = std::hypot(corners[1].x - corners[0].x, corners[1].y - corners[0].y) * pixels;
        float across;
        float down;

        if (const InterfaceSlices slices = texture.m_shape->SlicesOf(texture); slices.on) {
            across = slices.drawnAcross;
            down = slices.drawnDown;
        } else {
            uint32_t fileWidth = 0;
            uint32_t fileHeight = 0;
            TextureGetDimensions(texture.m_texture, &fileWidth, &fileHeight, 0);
            across = std::hypot(part.across.x * static_cast<float>(fileWidth), part.across.y * static_cast<float>(fileHeight));
            down = std::hypot(part.down.x * static_cast<float>(fileWidth), part.down.y * static_cast<float>(fileHeight));
        }

        if (!(across > 0.0f) || !(down > 0.0f)) {
            return 0.0f;
        }

        // Two textures of one size in two places differ by a rounding: they are to have the same number.
        constexpr float STEPS = 64.0f;
        constexpr float MOST = 65536.0f;
        return std::round(std::min({ width / across, height / down, MOST }) * STEPS) / STEPS;
    }

    /** Only for an upright texture: the program knows the sides by their place on the screen. */
    void AddSoftEdges(const CSimpleTexture& texture, const TextureEffect& effect, const DrawnPlace& place, const std::array<C3Vector, 3>& corners, InterfaceLook& look) {
        const auto& [upperLeft, lowerLeft, upperRight] = corners;

        const AnimatedLook* animated = texture.GetAnimatedLook();
        const bool isTurned = texture.m_shape->IsTurned() && !(animated && animated->turn);
        const bool isUpright = !isTurned && std::fabs(upperLeft.x - lowerLeft.x) < SAME_PLACE && std::fabs(upperLeft.y - upperRight.y) < SAME_PLACE;

        if (!isUpright || upperLeft.x >= upperRight.x || lowerLeft.y >= upperLeft.y) {
            return;
        }

        const float unit = 1.0f / TextureShape::UnitsOf(texture, 1.0f);
        const float across = unit * place.right.x;
        const float down = unit * place.up.y;
        look.soft = { effect.softLeft * across, effect.softTop * down, effect.softRight * across, effect.softBottom * down };
        look.sides = { upperLeft.x, upperLeft.y, upperRight.x, lowerLeft.y };
    }
}

C2Vector MaskPlane::Of(const C3Vector& place) const {
    const float x = place.x - origin.x;
    const float y = place.y - origin.y;
    return C2Vector(first.x + x * right.x + y * up.x, first.y + x * right.y + y * up.y);
}

bool TextureLook::Read(CSimpleTexture& texture, float pixels, const DrawnPlace& place) {
    TextureShape& shape = *texture.m_shape;
    const TextureEffect effect = shape.EffectOf(texture);
    InterfaceLook asked;
    this->masks = {};

    // One draw has to be able to number the corners of all pieces, each of them cut on both sides. The few more a move adds have room.
    constexpr float MOST_IN_ONE_DRAW = 500.0f;
    const bool isPictureAlone = shape.Masks().empty() && effect == TextureEffect{};
    this->isWhole = shape.PiecesOf(texture) > (isPictureAlone ? TextureShape::MOST_PIECES : MOST_IN_ONE_DRAW);

    if (this->isWhole) {
        asked.slices = Atlas(texture.m_texture).Of(shape.SlicesOf(texture));
    }

    for (const TextureMask& mask : shape.Masks()) {
        const CSimpleTexture& laid = *mask.texture;
        CGxTex* const picture = laid.m_visible && laid.m_texture ? TextureGetGxTex(laid.m_texture, 0, nullptr) : nullptr;

        if (picture) {
            this->masks[asked.masks] = picture;
            const LaidMask read = MaskOf(mask);
            const DrawnPlace placeOfMask = laid.m_parent ? laid.m_parent->GetDrawnPlace() : DrawnPlace();

            // In one window both are placed alike, and the layout says all.
            if (placeOfMask == place) {
                this->planes[asked.masks] = PlaneOf(TextureShape::CornersOf(laid), read.part);
            } else {
                this->planes[asked.masks] = BeforePlace(PlaneOf(PlacedCorners(laid, placeOfMask), read.part), place);
            }

            asked.mask[asked.masks++] = read.mask;
        }
    }

    if (effect != TextureEffect{}) {
        const std::array<C3Vector, 3> corners = PlacedCorners(texture, place);
        const FilePart part = PartOf(texture);

        if (effect.IsSweep()) {
            AddSweep(effect, Atlas(texture.m_texture).Of(part), asked);
        }

        if (effect.sharp > 0.0f) {
            // At 1 the change from one pixel of the file to the next takes one of the screen, at 0 the whole of it.
            const float covered = PixelsOfOne(texture, part, corners, pixels);
            asked.sharp = covered > 1.0f ? ModernPrograms::InterfaceSharp(1.0f / std::lerp(1.0f, 1.0f / covered, effect.sharp)) : 0.0f;
        }

        asked.grey = effect.grey;
        AddSoftEdges(texture, effect, place, corners, asked);
    }

    if (ModernPrograms::IsPlainInterfaceLook(asked)) {
        return false;
    }

    // A script that asked for the stock grey gets all of it, here too.
    CGxShader* const stockGrey = CSimpleTexture::GetImageModePixelShader(ImageMode_Desaturate);

    if (stockGrey && texture.m_shader == stockGrey) {
        asked.grey = 1.0f;
    }

    this->look = ModernPrograms::SettledInterfaceLook(asked);
    return true;
}
