#include "engine/graphics/device/CGxDevice.h"
#include "engine/graphics/device/InterfaceRenderer.h"
#include "engine/ui/animations/CSimpleAnim.h"
#include "engine/ui/animations/CSimpleAnimGroup.h"
#include "engine/ui/animations/TargetedAnimations.h"
#include "engine/ui/frames/CSimpleFrame.h"
#include "engine/ui/frames/CSimpleRender.h"
#include "engine/ui/frames/CSimpleTop.h"
#include "engine/graphics/textures/Texture.h"
#include "engine/ui/regions/CSimpleRegion.h"
#include "engine/ui/regions/CSimpleTexture.h"
#include "engine/ui/regions/CSimpleTitleRegion.h"
#include "engine/ui/regions/TextureShape.h"
#include "engine/ui/widgets/CSimpleEditBox.h"
#include "engine/ui/widgets/CSimpleHTML.h"
#include "engine/ui/widgets/CSimpleMessageScrollFrame.h"
#include "engine/ui/widgets/CSimpleStatusBar.h"
#include "game/ecs/Ecs.h"
#include "game/extensions/Common.h"
#include "game/ui/action-bars/Cooldown.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <span>

// The table "drawing": how the frames, textures and texts that exist already are cut, ordered, sized, sliced, turned and masked.
// The drawing of the interface does the work, from what is noted here on each of them.

namespace ExtensionTables {
    static_assert(EXT_CLIP_CHILDREN == CSimpleFrame::CLIP_CHILDREN && EXT_CLIP_OWN == CSimpleFrame::CLIP_OWN && EXT_CLIP_MOUSE == CSimpleFrame::CLIP_MOUSE);

    static_assert(EXT_MASKS_MOST == ModernPrograms::MAX_INTERFACE_MASKS);

    static constexpr int32_t MOST_LEVEL = 10000;
    /** For the lengths and the points of a turn a script gives: far off any screen, and far from what a float holds. */
    static constexpr float MOST_UNITS = 10000.0f;

    // Something was set since the DLL came: there may be something to put back when it goes.
    static bool s_isUsed;

