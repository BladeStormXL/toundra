#include "engine/blizzard-core/files/SFile2-Core.h"
#include "engine/ui/frames/CSimpleFrame.h"
#include "engine/ui/frames/CSimpleTop.h"
#include "engine/graphics/textures/Texture.h"
#include "engine/ui/regions/CSimpleRegion.h"
#include "engine/ui/regions/CSimpleTexture.h"
#include "engine/ui/regions/TextureShape.h"
#include "game/ecs/Ecs.h"
#include "game/extensions/Common.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

// The table "drawing": how the frames, textures and texts that exist already are cut, ordered, sliced and turned. The
// drawing of the interface does the work, from what is noted here on each of them.

namespace ExtensionTables {
    static_assert(EXT_CLIP_CHILDREN == CSimpleFrame::CLIP_CHILDREN && EXT_CLIP_OWN == CSimpleFrame::CLIP_OWN && EXT_CLIP_MOUSE == CSimpleFrame::CLIP_MOUSE);

    static constexpr int32_t MOST_LEVEL = 10000;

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

        // The two files of the newer interface program are the player's own. Once found they are not looked for again.
        static bool s_hasProgram;

        if (!s_hasProgram) {
            s_hasProgram = SFile::FileExists("Shaders\\Vertex\\dx_6_0\\ui.bls") && SFile::FileExists("Shaders\\Pixel\\dx_6_0\\ui.bls");
        }

        const CSimpleTop* top = CSimpleTop::s_instance;
        const bool isHeld = top && !top->m_allowProtectedActions;
        return (s_hasProgram ? EXT_DRAWING_CAN_PROGRAM : 0) | (isHeld ? EXT_DRAWING_HELD : 0);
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

        if (!texture || !std::isfinite(turns) || !std::isfinite(originX) || !std::isfinite(originY)) {
            return 0;
        }

        s_isUsed = true;
        // A whole turn is none, and so is what rounds to one.
        const float part = turns - std::floor(turns);
        texture->SetTurn({ part < 1.0f ? part : 0.0f, originX, originY });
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
            frame->m_drawingFlags = 0;

            for (CSimpleRegion* region = frame->m_regions.Head(); region; region = frame->m_regions.Next(region)) {
                region->SetSubLevel(0);

                if (region->IsA(CSimpleTexture::GetObjectType())) {
                    CSimpleTexture* texture = static_cast<CSimpleTexture*>(region);
                    texture->SetPicture(nullptr);
                    texture->SetTurn({});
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
    };
}
