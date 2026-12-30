#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include "engine/graphics/device/modern-programs/ModelEffect.h"

struct HTEXTURE__;

/**
 * What spells put on the surface of a model now, for who draws it: the values of this frame, whole.
 *
 * Who makes a record writes it once a frame, before the scene prepares its passes, and leaves it as it is and where it is until the
 * picture was given to the card. So what is drawn may hold a pointer to it for a frame, and two draws may be told apart by it.
 */
struct SurfaceEffects {
    /// Two of the numbers of ModelCover::lay: the first and the second coordinates of the vertices, each moved as the batch moves them.
    static constexpr uint32_t LAID_BY_FIRST_SET = 7;
    static constexpr uint32_t LAID_BY_SECOND_SET = 8;

    ModernPrograms::ModelEffects values;
    /// That of the light over the body, a ball. Without it the light is not drawn.
    std::shared_ptr<HTEXTURE__> lightPicture;
    /// Those of the cover: the mask, then the two others. Null for one its rows do not name.
    std::array<std::shared_ptr<HTEXTURE__>, ModernPrograms::MODEL_COVER_PICTURES> pictures;
    /// The attachment of the model the cover is laid from, below 0 for none: then ModelEffectDraw::toAttachment is null.
    int32_t attachment = -1;

    /// The draws made for them in a frame, by ModernPrograms::ModelEffectPart.
    using Draws = std::array<uint32_t, ModernPrograms::MODEL_EFFECT_PARTS>;

    /// Those of the last frame that was drawn whole.
    static Draws LastDraws();
};
