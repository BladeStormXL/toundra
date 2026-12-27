#include "engine/graphics/device/CGxDevice.h"
#include "engine/graphics/device/InterfaceRenderer.h"
#include "engine/ui/frames/CSimpleFrame.h"
#include "engine/ui/frames/CSimpleTop.h"
#include "engine/graphics/textures/Texture.h"
#include "engine/ui/regions/CSimpleRegion.h"
#include "engine/ui/regions/CSimpleTexture.h"
#include "engine/ui/regions/TextureShape.h"
#include "engine/ui/widgets/CSimpleStatusBar.h"
#include "game/ecs/Ecs.h"
#include "game/extensions/Common.h"
#include "game/ui/action-bars/Cooldown.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <span>

// The table "drawing": how the frames, textures and texts that exist already are cut, ordered, sliced, turned and masked. The
// drawing of the interface does the work, from what is noted here on each of them.

namespace ExtensionTables {
    static_assert(EXT_CLIP_CHILDREN == CSimpleFrame::CLIP_CHILDREN && EXT_CLIP_OWN == CSimpleFrame::CLIP_OWN && EXT_CLIP_MOUSE == CSimpleFrame::CLIP_MOUSE);

    static_assert(EXT_MASKS_MOST == ModernPrograms::MAX_INTERFACE_MASKS);

    static constexpr int32_t MOST_LEVEL = 10000;
    /** For the lengths and the points of a turn a script gives: far off any screen, and far from what a float holds. */
    static constexpr float MOST_UNITS = 10000.0f;

    // Something was set since the DLL came: there may be something to put back when it goes.
    static bool s_isUsed;

    // A frame a script would not be allowed to change now either. The interface is told as by the methods of the scripts.
    static bool IsBlocked(CSimpleFrame& frame) {
        if (frame.ProtectedFunctionsAllowed()) {
            return false;
        }

        CSimpleTop::s_instance->NotifyActionBlocked(&frame);
        return true;
    }

    static uint32_t ApiCan() {
        if (!OnMainThread()) {
            return 0;
        }

        // The renderer keeps what it found: this reads no file.
        InterfaceRenderer* renderer = g_theGxDevicePtr ? g_theGxDevicePtr->Interface() : nullptr;
        const bool hasPrograms = renderer && renderer->HasPrograms();
        const CSimpleTop* top = CSimpleTop::s_instance;
        const bool isHeld = top && !top->m_allowProtectedActions;
        return (hasPrograms ? EXT_DRAWING_CAN_PROGRAM : 0) | (isHeld ? EXT_DRAWING_HELD : 0);
    }

    static int ApiSetClip(uint64_t number, uint32_t flags) {
        CSimpleFrame* frame = WidgetFrame(number);

        if (!frame || (flags & ~CSimpleFrame::CLIP_ALL)) {
            return 0;
        }

        if (IsBlocked(*frame)) {
            return EXT_DRAWING_BLOCKED;
        }

        s_isUsed = true;
        frame->SetClip(flags);
        return 1;
    }

    static int ApiSetLevel(uint64_t number, int32_t level, uint32_t flags) {
        CSimpleFrame* frame = WidgetFrame(number);

        const bool isKept = flags & EXT_LEVEL_KEEP;

        if (!frame || level < 0 || level > (isKept ? 0 : MOST_LEVEL) || (flags & ~(EXT_LEVEL_FIXED | EXT_STRATA_FIXED | EXT_LEVEL_KEEP))) {
            return 0;
        }

        // A parent of a protected frame is protected too: this answers for the frames that move with it.
        if (IsBlocked(*frame)) {
            return EXT_DRAWING_BLOCKED;
        }

        s_isUsed = true;
        frame->m_drawingFlags &= ~(CSimpleFrame::LEVEL_FIXED | CSimpleFrame::STRATA_FIXED);
        frame->m_drawingFlags |= (flags & EXT_LEVEL_FIXED ? CSimpleFrame::LEVEL_FIXED : 0) | (flags & EXT_STRATA_FIXED ? CSimpleFrame::STRATA_FIXED : 0);

        if (!isKept) {
            frame->SetFrameLevel(level, 1, false);
        }

        return 1;
    }

    static int ApiSetSubLevel(uint64_t number, int32_t subLevel) {
        CSimpleRegion* region = WidgetDrawn(number);

        if (!region || subLevel < INT8_MIN || subLevel > INT8_MAX) {
            return 0;
        }

        s_isUsed = true;
        region->SetSubLevel(subLevel);
        return 1;
    }

