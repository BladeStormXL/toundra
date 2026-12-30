#include "engine/graphics/device/modern-programs/ModelEffect.h"

#include <algorithm>
#include "engine/graphics/device/modern-programs/ModelParts.h"
#include "engine/graphics/device/modern-programs/SceneBlocks.h"

namespace ModernPrograms {

namespace {

// ---------------------------------------------------------------------------------------------------------------
// The files
// ---------------------------------------------------------------------------------------------------------------

constexpr std::string_view GLOW_CONTAINER = "edgeglow";
constexpr std::string_view GLOW_VERTEX_CONTAINER = "diffuse_t1_env_t1";
constexpr std::string_view LOOK_CONTAINER = "shadowmonk";
constexpr std::string_view COVER_CONTAINER = "procedural";
/// The light over an opaque batch, whose pixel file is numbered as those of the combiners (LitPixelEntry) and whose vertex file as that of the
/// glow. It reads no texture of the batch.
constexpr std::string_view LIGHT_OPAQUE_CONTAINER = "litsphere_additive_opaque";
constexpr std::string_view LIGHT_OPAQUE_VERTEX_CONTAINER = "litsphere_t1";
/// The light over any other batch, which takes its alpha from the textures. Both files are numbered as those of a look.
constexpr std::string_view LIGHT_CONTAINER = "litsphere_additive_transparent";
constexpr std::string_view LIGHT_VERTEX_CONTAINER = "litsphere_transparent";

/// An entry of the pixel files of the glow, of the look and of the light is a sum of these. The programs of the first two know no light, so
/// those that read lamps or a shadow give the same picture for more work.
constexpr uint32_t PIXEL_ALWAYS = 128;
constexpr uint32_t PIXEL_SOFT_EDGE = 4;
constexpr uint32_t PIXEL_NO_FOGS = 8;
/// Of the light alone: BatchLights, and ModelQuality::fullLight off.
constexpr uint32_t PIXEL_LIGHT_CELLS = 1;
constexpr uint32_t PIXEL_SHADOW = 2;
constexpr uint32_t PIXEL_SIMPLE_LIGHT = 256;
/// Times the PictureMix. The glow reads one texture.
constexpr uint32_t PIXEL_MIXES = 32;

/// How many textures of the batch a program of an effect reads.
enum PictureMix : uint32_t {
    MIX_ONE = 0,
    MIX_MULTIPLIED = 1,
    MIX_MULTIPLIED_TWICE = 2,
};

/// The same of the pixel file of the covers: 384 times the first, 96 times the mix, and these.
enum class CoverFamily : uint32_t {
    /// Of a batch whose alpha says nothing: its textures are not read.
    Opaque = 3,
    /// The textures of the batch, cut.
    Textures = 4,
    /// Of a batch with an alpha: the first texture is read for it.
    WithAlpha = 5,
};

constexpr uint32_t COVER_FAMILIES = 384;
constexpr uint32_t COVER_MIXES = 96;
constexpr uint32_t COVER_LAID_OVER = 48;
constexpr uint32_t COVER_PREPASS = 2;
constexpr uint32_t COVER_NO_FOGS = 6;

/// An entry of the vertex files, times COPIES, and which set of coordinates the second texture has.
constexpr uint32_t VERTEX_COPIES = 1;
constexpr uint32_t LOOK_ONE_BONE = 8;
constexpr uint32_t LOOK_FOUR_BONES = 16;
constexpr uint32_t LOOK_SECOND_SET = 48;
/// Of the vertex file of the glow, which has the bones as that of a look.
constexpr uint32_t GLOW_IN_VIEW = 144;
constexpr uint32_t COVER_ONE_BONE = 4;
constexpr uint32_t COVER_FOUR_BONES = 8;
constexpr uint32_t COVER_SECOND_SET = 24;

bool IsCover(ModelEffectPart part) {
    return part == ModelEffectPart::Layer || part == ModelEffectPart::Band || part == ModelEffectPart::CutBatch || part == ModelEffectPart::CutDepth;
}

/// Whether the part is a light that reads no texture of its batch.
bool IsLightOverOpaque(ModelBlend batch, ModelEffectPart part) {
    return part == ModelEffectPart::BodyLight && !LightReadsTextures(batch);
}

bool Multiplies(ModelBlend blend) {
    return blend == ModelBlend::Multiplied || blend == ModelBlend::MultipliedTwice;
}

/// Whether it is in the prepass.
bool IsInDepth(const ModelKind& batch) {
    return batch.blend < ModelBlend::Blended && batch.writesDepth;
}

PictureMix MixOf(const DrawnBatch& drawn) {
    switch (drawn.second) {
        case SecondPicture::Multiplied:
            return MIX_MULTIPLIED;
        case SecondPicture::MultipliedTwice:
            return MIX_MULTIPLIED_TWICE;
        case SecondPicture::Other:
            break;
    }

    // The files have no program for the other ways to combine: the first layer stands for the picture.
    return MIX_ONE;
}

/// Whether the vertex program lays the second texture by the second set.
bool HasSecondSet(const DrawnBatch& drawn) {
    return MixOf(drawn) != MIX_ONE && drawn.secondSet == 1;
}

CoverFamily FamilyOf(ModelEffectPart part, ModelBlend blend) {
    const bool cutsTextures = part == ModelEffectPart::CutBatch || (part == ModelEffectPart::CutDepth && blend == ModelBlend::CutOut);
    return cutsTextures ? CoverFamily::Textures : blend == ModelBlend::Opaque ? CoverFamily::Opaque : CoverFamily::WithAlpha;
}

/// Whether the batch can have the part, whatever the values are.
bool Takes(const ModelKind& batch, const DrawnBatch& drawn, ModelEffectPart part) {
    if (drawn.pictures == 0 || !drawn.isPlain || Multiplies(batch.blend) || batch.motion || batch.prepass) {
        return false;
    }

    switch (part) {
        case ModelEffectPart::Glow:
            return true;
        case ModelEffectPart::BodyLight:
            return batch.vertices != ModelVertices::InView || !LightReadsTextures(batch.blend);
        case ModelEffectPart::CutBatch:
            return batch.vertices != ModelVertices::InView && !IsInDepth(batch);
        case ModelEffectPart::CutDepth:
        case ModelEffectPart::Band:
        case ModelEffectPart::Layer:
            // The program of the layer does not leave out what is clear in the textures: only the depth can.
            return batch.vertices != ModelVertices::InView && IsInDepth(batch);
        case ModelEffectPart::Look:
            break;
    }

    return batch.vertices != ModelVertices::InView;
}

// ---------------------------------------------------------------------------------------------------------------
// The blocks
// ---------------------------------------------------------------------------------------------------------------

/// The rows of the SurfaceBlock that an effect takes for itself.
constexpr size_t FOG_USE_ROW = offsetof(SurfaceBlock, fogUse) / ROW_BYTES;
constexpr size_t EFFECT_ROW = offsetof(SurfaceBlock, shares) / ROW_BYTES;
constexpr size_t COLOUR_ROW = offsetof(SurfaceBlock, colour) / ROW_BYTES;
static_assert(offsetof(SurfaceBlock, unread1) == (EFFECT_ROW + 1) * ROW_BYTES);

/// Pixel stage, register 2, for the programs of a cover.
struct CoverBlock {
    /// x: not 0 for a cut weighed by the share; y: the power of the edge; z: the lay; w not 0: the pictures are read.
    Row use;
    Row factors;
    Row channels;
    /// w: the alpha.
    Row edge;
    /// x not 0: the edge is there; y not 0: the back of the triangles has the normal turned; z: the strength of the edge.
    Row edgeUse;
};

static_assert(sizeof(CoverBlock) == MODEL_COVER_BYTES);

constexpr uint32_t MASK_IMAGE = 3;
constexpr uint32_t SECOND_IMAGE = 4;
constexpr uint32_t THIRD_IMAGE = 17;
constexpr uint32_t THIRD_SAMPLER = 15;

/// The picture of the light, for the images and the samplers: in place of the first texture of the batch, or after those of the batch.
constexpr uint32_t LIGHT_OPAQUE_IMAGE = 0;
constexpr uint32_t LIGHT_IMAGE = 3;

/// 0 to the power 0 is no number.
constexpr float SMALLEST_POWER = 1.0e-6f;

Row Laid(const ModelCoverPicture& picture) {
    return { picture.move.x, picture.move.y, picture.scale.x, picture.scale.y };
}

} // namespace

ModelEffectPlan PlanModelEffects(const ModelKind& batch, const ModelEffects& effects) {
    const DrawnBatch drawn = DescribeDrawnBatch(batch);
    ModelEffectPlan plan;

    if (effects.look && Takes(batch, drawn, ModelEffectPart::Look)) {
        plan.batch = ModelEffectPart::Look;
    }

    const bool isCutWhole = effects.cover && !effects.cover->isLaidOver && Takes(batch, drawn, ModelEffectPart::CutBatch);

    // Nothing says where the holes are of a batch that is cut without a depth: the light would show in them.
    if (effects.light && effects.light->amount > 0.0f && !isCutWhole && Takes(batch, drawn, ModelEffectPart::BodyLight)) {
        plan.added[plan.addedCount++] = ModelEffectPart::BodyLight;
    }

    if (effects.cover && effects.cover->isLaidOver) {
        if (Takes(batch, drawn, ModelEffectPart::Layer)) {
            plan.added[plan.addedCount++] = ModelEffectPart::Layer;
        }
    } else if (effects.cover && Takes(batch, drawn, ModelEffectPart::CutDepth)) {
        plan.depth = ModelEffectPart::CutDepth;
        plan.added[plan.addedCount++] = ModelEffectPart::Band;
    } else if (isCutWhole) {
        plan.batch = ModelEffectPart::CutBatch;
    }

    if (effects.glow && Takes(batch, drawn, ModelEffectPart::Glow)) {
        plan.added[plan.addedCount++] = ModelEffectPart::Glow;
    }

    plan.addedNeedsEqualDepth = plan.addedCount && IsInDepth(batch) && (plan.depth || batch.blend == ModelBlend::CutOut);
    return plan;
}

ModelBlend ModelEffectBlending(ModelEffectPart part, ModelBlend batch) {
    switch (part) {
        case ModelEffectPart::Glow:
        case ModelEffectPart::Band:
        case ModelEffectPart::BodyLight:
            return ModelBlend::Added;
        case ModelEffectPart::Layer:
            return ModelBlend::AddedOver;
        case ModelEffectPart::Look:
        case ModelEffectPart::CutBatch:
        case ModelEffectPart::CutDepth:
            break;
    }

    return batch;
}

bool ChooseModelEffectPrograms(const ModelKind& batch, ModelEffectPart part, ProgramPair& programs) {
    programs = {};

    const DrawnBatch drawn = DescribeDrawnBatch(batch);

    if (!Takes(batch, drawn, part)) {
        return false;
    }

    const bool noFogs = batch.unfogged || !batch.quality.fogs;
    const bool softEdge = batch.blend >= ModelBlend::Blended && batch.softEdge && batch.quality.softEdges;

    if (!IsCover(part)) {
        const uint32_t mix = part == ModelEffectPart::Glow ? MIX_ONE : MixOf(drawn);
        uint32_t entry = PIXEL_ALWAYS + mix * PIXEL_MIXES + (softEdge ? PIXEL_SOFT_EDGE : 0) + (noFogs ? PIXEL_NO_FOGS : 0);
        const uint32_t bones = batch.vertices == ModelVertices::FourBones ? LOOK_FOUR_BONES : batch.vertices == ModelVertices::OneBone ? LOOK_ONE_BONE : 0;

        if (part == ModelEffectPart::Glow) {
            // It names three coordinates and reads the first. This one gives all three from the only set every model has.
            programs.vertex = { GLOW_VERTEX_CONTAINER, VERTEX_COPIES + (batch.vertices == ModelVertices::InView ? GLOW_IN_VIEW : bones), Stage::Vertex };
            programs.pixel = { GLOW_CONTAINER, entry, Stage::Pixel };
            return true;
        }

        if (IsLightOverOpaque(batch.blend, part)) {
            programs.vertex = { LIGHT_OPAQUE_VERTEX_CONTAINER, VERTEX_COPIES + (batch.vertices == ModelVertices::InView ? GLOW_IN_VIEW : bones), Stage::Vertex };
            programs.pixel = { LIGHT_OPAQUE_CONTAINER, LitPixelEntry(batch, true), Stage::Pixel };
            return true;
        }

        const bool isLight = part == ModelEffectPart::BodyLight;

        if (isLight) {
            const BatchLights lights = FindBatchLights(batch);
            entry += (lights.cells ? PIXEL_LIGHT_CELLS : 0) + (lights.shadow ? PIXEL_SHADOW : 0) + (batch.quality.fullLight ? 0 : PIXEL_SIMPLE_LIGHT);
        }

        programs.vertex = { isLight ? LIGHT_VERTEX_CONTAINER : LOOK_CONTAINER, VERTEX_COPIES + bones + (HasSecondSet(drawn) ? LOOK_SECOND_SET : 0), Stage::Vertex };
        programs.pixel = { isLight ? LIGHT_CONTAINER : LOOK_CONTAINER, entry, Stage::Pixel };
        return true;
    }

    const CoverFamily family = FamilyOf(part, batch.blend);
    // The others read the first texture at most, for its alpha.
    const uint32_t mix = family == CoverFamily::Textures ? MixOf(drawn) : MIX_ONE;
    uint32_t entry = static_cast<uint32_t>(family) * COVER_FAMILIES + mix * COVER_MIXES;
    entry += part == ModelEffectPart::Layer ? COVER_LAID_OVER : 0;
    entry += part == ModelEffectPart::CutDepth ? COVER_PREPASS : noFogs ? COVER_NO_FOGS : 0;

    const uint32_t bones = batch.vertices == ModelVertices::FourBones ? COVER_FOUR_BONES : batch.vertices == ModelVertices::OneBone ? COVER_ONE_BONE : 0;
    programs.vertex = { COVER_CONTAINER, VERTEX_COPIES + bones + (mix != MIX_ONE && HasSecondSet(drawn) ? COVER_SECOND_SET : 0), Stage::Vertex };
    programs.pixel = { COVER_CONTAINER, entry, Stage::Pixel };
    return true;
}

uint32_t ListModelEffectInputs(const ModelKind& batch, ModelEffectPart part, std::array<ModelVertexData, MODEL_MAX_VERTEX_INPUTS>& inputs) {
    ProgramPair programs;

    if (!ChooseModelEffectPrograms(batch, part, programs)) {
        return 0;
    }

    const DrawnBatch drawn = DescribeDrawnBatch(batch);
    uint32_t count = 0;
    inputs[count++] = ModelVertexData::Place;

    if (batch.vertices == ModelVertices::OneBone || batch.vertices == ModelVertices::FourBones) {
        inputs[count++] = ModelVertexData::Weights;
        inputs[count++] = ModelVertexData::Bones;
    }

    inputs[count++] = ModelVertexData::Normal;
    const bool isLightOverOpaque = IsLightOverOpaque(batch.blend, part);
    inputs[count++] = drawn.firstSet == 1 && !isLightOverOpaque ? ModelVertexData::Coordinates2 : ModelVertexData::Coordinates1;

    // The others name both sets always.
    if (part != ModelEffectPart::Glow && !isLightOverOpaque) {
        inputs[count++] = ModelVertexData::Coordinates2;
    }

    return count;
}

bool HasOwnPlaces(const ModelKind& batch, ModelEffectPart part) {
    return IsCover(part) || (DescribeDrawnBatch(batch).firstSet == 1 && !IsLightOverOpaque(batch.blend, part));
}

bool FillModelEffectSurface(const SceneFrame& frame, const ModelMaterial& material, const ModelState& state, const ModelQuality& quality, std::span<const ModelPlacement> copies, const ModelEffects& effects, const ModelEffectDraw& draw, std::span<std::byte> to) {
    const bool isThere = IsCover(draw.part) ? effects.cover.has_value() : draw.part == ModelEffectPart::Glow ? effects.glow.has_value() : draw.part == ModelEffectPart::Look ? effects.look.has_value() : effects.light.has_value();

    if (!isThere || !FillModelSurface(frame, material, state, quality, copies, to)) {
        return false;
    }

    constexpr size_t MODES_AT = offsetof(SurfaceBlock, modes.x);

    switch (draw.part) {
        case ModelEffectPart::Glow: {
            const ModelEdgeGlow& glow = *effects.glow;
            WriteRow(WithW(glow.colour, std::max(glow.power, SMALLEST_POWER)), EFFECT_ROW, to);
            // The program knows the batch by the number of its blend: 0 takes no alpha of the texture, and 4 leaves out what is dark.
            WriteRow({ glow.isInside ? SWITCH_ON : 0.0f, glow.strength, static_cast<float>(material.blend), draw.isTwoSided ? SWITCH_ON : 0.0f }, EFFECT_ROW + 1, to);
            break;
        }

        case ModelEffectPart::Look:
            WriteRow(WithW(effects.look->middle, effects.look->middleStrength), EFFECT_ROW, to);
            WriteRow(WithW(effects.look->edge, effects.look->edgeStrength), EFFECT_ROW + 1, to);
            return true;

        case ModelEffectPart::BodyLight:
            // The opacity of the batch comes with the vertices.
            WriteRow(WithW(effects.light->colour, 0.0f), EFFECT_ROW, to);
            WriteRow({ 1.0f, effects.light->amount, 0.0f, 0.0f }, COLOUR_ROW, to);

            // The first picture is the ball then: it is laid by the normal, also where the batch has a reflection there.
            if (IsLightOverOpaque(material.blend, draw.part)) {
                Give(0.0f, to.subspan(offsetof(SurfaceBlock, alpha.y)));
            }

            break;

        case ModelEffectPart::Layer:
        case ModelEffectPart::Band:
        case ModelEffectPart::CutBatch:
        case ModelEffectPart::CutDepth: {
            const ModelCover& cover = *effects.cover;
            WriteRow({ cover.share, cover.ramp, cover.pictures[0].move.x, cover.pictures[0].move.y }, EFFECT_ROW, to);
            // The first two are a second move of the mask, which nothing gives.
            WriteRow({ 0.0f, 0.0f, cover.pictures[0].scale.x, cover.pictures[0].scale.y }, EFFECT_ROW + 1, to);
            WriteRow(Laid(cover.pictures[1]), EFFECT_ROW + 2, to);
            WriteRow(Laid(cover.pictures[2]), EFFECT_ROW + 3, to);
            break;
        }
    }

    // What follows is of the blending, which is that of the batch for what stands in its place.
    if (draw.part == ModelEffectPart::CutBatch || draw.part == ModelEffectPart::CutDepth) {
        return true;
    }

    if (draw.part == ModelEffectPart::Layer) {
        // The program multiplies its colour by its alpha itself, and the alpha of its vertices fades the alpha alone.
        Give(ALPHA_ONE, to.subspan(MODES_AT));
        WriteRow({ FOG_TIMES_ALPHA, 0.0f, 0.0f, 0.0f }, FOG_USE_ROW, to);
        WriteRow({ state.alpha, 1.0f, 0.0f, 0.0f }, COLOUR_ROW, to);
    } else {
        Give(AlphaMode(ModelBlend::Added), to.subspan(MODES_AT));
        WriteRow({ FOG_DARKENS, 0.0f, 0.0f, 0.0f }, FOG_USE_ROW, to);
    }

    return true;
}

bool FillModelEffectPlaces(const ModelKind& batch, const ModelState& state, const ModelEffects& effects, const ModelEffectDraw& draw, std::span<std::byte> to) {
    if (to.size() < sizeof(PlacesStart) || (IsCover(draw.part) && !effects.cover)) {
        return false;
    }

    if (DescribeDrawnBatch(batch).firstSet == 1) {
        // The program moves the first texture by its first transform, and the batch by its second one.
        const ModelTextureTransform& transform = state.transforms[1];
        constexpr size_t FIRST_SET_ROW = offsetof(PlacesStart, firstSet) / ROW_BYTES;
        WriteRow({ transform.rowU.x, transform.rowU.y, 0.0f, transform.move.x }, FIRST_SET_ROW, to);
        WriteRow({ transform.rowV.x, transform.rowV.y, 0.0f, transform.move.y }, FIRST_SET_ROW + 1, to);
    }

    if (!IsCover(draw.part)) {
        return true;
    }

    const float lay = static_cast<float>(std::min(effects.cover->lay, MODEL_COVER_LAYS - 1));
    WriteRow({ state.inRoom ? 1.0f : 0.0f, 0.0f, lay, draw.toAttachment ? SWITCH_ON : 0.0f }, offsetof(PlacesStart, room) / ROW_BYTES, to);

    if (draw.toAttachment) {
        static_assert(sizeof(ModelBone) == sizeof(PlacesStart::toAttachment));
        Give(*draw.toAttachment, to.subspan(offsetof(PlacesStart, toAttachment)));
    }

    return true;
}

bool FillModelCover(const ModelCover& cover, const ModelEffectDraw& draw, std::span<std::byte> to) {
    CoverBlock block;
    const auto channel = [&](uint32_t i) { return static_cast<float>(std::min<uint32_t>(cover.channels[i], 3)); };

    block.use = { 0.0f, std::max(cover.edgePower, cover.hasEdge ? SMALLEST_POWER : 0.0f), static_cast<float>(std::min(cover.lay, MODEL_COVER_LAYS - 1)), SWITCH_ON };
    block.factors = { cover.factors[0], cover.factors[1], cover.factors[2], cover.factors[3] };
    block.channels = { channel(0), channel(1), channel(2), channel(3) };
    block.edge = WithW(cover.edgeColour, cover.edgeAlpha);
    block.edgeUse = { cover.hasEdge ? SWITCH_ON : 0.0f, draw.isTwoSided ? SWITCH_ON : 0.0f, cover.edgeStrength, 0.0f };
    return Give(block, to);
}

bool FillModelEffectPixelRecord(const SceneFrame& frame, const ModelMaterial& material, const ModelQuality& quality, const ModelPixelBlocks& blocks, const ModelEffectDraw& draw, std::span<std::byte> to) {
    if (!FillModelPixelRecord(frame, material, quality, blocks, to)) {
        return false;
    }

    if (draw.part == ModelEffectPart::BodyLight) {
        if (draw.pictures[0] == MODEL_NO_PICTURE) {
            return false;
        }

        const uint32_t place = LightReadsTextures(material.blend) ? LIGHT_IMAGE : LIGHT_OPAQUE_IMAGE;
        Give(draw.pictures[0], to.subspan(offsetof(Record, images) + place * sizeof(uint32_t)));
        Give(PictureSampler(frame, true, true), to.subspan(offsetof(Record, samplers) + place * sizeof(uint32_t)));
        return true;
    }

    if (!IsCover(draw.part)) {
        return true;
    }

    constexpr std::array<uint32_t, MODEL_COVER_PICTURES> IMAGES = { MASK_IMAGE, SECOND_IMAGE, THIRD_IMAGE };
    constexpr std::array<uint32_t, MODEL_COVER_PICTURES> SAMPLERS = { MASK_IMAGE, SECOND_IMAGE, THIRD_SAMPLER };
    const uint32_t sampler = PictureSampler(frame, false, false);

    for (uint32_t i = 0; i < MODEL_COVER_PICTURES; i++) {
        const uint32_t image = draw.pictures[i] == MODEL_NO_PICTURE ? frame.white : draw.pictures[i];
        Give(image, to.subspan(offsetof(Record, images) + IMAGES[i] * sizeof(uint32_t)));
        Give(sampler, to.subspan(offsetof(Record, samplers) + SAMPLERS[i] * sizeof(uint32_t)));
    }

    return true;
}

} // namespace ModernPrograms
