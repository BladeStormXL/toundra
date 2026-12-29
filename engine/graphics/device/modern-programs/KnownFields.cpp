#include "engine/graphics/device/modern-programs/KnownFields.h"

#include <cstring>
#include "engine/graphics/device/modern-programs/FrameBlocks.h"
#include "engine/graphics/device/modern-programs/SceneBlocks.h"
#include "engine/graphics/device/modern-programs/SpirvModule.h"

namespace ModernPrograms {

namespace {

/// The numbers of a row.
constexpr size_t X = 0;
constexpr size_t Y = 4;
constexpr size_t Z = 8;
constexpr size_t W = 12;

struct Place {
    uint32_t blockRegister;
    size_t byteOffset;
    FieldType type;
};

/// What all draws of a picture have alike as a rule, because a setting gives it or because this library never gives another value.
/// The first field is the exception: it follows the batch (how it blends, whether it writes its depth, whether it fades and so comes
/// after the fog over the screen), so a caller compares it for each draw. It is here since it takes the fog in volumes out of every
/// program that does not read it.
///
/// Never what an effect on a model fills, or may fill later: in SurfaceBlock the shares, unread1 to unread3, the colour, the flat
/// colour, alpha.x, fade.y, dither.x, modes.z and modes.w, and the whole block of the glow. Nor any other state of a batch or a place.
/// The blocks are laid alike in every file OffersFields (ProgramList.cpp) names.
constexpr std::array<Place, KNOWN_FIELDS> PLACES = { {
    // Whether the draw reads the fog in volumes: never without its setting, and with it only what the fog over the screen does not reach.
    { PIXEL_SURFACE_REGISTER, offsetof(SurfaceBlock, grid) + W, FieldType::Float },
    // Always 0: nothing here fills it.
    { PIXEL_SURFACE_REGISTER, offsetof(SurfaceBlock, fade) + X, FieldType::Float },
    // The lists of the lamps, by their setting, and by whether a lamp is near.
    { PIXEL_CELLS_REGISTER, offsetof(CellsBlock, on) + X, FieldType::Whole },
    // Light::linear, which a client chooses once.
    { PIXEL_SCENE_REGISTER, offsetof(SceneBlock, lightMode) + Y, FieldType::Float },
    // Always 0: there is no second light from a direction.
    { PIXEL_EXTRA_LIGHT_REGISTER, offsetof(ExtraLightBlock, directionAndStrength) + W, FieldType::Float },
    // Always 0: the sunlight fades around no place.
    { PIXEL_LIGHT_REGISTER, offsetof(LightBlock, fade) + Z, FieldType::Float },
    // Always 0: the edges of the triangles are never darkened.
    { PIXEL_LIGHT_REGISTER, offsetof(LightBlock, edgesAndHighlight) + X, FieldType::Float },
    // How many maps of the sun, by the setting of the shadows.
    { PIXEL_SHADOWS_REGISTER, offsetof(ShadowsBlock, count) + X, FieldType::Whole },
    // Always 0: no map is for the rooms alone.
    { PIXEL_SHADOWS_REGISTER, offsetof(ShadowsBlock, count) + Y, FieldType::Whole },
    // Always 1: what the maps let through is taken whole.
    { PIXEL_SHADOWS_REGISTER, offsetof(ShadowsBlock, strength), FieldType::Float },
    // Whether there are maps of the sun, by the setting of the shadows and by whether there is a sun.
    { PIXEL_SHADOWS_REGISTER, offsetof(ShadowsBlock, mapsOn), FieldType::Whole },
    // Always 0: there are no maps that stay.
    { PIXEL_SHADOWS_REGISTER, offsetof(ShadowsBlock, stayingMapsOn), FieldType::Whole },
} };

constexpr std::array<KnownField, KNOWN_FIELDS> MakeFields() {
    std::array<KnownField, KNOWN_FIELDS> fields;

    for (uint32_t i = 0; i < KNOWN_FIELDS; i++) {
        const uint32_t number = FIRST_FIELD_CONSTANT + 2 * i;
        fields[i] = { PLACES[i].blockRegister, static_cast<uint32_t>(PLACES[i].byteOffset), PLACES[i].type, number, number + 1 };
    }

    return fields;
}

constexpr std::array<KnownField, KNOWN_FIELDS> FIELDS = MakeFields();
constexpr uint32_t WORD_BYTES = sizeof(uint32_t);

/// Calls @p visit with the number of each field that is offered, in their order.
template <typename Visit>
void ForEachOffered(OfferedFields offered, Visit&& visit) {
    for (uint32_t bits = offered.bits & ((1u << KNOWN_FIELDS) - 1); bits != 0; bits &= bits - 1) {
        visit(static_cast<uint32_t>(std::countr_zero(bits)));
    }
}

} // namespace

std::span<const KnownField, KNOWN_FIELDS> KnownFields() {
    return FIELDS;
}

OfferedFields OfferedFieldsOf(std::span<const uint32_t> module) {
    OfferedFields offered;

    Spirv::ForEachInstruction(module, [&](const Spirv::Instruction& i) {
        if (i.op == spv::Op::OpDecorate && i.Count() == 4 && i[2] == Spirv::Word(spv::Decoration::SpecId)) {
            // Both constants of a field are there or none.
            const uint32_t field = (i[3] - FIRST_FIELD_CONSTANT) / 2;
            offered.bits |= i[3] >= FIRST_FIELD_CONSTANT && field < KNOWN_FIELDS ? 1u << field : 0;
        }

        return i.op != spv::Op::OpFunction;
    });

    return offered;
}

bool TakeFieldValues(OfferedFields offered, const FilledBlocks& blocks, FieldValues& values) {
    bool taken = true;
    values = {};

    ForEachOffered(offered, [&](uint32_t i) {
        const std::span<const std::byte> block = blocks[FIELDS[i].blockRegister];

        if (block.size() < FIELDS[i].byteOffset + WORD_BYTES) {
            taken = false;
            return;
        }

        std::memcpy(&values.words[i], block.data() + FIELDS[i].byteOffset, WORD_BYTES);
    });

    return taken;
}

GivenFields GiveFieldValues(OfferedFields offered, const FieldValues& values) {
    GivenFields given;
    given.data[0] = 1;

    ForEachOffered(offered, [&](uint32_t i) {
        given.data[1 + i] = values.words[i];
        given.constants[given.count++] = { FIELDS[i].knownConstant, 0, WORD_BYTES };
        given.constants[given.count++] = { FIELDS[i].valueConstant, (1 + i) * WORD_BYTES, WORD_BYTES };
    });

    return given;
}

} // namespace ModernPrograms