    // One side of a picture, in the order it is given: the part of the file and the borders on it.
    static bool IsSide(float first, float last, float marginFirst, float marginLast, uint32_t pixels) {
        const bool isPart = first >= 0.0f && first <= 1.0f && last >= 0.0f && last <= 1.0f && first != last;

        if (!isPart || marginFirst < 0.0f || marginLast < 0.0f) {
            return false;
        }

        // Part and borders come from the same whole numbers, each with its own rounding.
        constexpr float ROUNDING = 0.01f;
        return !pixels || marginFirst + marginLast <= std::fabs(last - first) * static_cast<float>(pixels) + ROUNDING;
    }

    static int ApiSetPicture(uint64_t number, const ext_drawing_picture* asked) {
        CSimpleTexture* texture = WidgetTexture(number);

        if (!texture) {
            return 0;
        }

        if (!asked) {
            texture->SetPicture(nullptr);
            return 1;
        }

        if (asked->struct_size < sizeof(ext_drawing_picture)) {
            return 0;
        }

        const ext_drawing_picture picture = *asked;
        const std::array numbers = { picture.left, picture.top, picture.right, picture.bottom, picture.margin_left, picture.margin_top, picture.margin_right, picture.margin_bottom, picture.scale };

        if ((picture.flags & ~(EXT_PICTURE_REPEAT_X | EXT_PICTURE_REPEAT_Y)) || picture.zero || picture.scale <= 0.0f || !std::ranges::all_of(numbers, [](float value) { return std::isfinite(value); })) {
            return 0;
        }

        // Of a file that is not read yet the borders cannot be checked. They are fitted when it is drawn.
        uint32_t width = 0;
        uint32_t height = 0;

        if (texture->m_texture) {
            TextureGetDimensions(texture->m_texture, &width, &height, 0);
        }

        if (!IsSide(picture.left, picture.right, picture.margin_left, picture.margin_right, width) || !IsSide(picture.top, picture.bottom, picture.margin_top, picture.margin_bottom, height)) {
            return 0;
        }

        // The program counts the sweep by the coordinates, which slices bend.
        const bool isSliced = picture.flags || picture.margin_left > 0.0f || picture.margin_top > 0.0f || picture.margin_right > 0.0f || picture.margin_bottom > 0.0f;

        if (isSliced && texture->m_shape && texture->m_shape->Effect().IsSweep()) {
            return 0;
        }

        s_isUsed = true;
        TextureShape::s_note = [](const char* text) { Ecs::ExtensionHostLog(EXT_LOG_WARNING, text); };
        const TexturePicture taken = {
            .isRepeatedX = (picture.flags & EXT_PICTURE_REPEAT_X) != 0,
            .isRepeatedY = (picture.flags & EXT_PICTURE_REPEAT_Y) != 0,
            .left = picture.left,
            .top = picture.top,
            .right = picture.right,
            .bottom = picture.bottom,
            .marginLeft = picture.margin_left,
            .marginTop = picture.margin_top,
            .marginRight = picture.margin_right,
            .marginBottom = picture.margin_bottom,
            .scale = picture.scale,
        };
        texture->SetPicture(&taken);
        return 1;
    }

    static int ApiSetTurn(uint64_t number, float turns, float originX, float originY) {
        CSimpleTexture* texture = WidgetTexture(number);

        // What is no number fails the last two.
        if (!texture || !std::isfinite(turns) || !(std::fabs(originX) <= MOST_UNITS) || !(std::fabs(originY) <= MOST_UNITS)) {
            return 0;
        }

        s_isUsed = true;
        // A whole turn is none, and so is what rounds to one.
        const float part = turns - std::floor(turns);
        texture->SetTurn({ part < 1.0f ? part : 0.0f, originX, originY });
        return 1;
    }

    static bool ReadOutside(uint32_t asked, ModernPrograms::InterfaceOutside& outside) {
        using ModernPrograms::InterfaceOutside;

        switch (asked) {
            case EXT_MASK_LAST_PIXEL:
                outside = InterfaceOutside::LastPixel;
                return true;
            case EXT_MASK_REPEATS:
                outside = InterfaceOutside::Repeats;
                return true;
            case EXT_MASK_ALL_SHOWS:
                outside = InterfaceOutside::AllShows;
                return true;
            case EXT_MASK_NOTHING_SHOWS:
                outside = InterfaceOutside::NothingShows;
                return true;
        }

        return false;
    }

