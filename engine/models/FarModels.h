#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>
#include "engine/graphics/device/modern-programs/Model.h"
#include "engine/graphics/device/modern-programs/Scene.h"
#include "engine/math/C44Matrix.h"

class CM2Shared;

/**
 * What is drawn of a level of detail of a file for its models that are far (FarModels): its solid and its cut-out batches, as they are at the
 * start of the first sequence, with the bones as the file was made.
 */
struct FarModelParts {
    struct Part {
        ModernPrograms::ModelMaterial material;
        ModernPrograms::ModelState state;
        /// Numbers of ModelData::textures, or NONE.
        std::array<uint16_t, ModernPrograms::MODEL_MAX_PICTURES> textures = { NONE, NONE, NONE, NONE };
        uint32_t firstIndex = 0;
        uint32_t indexCount = 0;
        uint32_t culling = 1;
        bool depthTest = true;
    };

    static constexpr uint16_t NONE = 0xFFFF;

    std::vector<Part> parts;
    /// Of a copy.
    uint32_t triangles = 0;
};

/**
 * Draws many models that stand far away with the programs of the player's files (ModelRenderer.h): each is a file, a place and how much of it is
 * seen, with no CM2Model. Nothing of them moves, gives light or casts a shadow, and what is blended is left out.
 *
 * On the main thread, outside of jobs.
 */
namespace FarModels {

struct Copy {
    /// A level of a file that is Ready (CM2Shared::AskLevel), whose draws are made (CM2Shared::MakeDraws).
    CM2Shared* file = nullptr;
    /// From the axes of the file to the view. It lives until Draw returns.
    const C44Matrix* toView = nullptr;
    /// 0 to 1: what is not whole is seen through a noise.
    float share = 1.0f;
};

struct Counts {
    uint32_t copies = 0;
    uint32_t draws = 0;
    uint64_t triangles = 0;
};

/// How many shares are told apart: copies of one step are drawn at once.
constexpr uint32_t SHARE_STEPS = 16;
/// 1 to SHARE_STEPS: what is seen a little is not left out.
uint32_t StepOf(float share);

/**
 * Whether a file can be drawn whole in the view that is drawn now: its programs, its pictures and its buffers are there. It asks for what is
 * missing. A file it was asked of keeps its buffers for some seconds.
 */
bool IsReady(CM2Shared& file);

/**
 * Draws those whose files IsReady says yes to. The buildings have made their picture of the view ready (BuildingRenderer::Prepare).
 *
 * @param frame   the one the buildings were given
 * @param copies  in any order: they are sorted
 */
Counts Draw(const ModernPrograms::SceneFrame& frame, std::span<Copy> copies);

} // namespace FarModels