    // A region a script would not be allowed to change now either. The interface is told as by the methods of the scripts.
    static bool IsBlocked(CScriptRegion& region) {
        if (region.ProtectedFunctionsAllowed()) {
            return false;
        }

        CSimpleTop::s_instance->NotifyActionBlocked(&region);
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

    static int ApiSetCorners(uint64_t number, const float* offsets) {
        CSimpleTexture* texture = WidgetTexture(number);

        if (!texture) {
            return 0;
        }

        TextureCorners corners;

        if (offsets) {
            const std::span<const float, 2 * std::tuple_size_v<decltype(corners.moved)>> asked(offsets, 2 * corners.moved.size());

            // What is no number fails as well.
            if (!std::ranges::all_of(asked, [](float value) { return std::fabs(value) <= MOST_UNITS; })) {
                return 0;
            }

            for (std::size_t corner = 0; corner < corners.moved.size(); corner++) {
                corners.moved[corner] = C2Vector(asked[2 * corner], asked[2 * corner + 1]);
            }
        }

        s_isUsed = true;
        texture->SetCorners(corners);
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

    static std::optional<AnimatedProperty> ReadProperty(uint32_t asked) {
        switch (asked) {
            case EXT_ANIMATE_ALPHA:
                return AnimatedProperty::Alpha;
            case EXT_ANIMATE_SCALE:
                return AnimatedProperty::Scale;
            case EXT_ANIMATE_MOVE:
                return AnimatedProperty::Move;
            case EXT_ANIMATE_TURN:
                return AnimatedProperty::Turn;
            case EXT_ANIMATE_COORDINATES:
                return AnimatedProperty::Coordinates;
            case EXT_ANIMATE_FRAMES:
                return AnimatedProperty::Frames;
            case EXT_ANIMATE_ANGLES:
                return AnimatedProperty::Angles;
            case EXT_ANIMATE_COLOUR:
                return AnimatedProperty::Colour;
        }

        return std::nullopt;
    }

    // Both ends of a change that goes through numbers. What is no number fails.
    static bool AreEnds(const ext_drawing_animation& asked, AnimatedProperty property) {
        const bool isColour = property == AnimatedProperty::Alpha || property == AnimatedProperty::Colour;
        const float least = isColour ? (asked.flags & EXT_ANIMATION_ADD ? -1.0f : 0.0f) : -MOST_UNITS;
        const float most = isColour ? 1.0f : MOST_UNITS;
        const std::size_t count = property == AnimatedProperty::Colour ? 4 : (property == AnimatedProperty::Alpha || property == AnimatedProperty::Turn ? 1 : 2);
        const auto isIn = [least, most](float value) { return value >= least && value <= most; };
        return std::ranges::all_of(std::span(asked.from).first(count), isIn) && std::ranges::all_of(std::span(asked.to).first(count), isIn);
    }

    static bool IsSheet(const ext_drawing_animation& asked) {
        return asked.columns && asked.rows && asked.frames && asked.frames <= uint64_t(asked.columns) * asked.rows;
    }

    static int ApiSetAnimation(uint64_t number, const ext_drawing_animation* given) {
        CSimpleAnim* animation = WidgetAnimation(number);

        if (!animation) {
            return 0;
        }

        if (!given) {
            TargetedAnimations::GiveBack(*animation);
            return 1;
        }

        if (given->struct_size < sizeof(ext_drawing_animation)) {
            return 0;
        }

        const ext_drawing_animation asked = *given;
        const std::optional<AnimatedProperty> property = ReadProperty(asked.property);
        CScriptRegion* named = asked.target ? WidgetRegion(asked.target) : nullptr;
        CScriptRegion* target = asked.target ? named : animation->GetRegionParent();

        const uint32_t known = property == AnimatedProperty::Alpha ? EXT_ANIMATION_ADD | EXT_ANIMATION_HOLD_START : EXT_ANIMATION_ADD;

        if (!property || !target || !TargetedAnimations::HasProperty(*target, *property) || (asked.flags & ~known)) {
            return 0;
        }

        if (*property == AnimatedProperty::Frames ? !IsSheet(asked) : !AreEnds(asked, *property)) {
            return 0;
        }

        const bool hasOrigin = *property == AnimatedProperty::Scale || *property == AnimatedProperty::Turn;

        if (hasOrigin && (!(std::fabs(asked.origin_x) <= MOST_UNITS) || !(std::fabs(asked.origin_y) <= MOST_UNITS))) {
            return 0;
        }

        if (*property == AnimatedProperty::Angles) {
            const auto* texture = static_cast<const CSimpleTexture*>(target);

            if (texture->m_shape && texture->m_shape->IsSliced()) {
                return 0;
            }
        }

        AnimationChange change;
        change.property = *property;
        change.isAdded = (asked.flags & EXT_ANIMATION_ADD) != 0;
        // An alpha waits at what the target has unless it is asked: it may stand for a fade that is seen before it starts.
        change.isHeldAtStart = change.property != AnimatedProperty::Alpha || (asked.flags & EXT_ANIMATION_HOLD_START);

        if (*property == AnimatedProperty::Frames) {
            change.columns = asked.columns;
            change.rows = asked.rows;
            change.frames = asked.frames;
        } else {
            std::ranges::copy(asked.from, change.from.begin());
            std::ranges::copy(asked.to, change.to.begin());
        }

        if (hasOrigin) {
            change.origin = { asked.origin_x, asked.origin_y };
        }

        s_isUsed = true;
        TargetedAnimations::Change(*animation, change, named);
        return 1;
    }

    static int ApiSetGroupEnd(uint64_t number, uint32_t flags) {
        static_assert(EXT_GROUP_KEEP_ALPHA == TargetedAnimations::KEEP_ALPHA && EXT_GROUP_KEEP_FRAMES == TargetedAnimations::KEEP_FRAMES);
        constexpr uint32_t KNOWN = EXT_GROUP_KEEP_ALPHA | EXT_GROUP_KEEP_FRAMES;
        CSimpleAnimGroup* group = WidgetAnimationGroup(number);

        if (!group || (flags & ~KNOWN)) {
            return 0;
        }

        s_isUsed = true;
        TargetedAnimations::SetGroupEnd(*group, flags);
        return 1;
    }

    // What is no number fails as well.
    static bool IsScale(float scale) {
        constexpr float LEAST_SCALE = 0.01f;
        constexpr float MOST_SCALE = 100.0f;
        return scale >= LEAST_SCALE && scale <= MOST_SCALE;
    }

    // The one an EditBox writes in. It places its cursor and its lines by its own scale.
    static bool IsWrittenIn(const CSimpleRegion& region) {
        CSimpleFrame* frame = region.m_parent;
        return frame && frame->IsA(CSimpleEditBox::GetObjectType()) && static_cast<CSimpleEditBox*>(frame)->m_string == &region;
    }

    // The buttons over the links lie where the texts of the frame were.
    static void PlaceLinks(CSimpleFrame* frame) {
        if (frame && frame->IsA(CSimpleHTML::GetObjectType())) {
            static_cast<CSimpleHTML*>(frame)->m_hyperlinksDirty = 1;
        } else if (frame && frame->IsA(CSimpleMessageScrollFrame::GetObjectType())) {
            static_cast<CSimpleMessageScrollFrame*>(frame)->m_hyperlinksDirty = 1;
        }
    }

    static void SetTextLook(CSimpleFontString& string, const std::optional<TextLook>& look) {
        const TextLook before = string.m_textLook.value_or(TextLook());
        const TextLook after = look.value_or(TextLook());
        string.SetTextLook(look);

        // A fade alone may change at each frame.
        if (before.maxLines != after.maxLines || before.scale != after.scale) {
            PlaceLinks(string.m_parent);
        }
    }

    static int ApiSetText(uint64_t number, const ext_drawing_text* asked) {
        CSimpleRegion* region = WidgetDrawn(number);

        if (!region || !region->IsA(CSimpleFontString::GetObjectType())) {
            return 0;
        }

        CSimpleFontString* string = static_cast<CSimpleFontString*>(region);

        if (!asked) {
            SetTextLook(*string, std::nullopt);
            return 1;
        }

        if (asked->struct_size < sizeof(ext_drawing_text)) {
            return 0;
        }

        constexpr int32_t MOST_LETTERS = 100000;
        const ext_drawing_text text = *asked;
        const bool hasFade = text.fade_start >= 0;

        if (text.flags || !IsScale(text.scale) || text.fade_start < -1 || text.fade_start > MOST_LETTERS || text.fade_length < (hasFade ? 1 : 0) || (text.scale != 1.0f && IsWrittenIn(*string))) {
            return 0;
        }

        s_isUsed = true;
        SetTextLook(*string, TextLook{ .maxLines = text.max_lines, .scale = text.scale, .fadeStart = text.fade_start, .fadeLength = hasFade ? text.fade_length : 0 });
        return 1;
    }

    static int ApiSetLook(uint64_t number, uint32_t flags) {
        static_assert(EXT_LOOK_OWN_ALPHA == CSimpleRegion::OWN_ALPHA);

        if (CSimpleFrame* frame = WidgetFrame(number)) {
            if (flags & ~(EXT_LOOK_OWN_ALPHA | EXT_LOOK_FLAT)) {
                return 0;
            }

            // As a change of its levels, this can cover a protected frame or uncover it.
            const bool isFlat = flags & EXT_LOOK_FLAT;

            if (isFlat != ((frame->m_drawingFlags & CSimpleFrame::FLAT) != 0) && IsBlocked(*frame)) {
                return EXT_DRAWING_BLOCKED;
            }

            s_isUsed = true;
            frame->SetOwnAlpha((flags & EXT_LOOK_OWN_ALPHA) != 0);
            frame->SetFlat(isFlat);
            return 1;
        }

        CSimpleRegion* region = WidgetDrawn(number);

        if (!region || (flags & ~(EXT_LOOK_OWN_ALPHA | EXT_LOOK_WHOLE_PIXELS))) {
            return 0;
        }

        s_isUsed = true;
        region->SetLook((flags & EXT_LOOK_OWN_ALPHA ? CSimpleRegion::OWN_ALPHA : 0) | (flags & EXT_LOOK_WHOLE_PIXELS ? CSimpleRegion::WHOLE_PIXELS : 0));
        return 1;
    }

    static int ApiSetScale(uint64_t number, float scale) {
        CSimpleRegion* region = WidgetDrawn(number);

        if (!region || !IsScale(scale) || (scale != 1.0f && IsWrittenIn(*region))) {
            return 0;
        }

        // The region by itself is protected only when a protected frame is anchored to it.
        if (IsBlocked(*region) || (region->m_parent && IsBlocked(*region->m_parent))) {
            return EXT_DRAWING_BLOCKED;
        }

        s_isUsed = true;
        region->SetOwnScale(scale);
        PlaceLinks(region->m_parent);
        return 1;
    }

    struct GroupStart {
        CSimpleAnimGroup* group;
        float seconds;
        bool isDone;
    };

    static void PlayBody(void* user) {
        GroupStart* start = static_cast<GroupStart*>(user);
        start->isDone = start->group->PlayFrom(start->seconds);
    }

    static int ApiPlayFrom(uint64_t number, float seconds) {
        constexpr float MOST_SECONDS = 86400.0f;
        CSimpleAnimGroup* group = WidgetAnimationGroup(number);

        // What is no number fails as well.
        if (!group || !(seconds >= 0.0f && seconds <= MOST_SECONDS)) {
            return 0;
        }

        GroupStart start = { group, seconds, false };
        GuardScripts(PlayBody, &start);
        return start.isDone;
    }

    // The levels stay where they are, and the alphas that groups have kept: they are numbers the scripts of the client can have set
    // as well.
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
            frame->SetOwnAlpha(false);
            frame->SetFlat(false);
            frame->m_drawingFlags = 0;
            TargetedAnimations::GiveBackGroups(*frame);

            if (frame->m_titleRegion) {
                TargetedAnimations::GiveBackGroups(*frame->m_titleRegion);
            }

            for (CSimpleRegion* region = frame->m_regions.Head(); region; region = frame->m_regions.Next(region)) {
                region->SetSubLevel(0);
                region->SetLook(0);
                region->SetOwnScale(1.0f);
                TargetedAnimations::GiveBackGroups(*region);

                if (region->IsA(CSimpleFontString::GetObjectType())) {
                    static_cast<CSimpleFontString*>(region)->SetTextLook(std::nullopt);
                    PlaceLinks(frame);
                } else if (region->IsA(CSimpleTexture::GetObjectType())) {
                    CSimpleTexture* texture = static_cast<CSimpleTexture*>(region);
                    texture->SetPicture(nullptr);
                    texture->SetTurn({});
                    texture->SetCorners({});
                    texture->SetMasks({});
                    texture->SetEffect({});
                }
            }
        }

        // What still played is put back.
        TargetedAnimations::Update();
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
        ApiSetAnimation,
        ApiSetGroupEnd,
        ApiSetText,
        ApiSetLook,
        ApiSetScale,
        ApiPlayFrom,
        ApiSetCorners,
    };
}