    static int ApiSetMasks(uint64_t number, const ext_drawing_mask* masks, uint32_t count) {
        CSimpleTexture* texture = WidgetTexture(number);

        if (!texture || count > EXT_MASKS_MOST || (count && !masks)) {
            return 0;
        }

        std::array<TextureMask, EXT_MASKS_MOST> taken;

        for (uint32_t i = 0; i < count; i++) {
            TextureMask& mask = taken[i];
            mask.texture = WidgetTexture(masks[i].texture);

            if (!mask.texture || mask.texture == texture || !ReadOutside(masks[i].outside_x, mask.across) || !ReadOutside(masks[i].outside_y, mask.down)) {
                return 0;
            }
        }

        s_isUsed = true;
        texture->SetMasks(std::span(taken).first(count));
        return 1;
    }

    static int ApiSetEffect(uint64_t number, const ext_drawing_effect* asked) {
        CSimpleTexture* texture = WidgetTexture(number);

        if (!texture) {
            return 0;
        }

        if (!asked) {
            texture->SetEffect({});
            return 1;
        }

        if (asked->struct_size < sizeof(ext_drawing_effect)) {
            return 0;
        }

        const ext_drawing_effect effect = *asked;
        const std::array parts = { effect.grey, effect.sharp, effect.angle_from, effect.angle_to, effect.angle_soft };
        const std::array widths = { effect.soft_left, effect.soft_top, effect.soft_right, effect.soft_bottom };

        // What is no number fails both.
        if (effect.flags || effect.zero || !std::ranges::all_of(parts, [](float value) { return value >= 0.0f && value <= 1.0f; }) || !std::ranges::all_of(widths, [](float value) { return value >= 0.0f && value <= MOST_UNITS; })) {
            return 0;
        }

        const TextureEffect taken = {
            .grey = effect.grey,
            .sharp = effect.sharp,
            .from = effect.angle_from,
            .to = effect.angle_to,
            .softEnds = effect.angle_soft,
            .softLeft = effect.soft_left,
            .softTop = effect.soft_top,
            .softRight = effect.soft_right,
            .softBottom = effect.soft_bottom,
        };

        if (taken.IsSweep() && texture->m_shape && texture->m_shape->IsSliced()) {
            return 0;
        }

        s_isUsed = true;
        texture->SetEffect(taken);
        return 1;
    }

    static int ApiSetOwnDrawing(uint64_t number, int on) {
        CSimpleFrame* frame = WidgetFrame(number);

        if (!frame || (!frame->IsA(CGCooldown::GetObjectType()) && !frame->IsA(CSimpleStatusBar::GetObjectType()))) {
            return 0;
        }

        s_isUsed = true;
        frame->SetOwnDrawing(on != 0);
        return 1;
    }

    // The levels stay where they are: they are numbers the scripts of the client can have set as well.
    void DrawingForget() {
        StopServing();

        if (!s_isUsed || !CSimpleTop::s_instance) {
            return;
        }

        s_isUsed = false;
        auto& frames = CSimpleTop::s_instance->m_frames;

        for (CSimpleFrame* frame = frames.Head(); frame; frame = frames.Next(frame)) {
            frame->SetClip(0);
            frame->SetOwnDrawing(true);
            frame->m_drawingFlags = 0;

            for (CSimpleRegion* region = frame->m_regions.Head(); region; region = frame->m_regions.Next(region)) {
                region->SetSubLevel(0);

                if (region->IsA(CSimpleTexture::GetObjectType())) {
                    CSimpleTexture* texture = static_cast<CSimpleTexture*>(region);
                    texture->SetPicture(nullptr);
                    texture->SetTurn({});
                    texture->SetMasks({});
                    texture->SetEffect({});
                }
            }
        }
    }

    const ext_drawing_api g_drawing = {
        sizeof(ext_drawing_api),
        EXT_DRAWING_VERSION,
        ApiCan,
        ApiSetClip,
        ApiSetLevel,
        ApiSetSubLevel,
        ApiSetPicture,
        ApiSetTurn,
        ApiSetMasks,
        ApiSetEffect,
        ApiSetOwnDrawing,
    };
}
