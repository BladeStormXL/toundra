#include "engine/models/ModelFilePrograms.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <tuple>
#include <unordered_map>
#include <vector>
#include "engine/base/Jobs.h"
#include "engine/graphics/SurfaceEffects.h"
#include "engine/graphics/device/CGxDevice.h"
#include "engine/graphics/device/ModelRenderer.h"
#include "engine/graphics/device/WorldRenderer.h"
#include "engine/graphics/textures/Texture.h"
#include "engine/math/C44Matrix.h"
#include "engine/models/M2Cache.h"
#include "engine/models/M2Light.h"
#include "engine/models/M2Model.h"
#include "engine/models/M2Scene.h"
#include "engine/models/M2Shared.h"
#include "engine/models/ModelDraws.h"
#include "engine/models/ModelGeometry.h"
#include "engine/models/ModelStockShaders.h"

namespace Modern = ModernPrograms;

/** What a batch of a file asks of the programs, whatever model shows it. */
struct ModelFileBatch {
    static constexpr uint16_t NONE = 0xFFFF;

    /// The shape of a flat sheet that is laid on what is behind it and follows one bone: `bone`. Null for every other batch, and for a sheet
    /// that can never be laid: ChooseDecals says what becomes of it.
    std::unique_ptr<Modern::DecalShape> decal;
    /// Whether it is a sheet, and what is known of it then.
    bool isSheet = false;
    ModelFilePrograms::Sheet sheet;
    /// It is one by ModelBatch::F_PROJECTED_TEXTURE, and the programs of the game can project it where DrawDecals does not lay it.
    bool isProjectedByGame = false;
    /// It is one by that flag, and they cannot.
    bool isProjectedByNone = false;
    /// What Decide said of it for the last frame its file was asked for in. Kept without a shape.
    ModelFilePrograms::DecalUse decalUse = ModelFilePrograms::DecalUse::Kept;

    /// Without its pictures.
    Modern::ModelMaterial material;
    Modern::ModelVertices vertices = Modern::ModelVertices::OneBone;
    /// The vertices name the bones that move them. If not all follow one: `bone`.
    bool namesBones = false;
    /// The only matrix a copy gives when the vertices name none: a bone of the model.
    uint16_t bone = 0;
    /// How many bones a vertex of its section names, 4 at most, and whether none of them moves.
    uint8_t influences = 0;
    bool isStill = true;
    /// Its vertices have second coordinates: files hold them for all, and one point, zero, where a section has none.
    bool hasSecondSet = false;
    /// Its programs take the light of the first copy of a draw for all of them.
    bool lightIsOfDraw = false;
    /// Numbers of ModelData::textures, textureTransforms and textureWeights, or NONE: the textures in the order of the batch, the
    /// transform of each of the two matrices of the programs, and the weights of the first three textures.
    std::array<uint16_t, Modern::MODEL_MAX_PICTURES> textures = { NONE, NONE, NONE, NONE };
    std::array<uint16_t, 2> transforms = { NONE, NONE };
    std::array<uint16_t, 3> weights = { NONE, NONE, NONE };
    /// Of the pass `surfacePass`: its place among the surfaces, for the models that have the textures of the file.
    uint32_t surfacePass = 0;
    uint32_t surface = 0;
};

/** What Decide found of a file for the models of the world and of its sky, or for those of the windows: neither hears of the other. */
struct ModelFileAnswer {
    /// The frame what its models are drawn with when they fade was asked for in, and ModelRenderer::TargetsNumber then.
    int32_t fadedFrame = -1;
    uint64_t fadedTargets = 0;
    /// The frame `kind` and `words` were asked in, and whether it was for a sky.
    int32_t frame = -1;
    bool isOfSky = false;
    /// ModelRenderer::HasWorldTargets and TargetsNumber then. An answer for other targets says nothing of those of the world.
    bool isOfWorldTargets = false;
    uint64_t targets = 0;
    ModelRenderer::Kind kind = ModelRenderer::Kind::Never;
    bool hasWords = false;
    /// One for each of ModelData::textures, for the models that have the textures of the file.
    std::vector<uint32_t> words;
    /// The first frame of those in a row in which a model of the file was left for later, or -1; and whether the log has it.
    int32_t lateSince = -1;
    bool saidLate = false;
};

/** The same for all batches that are drawn of a file: ModelDraws::drawn. */
struct ModelFileSurfaces {
    std::vector<ModelFileBatch> batches;
    /// What the batches ask was read: FillFile. Nothing below but isStock and hasLeftOut is good before.
    bool isFilled = false;
    /// It has batches the programs of the game have nothing for.
    bool hasLeftOut = false;
    /// Decide took the last model of the file it was asked for in the world.
    bool wasTaken = false;
    /// It has batches with a decalUse of Drawn.
    bool drawsDecals = false;
    /// It has batches to draw, and the bones they follow.
    bool isDrawn = false;
    /// A file of the stock client: a batch has the number of an effect the client made for it.
    bool isStock = false;
    /// A texture is given by the game, so two models may have two.
    bool hasGivenTextures = false;
    ModelFileAnswer ofWorld;
    ModelFileAnswer ofWindows;
    /// Of the pass `runPass`: the last run of its models.
    uint32_t runPass = 0;
    uint32_t run = 0;
    /// The log has why its models are not drawn this way.
    bool saidRefused = false;

    ModelFileAnswer& AnswerFor(bool isWindow) { return isWindow ? this->ofWindows : this->ofWorld; }
};

namespace {

/** What a list of elements is prepared for. */
enum class PassOf : uint8_t {
    Colours,
    /// The depth and the normals before the colours.
    Depths,
    /// The sheets that are laid on what is behind them.
    Decals,
    /// The colours in another view than that of the scene.
    Beside,
};

/** How the vertices of a draw reach their place. */
struct Skinning {
    Modern::ModelVertices vertices = Modern::ModelVertices::OneBone;
    bool namesBones = false;
    uint16_t bone = 0;
    /// ModelFileBatch::hasSecondSet of all that is drawn.
    bool hasSecondSet = false;
};

struct Part {
    /// The place of its first element in the order, and how many it goes over.
    uint32_t place = 0;
    uint32_t places = 0;
    CM2Shared* shared = nullptr;
    uint32_t batch = 0;
    bool isJoined = false;
    /// It is drawn with the batch of this place for an effect on it: before the batch for its depth, and after it for the rest.
    bool isExtra = false;
};

/** What effects make of the draws of an element. */
struct EffectPlan {
    const SurfaceEffects* effects = nullptr;
    /// In place of the programs of the batch.
    std::optional<Modern::ModelEffectPart> batch;
    /// The depth of a cut is drawn first.
    bool drawsDepth = false;
    /// After the batch, in this order.
    std::array<Modern::ModelEffectPart, Modern::MODEL_MAX_ADDED_PARTS> added = {};
    uint32_t addedCount = 0;
    /// ModelPart::equalDepth of what is added. That of the batch is drawsDepth.
    bool addedEqualDepth = false;
    /// What is added lights all copies of a draw as the first one.
    bool lightIsOfDraw = false;
};

ModelFilePrograms::Source s_source;

struct Sky {
    Modern::SkyView view;
    float alpha = 1.0f;
};

/// Of the SkyScope there is.
std::optional<Sky> s_sky;
bool s_enabled = true;
bool s_fails = false;
/// So many frames in a row left for later, and the log names what a file waits for.
constexpr int32_t LATE_FRAMES = 300;
/// Frames after which what fades is asked for again: other programs may be needed since, for another quality.
constexpr int32_t ASK_FADED_EVERY = 120;
/// The frame the renderer was last told the quality of.
int32_t s_qualityFrame = -1;
int32_t s_lateFrame = -1;
uint32_t s_late = 0;

uint32_t s_pass;
Modern::SceneFrame s_frame;
/// Of the pass: from what is relative to the camera to the view of the scene.
C44Matrix s_toView;
/// Of the pass: Source::lampBearer.
const CM2Model* s_lampBearer = nullptr;
/// The pass is one of a window.
bool s_inWindow = false;
std::vector<ModelViewSurface> s_surfaces;
std::vector<Modern::ModelState> s_states;
std::vector<Modern::ModelPlacement> s_places;
std::vector<const C44Matrix*> s_bones;
std::vector<const CM2Model*> s_models;
std::vector<ModelRun> s_runs;
std::vector<ModelPart> s_parts;
std::vector<Part> s_drawn;
/// ModelState::toAttachment of the pass.
std::deque<Modern::ModelBone> s_toAttachments;
/// ModelState::effects of the pass, for batches whose pictures are not laid as the record of the effects says.
std::deque<Modern::ModelEffects> s_laidOtherwise;
/// Of a pass beside the scene: from what is drawn to the view of the scene.
std::optional<C44Matrix> s_fromBeside;
/// The draws made for effects in the frame `s_frameOfEffects`, and in the one before it.
SurfaceEffects::Draws s_effectDraws = {};
SurfaceEffects::Draws s_effectDrawsBefore = {};
int32_t s_frameOfEffects = -1;
/// The lights that are not the one of the frame, and what each lighting of the pass gives: null for that of the frame.
std::deque<Modern::Light> s_ownLights;
std::unordered_map<const CM2Lighting*, const Modern::Light*> s_lightOfLighting;
ModelFilePrograms::Counts s_counts;
/// The passes of the frame `s_frameOfCounts` before the last one.
ModelFilePrograms::Counts s_countsBefore;
int32_t s_frameOfCounts = -1;
/// Of all passes of windows in the frame `s_frameOfWindows`.
ModelFilePrograms::Counts s_countsOfWindows;
int32_t s_frameOfWindows = -1;
/// See LateInWindows.
uint32_t s_lateInWindows = 0;
/// The fogs of the lightings of the pass, in a window.
std::vector<Modern::Fog> s_windowFogs;
/// The point lights of the lightings of the pass, in a window, each once, and what stands for them.
std::vector<const CM2Light*> s_windowLights;
std::vector<Modern::Lamp> s_windowLamps;
uint32_t s_cursor;
/// The place in the order after the last draw.
uint32_t s_drawnUpTo;
/// The models AddDecals was given in the frame `s_decalFrame` whose files draw decals, all of one scene.
std::vector<CM2Model*> s_decalModels;
const CM2Scene* s_decalScene = nullptr;
int32_t s_decalFrame = -1;
/// How many draws DrawDecals made in that frame.
uint32_t s_decalDraws = 0;
/// The elements DrawDecals and DrawBeside make by themselves, and their order.
std::vector<M2Element> s_ownElements;
std::vector<uint32_t> s_ownOrder;

bool IsWindow(const CM2Scene& scene) {
    return scene.m_isWindow && !s_sky;
}

bool Applies(const CM2Scene& scene) {
    return s_sky || scene.m_isWindow || s_source.applies(scene);
}

/// The counts of the windows, from nothing in a new frame.
ModelFilePrograms::Counts& CountsOfWindows() {
    if (s_frameOfWindows != g_theGxDevicePtr->m_frameCount) {
        s_frameOfWindows = g_theGxDevicePtr->m_frameCount;
        s_countsOfWindows = {};
    }

    return s_countsOfWindows;
}

/// Of the pass.
ModelFilePrograms::Counts& CountsOfPass() {
    return s_inWindow ? CountsOfWindows() : s_counts;
}

/// Has s_effectDraws count for a frame.
void OpenEffectCounts(int32_t frame) {
    if (s_frameOfEffects != frame) {
        s_effectDrawsBefore = s_frameOfEffects == frame - 1 ? s_effectDraws : SurfaceEffects::Draws();
        s_effectDraws = {};
        s_frameOfEffects = frame;
    }
}

bool TakesStockFiles() {
    return s_sky || (s_source.stockToo && s_source.stockToo());
}

Modern::Vector3 Values(const C3Vector& value) {
    return { value.x, value.y, value.z };
}

/// Whether nothing moves a bone in the space of the model: neither keys, nor the game, nor the camera, on it and on those it hangs from.
bool IsStill(const ModelBones& bones, uint32_t bone) {
    while (bone < bones.Count()) {
        if (bones.flags[bone] & ModelBones::F_MOVES_WITHOUT_KEYS) {
            return false;
        }

        bone = bones.parent[bone];
    }

    return true;
}

/**
 * The sheet of a section of a file.
 *
 * @param[out] fit  why there is none, when a box cannot stand for it or cannot have its textures
 */
std::unique_ptr<Modern::DecalShape> MakeDecal(const ModelSection& section, const Modern::ModelMaterial& material, std::span<const ModelVertex> vertices, ModelFilePrograms::SheetFit& fit) {
    using Fit = ModelFilePrograms::SheetFit;
    const size_t first = std::min<size_t>(section.firstVertex, vertices.size());
    std::vector<Modern::DecalVertex> sheet;

    for (const ModelVertex& vertex : vertices.subspan(first, std::min<size_t>(section.vertexCount, vertices.size() - first))) {
        sheet.push_back({ Values(vertex.position), Values(vertex.normal), { { { vertex.texCoords[0].x, vertex.texCoords[0].y }, { vertex.texCoords[1].x, vertex.texCoords[1].y } } } });
    }

    auto shape = std::make_unique<Modern::DecalShape>();
    fit = !Modern::MakeDecalShape(sheet, *shape) ? Fit::Uneven : Modern::CanLayDecal(*shape, material) ? Fit::Fits : Fit::Shader;
    return fit == Fit::Fits ? std::move(shape) : nullptr;
}

bool HasSecondSet(const ModelSection& section, std::span<const ModelVertex> vertices) {
    const size_t first = std::min<size_t>(section.firstVertex, vertices.size());
    const std::span<const ModelVertex> own = vertices.subspan(first, std::min<size_t>(section.vertexCount, vertices.size() - first));
    return std::ranges::any_of(own, [&own](const ModelVertex& vertex) { return vertex.texCoords[1].x != own[0].texCoords[1].x || vertex.texCoords[1].y != own[0].texCoords[1].y; });
}

ModelFileBatch MakeBatch(const ModelData& data, const ModelSkin& skin, const ModelDrawnBatches& drawn, const ModelDrawnBatch& drawnBatch, std::span<const ModelVertex> vertices, bool followsOtherBones) {
    const ModelBatch& batch = drawnBatch.batch;
    const ModelSection& section = skin.sections[batch.section];
    const std::span<const ModelTextureStage> stages = drawn.Stages(batch);
    ModelFileBatch made;
    made.material = ModelFilePrograms::MaterialOf(data, drawn, drawnBatch);
    Modern::ModelMaterial& material = made.material;

    for (uint32_t i = 0; i < std::min<size_t>(stages.size(), Modern::MODEL_MAX_PICTURES); i++) {
        made.textures[i] = stages[i].texture < data.textures.size() ? stages[i].texture : ModelFileBatch::NONE;
    }

    for (uint32_t i = 0; i < std::min<size_t>(stages.size(), made.weights.size()); i++) {
        made.weights[i] = stages[i].weight < data.textureWeights.size() ? stages[i].weight : ModelFileBatch::NONE;
    }

    // The bones of its vertices, and whether any of them moves.
    const ModelBones& bones = data.skeleton->bones;
    const uint32_t influences = std::min<uint32_t>(section.boneInfluences, 4);
    bool isStill = !followsOtherBones;
    uint32_t followed = 1;

    if (!influences) {
        isStill &= IsStill(bones, section.bone);
        made.bone = section.bone;
    } else {
        std::array<bool, 256> seen = {};
        followed = 0;
        const size_t first = std::min<size_t>(section.firstVertex, vertices.size());

        for (const ModelVertex& vertex : vertices.subspan(first, std::min<size_t>(section.vertexCount, vertices.size() - first))) {
            for (uint32_t i = 0; i < influences; i++) {
                if (!seen[vertex.bones[i]] && (vertex.weights[i] || influences == 1)) {
                    seen[vertex.bones[i]] = true;
                    followed++;
                    isStill &= IsStill(bones, vertex.bones[i]);
                    made.bone = vertex.bones[i];
                }
            }
        }
    }

    made.hasSecondSet = HasSecondSet(section, vertices);

    // What stands still follows one matrix, which is that of the model: the one of any bone that does not move.
    made.influences = static_cast<uint8_t>(influences);
    made.isStill = isStill;
    made.namesBones = !isStill && influences;
    made.vertices = made.namesBones && influences > 1 ? Modern::ModelVertices::FourBones : Modern::ModelVertices::OneBone;

    if (made.bone >= std::max<uint32_t>(bones.Count(), 1)) {
        made.bone = 0;
    }

    if (batch.IsSheet()) {
        if (isStill || followed == 1) {
            made.decal = MakeDecal(section, material, vertices, made.sheet.fit);
        } else {
            made.sheet.fit = ModelFilePrograms::SheetFit::SeveralBones;
        }
    }

    const Modern::ModelKind kind = Modern::MakeModelKind(material, made.vertices, {}, {});
    made.isSheet = batch.IsSheet();
    made.sheet.isWholeFlat = Modern::ModelPictureCount(kind) >= stages.size();
    made.lightIsOfDraw = Modern::ModelLightIsOfDraw(kind);
    const std::array<uint32_t, 2> moved = Modern::ModelMovedPictures(kind);

    for (uint32_t i = 0; i < moved.size(); i++) {
        if (moved[i] < stages.size() && stages[moved[i]].transform < data.textureTransforms.size()) {
            made.transforms[i] = stages[moved[i]].transform;
        }
    }

    return made;
}

/**
 * How the vertices of the batches of a file reach their place when a model draws them at once, from the first to the last. A batch
 * alone goes as MakeBatch says. Several stand still when all of them do; else their vertices name their bones, as many as those of
 * the batch that names the most, unless all follow the same one.
 */
Skinning SkinningOf(const ModelFileSurfaces& file, uint32_t first, uint32_t last) {
    const ModelFileBatch& start = file.batches[first];
    bool isStill = true;
    bool followsOne = true;
    bool hasSecondSet = true;
    uint32_t influences = 0;

    for (uint32_t i = first; i <= std::min<size_t>(last, file.batches.size() - 1); i++) {
        const ModelFileBatch& batch = file.batches[i];
        isStill &= batch.isStill;
        followsOne &= !batch.influences && batch.bone == start.bone;
        hasSecondSet &= batch.hasSecondSet;
        influences = std::max<uint32_t>(influences, batch.influences);
    }

    Skinning skinning;
    skinning.bone = start.bone;
    skinning.hasSecondSet = hasSecondSet;
    skinning.namesBones = !isStill && !followsOne;
    skinning.vertices = skinning.namesBones && influences > 1 ? Modern::ModelVertices::FourBones : Modern::ModelVertices::OneBone;
    return skinning;
}

/// Of what an element draws: one batch of the file, or those its model joined.
Skinning SkinningOf(const ModelFileSurfaces& file, const CM2Model& model, uint32_t index) {
    if (model.m_optGeo && index < model.m_optGeo->m_batchRanges.size()) {
        const M2BatchRange& range = model.m_optGeo->m_batchRanges[index];
        return SkinningOf(file, range.m_first, range.m_last);
    }

    const uint32_t number = model.GetDrawnPart(index);
    return SkinningOf(file, number, number);
}

/// What is known of a file without reading its vertices, made the first time.
ModelFileSurfaces& FindFile(CM2Shared& shared) {
    if (!shared.m_fileSurfaces) {
        const ModelDraws& draws = shared.GetDraws();
        auto surfaces = std::make_shared<ModelFileSurfaces>();
        surfaces->isStock = std::ranges::any_of(draws.drawn.batches, [](const ModelDrawnBatch& batch) { return (batch.batch.flags & ModelBatch::F_STOCK_EFFECT) != 0; });
        surfaces->hasLeftOut = std::ranges::find(draws.leftOut, true) != draws.leftOut.end();
        shared.m_fileSurfaces = std::move(surfaces);
    }

    return *shared.m_fileSurfaces;
}

/// What the batches of a file ask, the first time: it reads every vertex, so only for a file these programs may draw.
void FillFile(CM2Shared& shared, ModelFileSurfaces& file) {
    if (file.isFilled) {
        return;
    }

    const ModelData& data = shared.Model();
    const ModelDraws& draws = shared.GetDraws();
    const ModelDrawnBatches& drawn = draws.drawn;
    file.isFilled = true;
    // A skeleton with more bones than a draw holds matrices stays with the programs of the game.
    file.isDrawn = !drawn.batches.empty() && data.skeleton && ModelRenderer::MostCopies(std::max<uint32_t>(data.skeleton->bones.Count(), 1)) != 0;

    if (file.isDrawn) {
        const std::span<const ModelVertex> vertices = shared.GetGeometry()->Vertices();

        for (size_t i = 0; i < drawn.batches.size(); i++) {
            const ModelDrawnBatch& batch = drawn.batches[i];
            ModelFileBatch& made = file.batches.emplace_back(MakeBatch(data, *shared.GetSkin(), drawn, batch, vertices, shared.m_followsOtherBones));
            const bool isProjected = made.isSheet && batch.batch.flags & ModelBatch::F_PROJECTED_TEXTURE;
            made.isProjectedByGame = isProjected && draws.effects[i];
            made.isProjectedByNone = isProjected && !draws.effects[i];
        }

        file.hasGivenTextures = std::ranges::any_of(data.textures, [](const ModelTexture& texture) { return texture.kind != 0; });
    }
}

/**
 * The words of the textures of a model, 0 for one it has nothing for.
 *
 * @param[out] missing  the first one that is on its way, when there is one
 * @return false while one of them is on its way
 */
bool FindWords(WorldRenderer& world, const CM2Model& model, std::vector<uint32_t>& words, uint32_t* missing = nullptr) {
    const size_t count = model.m_shared->Model().textures.size();
    words.assign(count, 0);

    for (size_t i = 0; i < count; i++) {
        if (!model.m_textures[i]) {
            continue;
        }

        CGxTex* const texture = TextureGetGxTex(model.m_textures[i], 0, nullptr);
        words[i] = texture ? world.TextureWord(texture) : 0;

        if (!(words[i] & GXVK_TEXTURE_NUMBER_MASK)) {
            if (missing) {
                *missing = static_cast<uint32_t>(i);
            }

            return false;
        }
    }

    return true;
}

Modern::ModelTextureTransform TransformOf(const C44Matrix& matrix) {
    return { { matrix.a0, matrix.b0 }, { matrix.a1, matrix.b1 }, { matrix.d0, matrix.d1 } };
}

Modern::Matrix Values(const C44Matrix& matrix) {
    Modern::Matrix values;
    std::copy_n(&matrix.a0, values.m.size(), values.m.begin());
    return values;
}

/// The fog of a lighting in a window: the older fog, a straight line raised to a power, of one colour.
Modern::Fog WindowFogOf(const CM2Lighting& lighting) {
    Modern::Fog fog;
    fog.older = true;
    fog.olderPower = lighting.m_fogDensity;
    fog.start = lighting.m_fogStart;
    fog.end = lighting.m_fogEnd;
    fog.nearColour = fog.farColour = fog.lowNearColour = fog.lowFarColour = Values(lighting.m_fogColor);
    return fog;
}

/// The number of the fog of a lighting for the state of a batch, in a window.
uint32_t FindWindowFog(const CM2Lighting& lighting) {
    // The first place is the frame's own, the last two are for what multiplies, and those need one free before them.
    constexpr size_t MOST_FOGS = Modern::MAX_FOGS - 4;
    const Modern::Fog fog = WindowFogOf(lighting);
    const auto isSame = [&](const Modern::Fog& other) {
        const Modern::Vector3& a = fog.nearColour;
        const Modern::Vector3& b = other.nearColour;
        return fog.olderPower == other.olderPower && fog.start == other.start && fog.end == other.end && a.x == b.x && a.y == b.y && a.z == b.z;
    };
    auto found = std::ranges::find_if(s_windowFogs, isSame);

    if (found == s_windowFogs.end()) {
        if (s_windowFogs.size() < MOST_FOGS) {
            s_windowFogs.push_back(fog);
            s_frame.groupFogs = s_windowFogs;
        }

        found = s_windowFogs.end() - 1;
    }

    return Modern::GroupFog(s_frame, static_cast<uint32_t>(found - s_windowFogs.begin()));
}

/// @param alpha  how much of the batch is seen
Modern::ModelState MakeState(const M2Element& element, const ModelFileBatch& batch, float alpha) {
    const CM2Model& model = *element.m_model;
    const ModelData& data = model.m_shared->Model();
    Modern::ModelState state;

    // Whole for what is blended: that has its part of a change of level in its alpha.
    if (batch.material.blend <= Modern::ModelBlend::CutOut) {
        state.drawnShare = element.LevelShare();
    }

    C3Vector colour = model.m_diffuseColor;

    if (element.m_batch->color < data.colors.size()) {
        const C3Vector& own = model.m_colors[element.m_batch->color].m_colorTrack.m_currentValue;
        colour = C3Vector(colour.x * own.x, colour.y * own.y, colour.z * own.z);
    }

    // What is not blended fades as a whole (ModelPart::shown): its holes stay as they are.
    state.alpha = batch.material.blend > Modern::ModelBlend::CutOut ? alpha : 1.0f;

    // What is added whole is not faded by the alpha.
    if (batch.material.blend == Modern::ModelBlend::AddedWhole || batch.material.blend == Modern::ModelBlend::AddedOver) {
        colour = colour * alpha;
    }

    state.colour = Values(colour);

    for (uint32_t i = 0; i < batch.weights.size(); i++) {
        if (batch.weights[i] != ModelFileBatch::NONE) {
            state.weights[i] = model.m_textureWeights[batch.weights[i]].m_currentValue;
        }
    }

    for (uint32_t i = 0; i < batch.transforms.size(); i++) {
        if (batch.transforms[i] != ModelFileBatch::NONE) {
            state.transforms[i] = TransformOf(model.m_textureMatrices[batch.transforms[i]]);
        }
    }

    // No shadow of the sun in a room, nor on a material that takes none.
    const CM2Lighting& lighting = *model.m_currentLighting;
    state.inRoom = (lighting.m_flags & CM2Lighting::INTERIOR) || (data.materials[element.m_batch->material].flags & ModelFileMaterial::F_NO_SHADOW_RECEIVE);

    // The fogs of the rooms, as the walls of such a room have them. Without any the room has those of the view.
    if (s_inWindow) {
        if (ModelFilePrograms::HasWindowFog(lighting)) {
            state.fogCount = 1;
            state.fogs[0] = FindWindowFog(lighting);
        }
    } else if (lighting.m_hasRoomFog) {
        state.fogCount = static_cast<uint32_t>(std::min(s_frame.groupFogs.size(), state.fogs.size()));

        for (uint32_t i = 0; i < state.fogCount; i++) {
            state.fogs[i] = Modern::GroupFog(s_frame, i);
        }
    }

    return state;
}

/// What a batch asks of the programs in a window: its edges have no depth of the view there to fade against.
Modern::ModelMaterial WindowMaterial(const Modern::ModelMaterial& material) {
    Modern::ModelMaterial ofWindow = material;
    ofWindow.softEdge = false;
    return ofWindow;
}

/// What a batch of a sky asks of the programs, by how much of it is seen: a batch that hides what is behind it is blended to fade.
Modern::ModelMaterial SkyMaterial(const Modern::ModelMaterial& material, float alpha) {
    return Modern::MakeSkyBoxMaterial(material, alpha >= CM2Model::WHOLE_ALPHA ? 1.0f : alpha);
}

/// How much of an element of a sky is seen by its own keys, without the fade of the whole sky.
float OwnAlpha(const M2Element& element) {
    return std::clamp(element.m_alpha / s_sky->alpha, 0.0f, 1.0f);
}

/// The state of an element of a sky. What fades by its own keys fades as a sky does, but for what multiplies: its keys are for its programs.
Modern::ModelState MakeSkyState(const M2Element& element, const ModelFileBatch& batch) {
    const bool isSolid = batch.material.blend <= Modern::ModelBlend::CutOut;
    const float own = OwnAlpha(element);
    return Modern::MakeSkyBoxState(MakeState(element, batch, own), batch.material.blend, isSolid ? own * s_sky->alpha : s_sky->alpha);
}

/// Whether a batch that is not blended can fade by the card: its depth first, then its colours. It asks for what is missing.
bool CanFade(ModelRenderer& renderer, const Modern::ModelMaterial& material, const Skinning& skinning) {
    const auto find = [&](ModelCover cover) {
        return s_inWindow ? renderer.FindWindowKind(WindowMaterial(material), skinning.vertices, skinning.namesBones, cover, renderer.TargetsNumber()) : renderer.FindKind(material, skinning.vertices, skinning.namesBones, cover);
    };
    const ModelRenderer::Kind depth = find(ModelCover::DepthOnly);
    const ModelRenderer::Kind colours = find(ModelCover::Faded);
    s_lateInWindows += s_inWindow && (depth == ModelRenderer::Kind::Later || colours == ModelRenderer::Kind::Later);
    return depth == ModelRenderer::Kind::Ready && colours == ModelRenderer::Kind::Ready;
}

/**
 * How an element covers what is behind it. What is blended fades by its state. So does, by the share of its pixels, what cannot be faded
 * by the card yet: it is seen through a noise for as long.
 *
 * @param pass  the one before the colours takes nothing that fades, and beside the scene nothing gives a depth of its own first: nothing is
 *              asked for in either
 */
ModelCover CoverOf(ModelRenderer& renderer, const M2Element& element, const ModelFileBatch& batch, const Skinning& skinning, PassOf pass, Modern::ModelState& state) {
    if (batch.material.blend > Modern::ModelBlend::CutOut || element.m_alpha >= CM2Model::WHOLE_ALPHA) {
        return ModelCover::Whole;
    }

    if (pass == PassOf::Beside || (pass != PassOf::Depths && !CanFade(renderer, batch.material, skinning))) {
        state.drawnShare *= std::clamp(element.m_alpha, 0.0f, 1.0f);
        return ModelCover::Whole;
    }

    return element.m_flags & M2Element::FLAGS::DEPTH_ONLY ? ModelCover::DepthOnly : ModelCover::Faded;
}

bool AreEqual(const Modern::ModelState& a, const Modern::ModelState& b) {
    const auto same = [](const Modern::ModelTextureTransform& a, const Modern::ModelTextureTransform& b) {
        return a.rowU.x == b.rowU.x && a.rowU.y == b.rowU.y && a.rowV.x == b.rowV.x && a.rowV.y == b.rowV.y && a.move.x == b.move.x && a.move.y == b.move.y;
    };
    return a.colour.x == b.colour.x && a.colour.y == b.colour.y && a.colour.z == b.colour.z && a.alpha == b.alpha && a.weights == b.weights && same(a.transforms[0], b.transforms[0])
        && same(a.transforms[1], b.transforms[1]) && a.inRoom == b.inRoom && a.drawnShare == b.drawnShare && a.fogCount == b.fogCount && a.fogs == b.fogs && a.fogShare == b.fogShare && a.effects == b.effects
        && a.toAttachment == b.toAttachment;
}

bool AreEqual(const Modern::Vector3& a, const Modern::Vector3& b) {
    return a.x == b.x && a.y == b.y && a.z == b.z;
}

/// Of two lights made from the one of the frame.
bool AreEqual(const Modern::Light& a, const Modern::Light& b) {
    return AreEqual(a.sunDirection, b.sunDirection) && AreEqual(a.sunColour, b.sunColour) && AreEqual(a.skyAmbient, b.skyAmbient) && AreEqual(a.horizonAmbient, b.horizonAmbient) && AreEqual(a.groundAmbient, b.groundAmbient);
}

/// An ambient colour of the frame for one side, as it is when the colour of the sky becomes another.
Modern::Vector3 AsideOf(const Modern::Vector3& side, const Modern::Vector3& sky, const C3Vector& own) {
    const auto share = [](float side, float sky, float own) { return sky > 0.0f ? side / sky * own : own; };
    return { share(side.x, sky.x, own.x), share(side.y, sky.y, own.y), share(side.z, sky.z, own.z) };
}

/// The way of the sun of a lighting in the view.
Modern::Vector3 SunWay(const CM2Lighting& lighting, const C44Matrix& view) {
    const C3Vector& way = lighting.m_sunDir;
    return { view.a0 * way.x + view.a1 * way.y + view.a2 * way.z, view.b0 * way.x + view.b1 * way.y + view.b2 * way.z, view.c0 * way.x + view.c1 * way.y + view.c2 * way.z };
}

/// The light of a model in a room or in a window, or of one outside where it is that of its own lighting. Null: that of the frame.
const Modern::Light* FindLight(const CM2Lighting& lighting) {
    // Nothing in a sky stands in a room or near a lamp.
    if (s_sky) {
        return nullptr;
    }

    const bool inRoom = (lighting.m_flags & CM2Lighting::INTERIOR) != 0;

    if (!s_inWindow && !inRoom && !(s_source.ownLight && s_source.ownLight())) {
        return nullptr;
    }

    const auto [found, isNew] = s_lightOfLighting.try_emplace(&lighting, nullptr);

    if (!isNew) {
        return found->second;
    }

    Modern::Light light = s_frame.frame.light;
    light.sunColour = Values(lighting.m_sunDiffuse);
    // It has its own way.
    light.sunDirection = SunWay(lighting, s_toView);

    if (s_inWindow) {
        // Its ambient light too.
        light = ModelFilePrograms::WindowLight(lighting, s_toView);
    } else if (inRoom) {
        light.skyAmbient = light.horizonAmbient = light.groundAmbient = Values(lighting.m_sunAmbient);
    } else {
        light.horizonAmbient = AsideOf(light.horizonAmbient, light.skyAmbient, lighting.m_sunAmbient);
        light.groundAmbient = AsideOf(light.groundAmbient, light.skyAmbient, lighting.m_sunAmbient);
        light.skyAmbient = Values(lighting.m_sunAmbient);

        if (s_source.fitLight) {
            s_source.fitLight(light);
        }
    }

    // Most models outside have the same light: one for all of them, so that they can go in one draw.
    if (s_ownLights.empty() || !AreEqual(s_ownLights.back(), light)) {
        s_ownLights.push_back(light);
    }

    found->second = &s_ownLights.back();
    return found->second;
}

uint32_t FindSurface(WorldRenderer& world, const M2Element& element, ModelFileSurfaces& file, uint32_t number) {
    ModelFileBatch& batch = file.batches[number];
    const bool isOfFile = !file.hasGivenTextures;

    // In a sky the material goes with how much of it is seen.
    if (isOfFile && !s_sky && batch.surfacePass == s_pass) {
        return batch.surface;
    }

    static std::vector<uint32_t> s_words;
    const std::vector<uint32_t>* words = &file.AnswerFor(s_inWindow).words;

    if (!isOfFile) {
        FindWords(world, *element.m_model, s_words);
        words = &s_words;
    }

    ModelViewSurface& surface = s_surfaces.emplace_back();
    surface.material = s_sky ? SkyMaterial(batch.material, element.m_alpha) : s_inWindow ? WindowMaterial(batch.material) : batch.material;

    for (uint32_t i = 0; i < batch.textures.size(); i++) {
        surface.textures[i] = batch.textures[i] < words->size() ? (*words)[batch.textures[i]] : 0;
    }

    batch.surfacePass = s_pass;
    batch.surface = static_cast<uint32_t>(s_surfaces.size() - 1);
    return batch.surface;
}

/// The words of the pictures of a cover, 0 for one its rows do not name. False while one of them is on its way.
bool FindCoverWords(WorldRenderer& world, const SurfaceEffects& effects, std::array<uint32_t, Modern::MODEL_COVER_PICTURES>& words) {
    for (size_t i = 0; i < words.size(); i++) {
        CGxTex* const texture = effects.pictures[i] ? TextureGetGxTex(effects.pictures[i].get(), 0, nullptr) : nullptr;
        words[i] = texture ? world.TextureWord(texture) : 0;

        if (effects.pictures[i] && !(words[i] & GXVK_TEXTURE_NUMBER_MASK)) {
            return false;
        }
    }

    return true;
}

/// The word of the picture of the light over a body, 0 while it is on its way or when it cannot be read.
uint32_t FindLightWord(WorldRenderer& world, const SurfaceEffects& effects) {
    CGxTex* const texture = effects.lightPicture ? TextureGetGxTex(effects.lightPicture.get(), 0, nullptr) : nullptr;
    const uint32_t word = texture ? world.TextureWord(texture) : 0;
    return word & GXVK_TEXTURE_NUMBER_MASK ? word : 0;
}

bool IsOfCover(Modern::ModelEffectPart part) {
    return part != Modern::ModelEffectPart::Glow && part != Modern::ModelEffectPart::Look && part != Modern::ModelEffectPart::BodyLight;
}

/// What the programs are asked for a part of an effect on a batch.
Modern::ModelMaterial EffectMaterial(const Modern::ModelMaterial& material, Modern::ModelEffectPart part, bool isTwoSided) {
    Modern::ModelMaterial ofPart = s_inWindow ? WindowMaterial(material) : material;
    ofPart.effect = part;
    ofPart.isTwoSided = isTwoSided;
    return ofPart;
}

/// The surface of a part of an effect on a batch that has the surface `ofBatch`.
uint32_t AddEffectSurface(WorldRenderer& world, uint32_t ofBatch, Modern::ModelEffectPart part, const SurfaceEffects& effects, bool isTwoSided) {
    ModelViewSurface surface = s_surfaces[ofBatch];
    surface.material.effect = part;
    surface.material.isTwoSided = isTwoSided;

    if (IsOfCover(part)) {
        std::array<uint32_t, Modern::MODEL_COVER_PICTURES> words;
        FindCoverWords(world, effects, words);
        std::ranges::copy(words, surface.textures.begin() + Modern::MODEL_MAX_PICTURES);
    } else if (part == Modern::ModelEffectPart::BodyLight) {
        surface.textures[Modern::MODEL_MAX_PICTURES] = FindLightWord(world, effects);
    }

    s_surfaces.push_back(surface);
    return static_cast<uint32_t>(s_surfaces.size() - 1);
}

/**
 * What the effects on a model make of the draws of one of its batches. It asks for what is missing: until all of it is there the batch
 * is drawn as without them, so that no part of an effect shows alone. The light over a body is one part: without its picture or one of its
 * programs it is left out, and the others are drawn.
 *
 * The pass before the colours takes the depth of a cut and nothing else, and only when the colours will be drawn cut too.
 */
std::optional<EffectPlan> PlanEffects(WorldRenderer& world, ModelRenderer& renderer, const SurfaceEffects& effects, const ModelFileBatch& batch, const Skinning& skinning, bool isTwoSided, ModelCover cover, PassOf pass, float drawnShare) {
    Modern::ModelEffectPlan plan = Modern::PlanModelEffects(Modern::MakeModelKind(batch.material, skinning.vertices, {}, {}), effects.values);

    const auto leaveOut = [&](Modern::ModelEffectPart part) {
        const auto last = std::remove(plan.added.begin(), plan.added.begin() + plan.addedCount, part);
        plan.addedCount = static_cast<uint32_t>(last - plan.added.begin());
    };

    if (drawnShare < 1.0f) {
        // The depth of a cut knows nothing of the noise a batch comes and goes by: it is whole for that time.
        if (plan.depth) {
            leaveOut(Modern::ModelEffectPart::Band);
            plan.depth.reset();
        }

        // Nor does what is added know it: it shows where the batch wrote its depth.
        plan.addedNeedsEqualDepth = batch.material.writesDepth && batch.material.blend <= Modern::ModelBlend::CutOut;
    }

    const auto kindOf = [&](Modern::ModelEffectPart part, ModelCover how) {
        const Modern::ModelMaterial material = EffectMaterial(batch.material, part, isTwoSided);
        return pass == PassOf::Depths ? renderer.FindWorldKind(material, skinning.vertices, skinning.namesBones)
            : s_inWindow ? renderer.FindWindowKind(material, skinning.vertices, skinning.namesBones, how, renderer.TargetsNumber())
                         : renderer.FindKind(material, skinning.vertices, skinning.namesBones, how);
    };

    bool lightIsOfDraw = false;

    if (std::ranges::count(std::span(plan.added).first(plan.addedCount), Modern::ModelEffectPart::BodyLight)) {
        if (!FindLightWord(world, effects) || kindOf(Modern::ModelEffectPart::BodyLight, ModelCover::Whole) != ModelRenderer::Kind::Ready) {
            leaveOut(Modern::ModelEffectPart::BodyLight);
        } else {
            lightIsOfDraw = Modern::ModelLightIsOfDraw(Modern::MakeModelKind(EffectMaterial(batch.material, Modern::ModelEffectPart::BodyLight, isTwoSided), skinning.vertices, {}, {}));
        }
    }

    const std::span<const Modern::ModelEffectPart> added(plan.added.data(), plan.addedCount);
    const bool isOfCover = plan.depth || (plan.batch && IsOfCover(*plan.batch)) || std::ranges::any_of(added, IsOfCover);
    std::array<uint32_t, Modern::MODEL_COVER_PICTURES> words;

    if ((!plan.depth && !plan.batch && added.empty()) || (pass == PassOf::Depths && !plan.depth) || (isOfCover && !FindCoverWords(world, effects, words))) {
        return std::nullopt;
    }

    bool isReady = true;
    const auto ask = [&](Modern::ModelEffectPart part, ModelCover how) { isReady &= kindOf(part, how) == ModelRenderer::Kind::Ready; };

    if (plan.depth) {
        ask(*plan.depth, ModelCover::DepthOnly);

        // Where the depth was written whole before, the holes would show nothing but the batch.
        if (!s_inWindow && pass != PassOf::Beside && s_source.prepass && s_source.prepass()) {
            isReady &= renderer.FindDepthKind(EffectMaterial(batch.material, *plan.depth, isTwoSided), skinning.vertices, skinning.namesBones) == ModelRenderer::Kind::Ready;
        }
    }

    if (plan.batch) {
        ask(*plan.batch, cover == ModelCover::DepthOnly ? ModelCover::Whole : cover);
    }

    for (const Modern::ModelEffectPart part : added) {
        ask(part, ModelCover::Whole);
    }

    if (!isReady) {
        return std::nullopt;
    }

    if (pass == PassOf::Depths || cover == ModelCover::DepthOnly) {
        return EffectPlan{ .effects = &effects, .batch = plan.depth };
    }

    return EffectPlan{ &effects, plan.batch, plan.depth.has_value(), plan.added, plan.addedCount, plan.addedNeedsEqualDepth, lightIsOfDraw };
}

/// What leads from the places the bones of a pass give to the space of an attachment. One the model does not have is that of its first bone.
const Modern::ModelBone* FindToAttachment(const CM2Model& model, int32_t attachment) {
    if (attachment < 0) {
        return nullptr;
    }

    const SkeletonData& skeleton = *model.m_shared->Model().skeleton;
    const uint16_t number = skeleton.FindAttachment(static_cast<uint32_t>(attachment));
    C44Matrix place = *model.m_boneMatrices;

    if (number != SkeletonData::NONE) {
        place = model.m_boneMatrices[skeleton.attachments[number].bone];
        place.Translate(skeleton.attachments[number].position);
    }

    const float scale = std::sqrt(place.a0 * place.a0 + place.a1 * place.a1 + place.a2 * place.a2);

    if (scale <= 0.0f) {
        return nullptr;
    }

    const C44Matrix back = place.AffineInverse(scale);
    const C44Matrix whole = s_fromBeside ? *s_fromBeside * back : back;
    s_toAttachments.push_back({ { whole.a0, whole.b0, whole.c0, whole.d0, whole.a1, whole.b1, whole.c1, whole.d1, whole.a2, whole.b2, whole.c2, whole.d2 } });
    return &s_toAttachments.back();
}

/**
 * The effects on a batch, whose cover may be laid by the second coordinates of the vertices. The newer characters have none but on a few
 * parts: laid by zeros, the mask of a cut is one point, and the whole body goes at once. Chosen: the first coordinates stand for them.
 */
const Modern::ModelEffects& EffectsOn(const Modern::ModelEffects& effects, const Skinning& skinning) {
    if (!effects.cover || effects.cover->lay != SurfaceEffects::LAID_BY_SECOND_SET || skinning.hasSecondSet) {
        return effects;
    }

    Modern::ModelEffects& laid = s_laidOtherwise.emplace_back(effects);
    laid.cover->lay = SurfaceEffects::LAID_BY_FIRST_SET;
    return laid;
}

/// Notes the point lights of a lighting for the lamps of the window: all that is drawn in the pass has all of them.
void NotePointLights(const CM2Lighting& lighting, std::vector<const CM2Light*>& lights) {
    for (const CM2Light* light : std::span(lighting.m_lights, lighting.m_lightCount)) {
        if (std::ranges::find(lights, light) == lights.end()) {
            lights.push_back(light);
        }
    }
}

/**
 * The lamps of the models of a window. Their programs weaken a lamp by one over 0.7 of the distance and 0.03 of its square, what every light of a
 * model has (CM2Light), and add it to the rest as it is shown: a light is one lamp, in its own colour. They read no end of it.
 */
void MakeWindowLamps(std::span<const CM2Light* const> lights, const C44Matrix& toView, std::vector<Modern::Lamp>& lamps) {
    if (lights.empty()) {
        return;
    }

    const C44Matrix toGround = toView.AffineInverse();

    for (const CM2Light* light : lights) {
        const Modern::Vector3 colour = Values(light->m_dirColor);

        if (!AreEqual(colour, Modern::Vector3())) {
            Modern::Lamp& lamp = lamps.emplace_back();
            lamp.place = Values(light->m_viewPos * toGround);
            lamp.colour = colour;
        }
    }
}

/// The lamps of the particles of a window, whose programs are those of the world: they add up linear light, and a lamp has an end.
void MakeEffectLamps(std::span<const CM2Light* const> lights, const C44Matrix& toView, std::vector<Modern::Lamp>& lamps) {
    if (lights.empty() || !s_source.addLamps) {
        return;
    }

    const C44Matrix toGround = toView.AffineInverse();

    for (const CM2Light* light : lights) {
        s_source.addLamps(*light, light->m_viewPos * toGround, lamps);
    }
}

bool BearsLamp(const CM2Model& model) {
    const CM2Model* hanging = s_lampBearer ? &model : nullptr;

    while (hanging && hanging != s_lampBearer) {
        hanging = hanging->m_attachParent;
    }

    return hanging != nullptr;
}

/// Has the copies of the last run be those of the run of the same file before it, when they are the same.
void ShareRun(ModelFileSurfaces& file) {
    const uint32_t last = static_cast<uint32_t>(s_runs.size() - 1);
    const ModelRun& run = s_runs[last];

    if (file.runPass == s_pass) {
        const ModelRun& before = s_runs[file.run];
        const bool isSame = before.copyCount == run.copyCount && before.bonesOfCopy == run.bonesOfCopy && std::equal(s_bones.begin() + before.firstCopy, s_bones.begin() + before.firstCopy + before.copyCount, s_bones.begin() + run.firstCopy)
            && std::equal(s_models.begin() + before.firstCopy, s_models.begin() + before.firstCopy + before.copyCount, s_models.begin() + run.firstCopy);

        if (isSame) {
            s_places.resize(run.firstCopy);
            s_bones.resize(run.firstCopy);
            s_models.resize(run.firstCopy);
            s_runs.pop_back();

            // Those of effects on it too.
            for (size_t part = s_parts.size(); part-- > 0 && s_parts[part].run == last;) {
                s_parts[part].run = file.run;
            }

            return;
        }
    }

    file.runPass = s_pass;
    file.run = last;
}

/**
 * Has the log say, once a file, why a model with batches the programs of the game leave out stays with them.
 *
 * @param isOfFile  false for a reason that is not of the file: it is then said once for all
 */
void SayRefused(const CM2Model& model, ModelFileSurfaces& file, bool isOfFile, const char* why) {
    static bool s_saidForAll = false;
    bool& said = isOfFile ? file.saidRefused : s_saidForAll;

    if (!said && file.hasLeftOut) {
        said = true;
        CGxDevice::Log("Model: %s is drawn by the programs of the game, without the batches they have nothing for: %s", model.m_shared->m_fileName, why);
    }
}

/// Has the log say, once for each of the two reasons, that a stock model stays with the programs of the game for a batch that has no
/// number among the newer files. A batch of a newer file is not told here.
void SayStockRefused(const CM2Model& model, const Modern::ModelMaterial& material, uint32_t number) {
    static std::array<bool, 2> s_said = {};
    const ModelBatch& batch = model.m_shared->GetDraws().drawn.batches[number].batch;
    const bool isMerged = material.shader == SHADER_OF_MERGED;

    if (batch.flags & ModelBatch::F_STOCK_EFFECT && !s_said[isMerged]) {
        s_said[isMerged] = true;
        CGxDevice::Log("Model: %s is drawn by the programs of the game, the first of its kind: its batch %u, of effect 0x%04X with %u textures and blend %u, %s", model.m_shared->m_fileName, number,
            batch.effect, material.textureCount, static_cast<uint32_t>(material.blend), isMerged ? "is drawn by the one before it" : "has no program among those of the player's files");
    }
}

/// The frames in which a pass could not draw all it was given, and the last of them.
struct ShortFrames {
    int32_t count = 0;
    int32_t last = -1;
};

ShortFrames s_shortOfWorld;
ShortFrames s_shortOfWindows;

/**
 * Counts a frame in which the marked elements of a pass were not all drawn this way, and has the log say why once there were
 * LATE_FRAMES of them: the programs of the game draw what they can of these elements meanwhile, which is not all.
 *
 * @param parts   the draws of the pass, and what became of them; null when the frame of the view could not be made
 */
void NoteShort(uint32_t parts, const ModelCounts* counts) {
    const int32_t frame = g_theGxDevicePtr->m_frameCount;
    ShortFrames& frames = s_inWindow ? s_shortOfWindows : s_shortOfWorld;
    const char* const place = s_inWindow ? " of a window" : "";

    if (frames.last == frame) {
        return;
    }

    frames.last = frame;

    if (++frames.count != LATE_FRAMES) {
        return;
    }

    if (!counts) {
        CGxDevice::Log("Model: in %d frames the frame of the view%s was not ready for the programs of the player's files: the programs of the game draw what they can of the models that were taken", LATE_FRAMES, place);
    } else {
        CGxDevice::Log("Model: in %d frames a pass%s was not drawn whole by the programs of the player's files, now %u of %u draws: %u wait for programs, %u are refused, %u are not ready", LATE_FRAMES, place, counts->drawn, parts,
            counts->loading, counts->refused, counts->notReady);
    }
}

/**
 * Has the last part be drawn as its effects say, with the depth of a cut before it.
 *
 * @param surface     that of its batch
 * @param alpha       how much of the batch is seen
 * @param[out] added  what is drawn after it, once its run is whole
 */
void AddEffectParts(WorldRenderer& world, const EffectPlan& effect, uint32_t surface, bool isTwoSided, float alpha, std::vector<ModelPart>& added) {
    ModelPart part = s_parts.back();
    const Part drawn = s_drawn.back();
    const auto surfaceOf = [&](Modern::ModelEffectPart which) { return AddEffectSurface(world, surface, which, *effect.effects, isTwoSided); };

    for (uint32_t i = 0; i < effect.addedCount; i++) {
        ModelPart& over = added.emplace_back(part);
        over.surface = surfaceOf(effect.added[i]);
        over.equalDepth = effect.addedEqualDepth;
        over.writesDepth = false;
        over.cover = ModelCover::Whole;
        over.shown = 1.0f;

        // It is blended, so it fades by its state, after the fog over the screen as the batch does.
        if (part.cover == ModelCover::Faded) {
            if (!i) {
                Modern::ModelState faded = s_states[part.state];
                faded.alpha = alpha;
                faded.afterScreenFog = true;
                s_states.push_back(faded);
            }

            over.state = static_cast<uint32_t>(s_states.size() - 1);
        }
    }

    if (effect.drawsDepth) {
        ModelPart& depth = s_parts.back();
        depth.surface = surfaceOf(Modern::ModelEffectPart::CutDepth);
        depth.cover = ModelCover::DepthOnly;
        depth.shown = 1.0f;
        s_drawn.back().isExtra = true;
        s_parts.push_back(part);
        s_drawn.push_back(drawn);
    }

    ModelPart& batch = s_parts.back();
    batch.equalDepth = effect.drawsDepth;
    batch.surface = effect.batch ? surfaceOf(*effect.batch) : surface;
}

void MakeParts(WorldRenderer& world, ModelRenderer& renderer, std::span<const M2Element> elements, std::span<const uint32_t> order, PassOf pass) {
    const M2Element* before = nullptr;
    ModelFileSurfaces* fileBefore = nullptr;
    uint32_t most = 0;
    // The surface of the batch of the last part, whatever an effect draws in its place, and what is added to that part.
    uint32_t surfaceBefore = 0;
    std::vector<ModelPart> added;

    const auto close = [&] {
        if (fileBefore) {
            ShareRun(*fileBefore);
        }

        for (ModelPart& part : added) {
            Part drawn = s_drawn.back();
            drawn.isExtra = true;
            part.run = s_parts.back().run;
            s_parts.push_back(part);
            s_drawn.push_back(drawn);
        }

        added.clear();
        fileBefore = nullptr;
        before = nullptr;
    };

    for (uint32_t place = 0; place < order.size(); place++) {
        const M2Element& element = elements[order[place]];

        if (!(element.m_flags & M2Element::FLAGS::FILE_PROGRAMS)) {
            close();
            continue;
        }

        // It says what the view of the scene does not see.
        if (pass != PassOf::Beside && element.m_model->m_runtimeFlags & M2_FLAGS::M2_CULLED) {
            continue;
        }

        CountsOfPass().left++;
        CM2Model& model = *element.m_model;
        CM2Shared& shared = element.File();
        ModelFileSurfaces& file = FindFile(shared);
        const uint32_t number = element.DrawnPart();
        const ModelFileBatch& batch = file.batches[number];
        const bool isJoined = element.m_flags & M2Element::FLAGS::OPTIMIZED;
        const bool isDecal = pass == PassOf::Decals;
        const Skinning skinning = isDecal ? Skinning{ .bone = batch.bone } : isJoined ? SkinningOf(file, model, static_cast<uint32_t>(element.index)) : SkinningOf(file, number, number);
        Modern::ModelState state = s_sky ? MakeSkyState(element, batch) : MakeState(element, batch, element.m_alpha);
        ModelCover cover = ModelCover::Whole;

        if (isDecal) {
            cover = batch.material.blend > Modern::ModelBlend::CutOut || element.m_alpha >= CM2Model::WHOLE_ALPHA ? ModelCover::Whole : ModelCover::Faded;
        } else if (!s_sky) {
            cover = CoverOf(renderer, element, batch, skinning, pass, state);
        }

        const float shown = cover == ModelCover::Faded ? element.m_alpha : 1.0f;
        const uint32_t surface = FindSurface(world, element, file, number);
        const ModelFileMaterial& settings = shared.Model().materials[element.m_batch->material];
        const bool isTwoSided = settings.flags & ModelFileMaterial::F_TWO_SIDED;
        const CM2Model* const bearer = isDecal || s_sky ? nullptr : model.FindSurfaceBearer(g_theGxDevicePtr->m_frameCount);
        const std::optional<EffectPlan> effect = bearer ? PlanEffects(world, renderer, *bearer->m_surfaceEffects, batch, skinning, isTwoSided, cover, pass, state.drawnShare) : std::nullopt;

        if (effect) {
            state.effects = &EffectsOn(effect->effects->values, skinning);
            state.toAttachment = state.effects->cover ? FindToAttachment(*bearer, effect->effects->attachment) : nullptr;
        }

        if (s_inWindow) {
            NotePointLights(*model.m_currentLighting, s_windowLights);
        }

        const Modern::Light* const light = FindLight(*model.m_currentLighting);
        const Modern::Vector3 highlight = Values(model.m_emissiveColor);
        const bool bearsLamp = BearsLamp(model);
        bool isAlike = before && &before->File() == &shared && before->index == element.index && !isJoined && !(before->m_flags & M2Element::FLAGS::OPTIMIZED) && s_runs.back().copyCount < most
            && surfaceBefore == surface && s_parts.back().cover == cover && s_parts.back().shown == shown && AreEqual(s_states[s_parts.back().state], state);

        isAlike = isAlike && !isDecal && s_parts.back().bearsLamp == bearsLamp;

        // These programs light all copies of a draw as the first one.
        if (isAlike && (batch.lightIsOfDraw || (effect && effect->lightIsOfDraw))) {
            const Modern::ModelPlacement& first = s_places[s_runs.back().firstCopy];
            isAlike = first.light == light && first.highlight.x == highlight.x && first.highlight.y == highlight.y && first.highlight.z == highlight.z;
        }

        if (!isAlike) {
            close();
            ModelRun& run = s_runs.emplace_back();
            run.firstCopy = static_cast<uint32_t>(s_places.size());
            run.bonesOfCopy = skinning.namesBones ? std::max<uint32_t>(model.GetBoneCount(), 1) : 1;
            most = ModelRenderer::MostCopies(run.bonesOfCopy);
            s_states.push_back(state);
            ModelPart& part = s_parts.emplace_back();
            part.run = static_cast<uint32_t>(s_runs.size() - 1);
            part.surface = surface;
            part.state = static_cast<uint32_t>(s_states.size() - 1);
            part.vertices = skinning.vertices;
            part.namesBones = skinning.namesBones;
            part.firstIndex = element.m_skinSection->firstIndex;
            part.indexCount = element.m_skinSection->indexCount;
            part.culling = !isTwoSided;
            // A sky is behind all, whatever its files say.
            part.depthTest = s_sky || !(settings.flags & ModelFileMaterial::F_NO_DEPTH_TEST);
            part.cover = cover;
            part.shown = shown;
            part.bearsLamp = bearsLamp;
            surfaceBefore = surface;

            if (isDecal) {
                part.decal = batch.decal.get();
                part.culling = CullingOfDecal(model.m_boneMatrices[batch.bone].Determinant(), s_toView.Determinant());
                part.depthTest = false;
            }

            s_drawn.push_back({ place, 0, &shared, static_cast<uint32_t>(element.index), isJoined });

            if (effect) {
                AddEffectParts(world, *effect, surface, isTwoSided, element.m_alpha, added);
            }
        }

        Modern::ModelPlacement& copy = s_places.emplace_back();
        copy.bonesToView = true;
        copy.light = light;
        copy.highlight = highlight;
        s_bones.push_back(skinning.namesBones ? model.m_boneMatrices : model.m_boneMatrices + std::min<uint32_t>(skinning.bone, std::max<uint32_t>(model.GetBoneCount(), 1) - 1));
        s_models.push_back(&model);
        s_runs.back().copyCount++;
        s_drawn.back().places = place + 1 - s_drawn.back().place;
        before = &element;
        fileBefore = &file;
    }

    close();
}

} // namespace

Modern::ModelMaterial ModelFilePrograms::MaterialOf(const ModelData& data, const ModelDrawnBatches& drawn, const ModelDrawnBatch& drawnBatch) {
    const ModelBatch& batch = drawnBatch.batch;
    const ModelFileMaterial& settings = data.materials[batch.material];
    const std::span<const ModelTextureStage> stages = drawn.Stages(batch);
    constexpr uint16_t SOFT_EDGE = 0x1000;
    Modern::ModelMaterial material;
    material.shader = batch.effect;
    material.textureCount = static_cast<uint8_t>(std::min<size_t>(stages.size(), UINT8_MAX));
    material.blend = static_cast<Modern::ModelBlend>(std::min<uint16_t>(settings.blend, UINT8_MAX));

    if (batch.flags & ModelBatch::F_STOCK_EFFECT) {
        FindNewerShader(batch.effect, material.textureCount, material.blend, material.shader);
    }

    material.unlit = settings.flags & ModelFileMaterial::F_UNLIT;
    material.unfogged = settings.flags & ModelFileMaterial::F_UNFOGGED;
    material.softEdge = settings.flags & SOFT_EDGE;
    material.writesDepth = !(settings.flags & (ModelFileMaterial::F_NO_DEPTH_TEST | ModelFileMaterial::F_NO_DEPTH_WRITE));

    for (uint32_t i = 0; i < std::min<size_t>(stages.size(), Modern::MODEL_MAX_PICTURES); i++) {
        material.clampU[i] = !(stages[i].wrap & ModelTexture::F_WRAP_U);
        material.clampV[i] = !(stages[i].wrap & ModelTexture::F_WRAP_V);
    }

    // Two bytes a material: how the first two textures are bent.
    if (batch.material < data.materialExtras.size()) {
        const uint16_t bends = data.materialExtras[batch.material];
        material.bends = { static_cast<Modern::ModelBend>(bends & 0xFF), static_cast<Modern::ModelBend>(bends >> 8) };
    }

    if (drawnBatch.edgeFade) {
        material.edgeFade = { drawnBatch.edgeFade->wholeCosine, drawnBatch.edgeFade->goneCosine, drawnBatch.edgeFade->power };
    }

    if (drawnBatch.depthFade) {
        material.depthFade = { drawnBatch.depthFade->rate, drawnBatch.depthFade->power };
    }

    return material;
}

ModelFilePrograms::Sheet ModelFilePrograms::SheetOf(const ModelData& data, const ModelSkin& skin, const ModelDrawnBatches& drawn, const ModelDrawnBatch& batch, std::span<const ModelVertex> vertices) {
    return MakeBatch(data, skin, drawn, batch, vertices, false).sheet;
}

namespace {

/**
 * Whether the programs would draw a model of a file in the world, asked outside its drawing: all its batches one by one, and what the
 * model joined. Nothing is kept of it, but the answer Decide has for the batches of the file in this frame is taken.
 */
ModelRenderer::Kind WorldKindOf(ModelRenderer& renderer, const CM2Model& model, const ModelFileSurfaces& file, int32_t frame) {
    ModelRenderer::Kind kind = file.ofWorld.kind;

    if (file.ofWorld.frame != frame || !file.ofWorld.isOfWorldTargets) {
        kind = ModelRenderer::Kind::Ready;

        for (const ModelFileBatch& batch : file.batches) {
            const ModelRenderer::Kind one = IsRefusedShader(batch.material.shader) ? ModelRenderer::Kind::Never : renderer.FindWorldKind(batch.material, batch.vertices, batch.namesBones);

            if (one == ModelRenderer::Kind::Never) {
                return one;
            }

            if (one == ModelRenderer::Kind::Later) {
                kind = one;
            }
        }
    }

    if (model.m_optGeo && kind != ModelRenderer::Kind::Never) {
        for (const M2BatchRange& range : model.m_optGeo->m_batchRanges) {
            if (range.m_first >= file.batches.size()) {
                return ModelRenderer::Kind::Never;
            }

            const Skinning skinning = SkinningOf(file, range.m_first, range.m_last);
            const ModelRenderer::Kind joined = renderer.FindWorldKind(file.batches[range.m_first].material, skinning.vertices, skinning.namesBones);

            if (joined == ModelRenderer::Kind::Never) {
                return joined;
            }

            if (joined == ModelRenderer::Kind::Later) {
                kind = joined;
            }
        }
    }

    return kind;
}

/// Whether the programs draw a batch in a sky, whole and as it fades: both, so that no frame of a fade is without it.
ModelRenderer::Kind FindSkyKind(ModelRenderer& renderer, const ModelFileBatch& batch) {
    const ModelRenderer::Kind whole = renderer.FindKind(SkyMaterial(batch.material, 1.0f), batch.vertices, batch.namesBones, ModelCover::Whole);

    if (batch.material.blend > Modern::ModelBlend::CutOut || whole == ModelRenderer::Kind::Never) {
        return whole;
    }

    const ModelRenderer::Kind faded = renderer.FindKind(SkyMaterial(batch.material, 0.0f), batch.vertices, batch.namesBones, ModelCover::Whole);
    return faded == ModelRenderer::Kind::Ready ? whole : faded;
}

/// Asks ahead for what a model needs once it fades.
void AskFaded(ModelRenderer& renderer, const CM2Model& model, const ModelFileSurfaces& file) {
    for (const ModelFileBatch& batch : file.batches) {
        if (batch.material.blend <= Modern::ModelBlend::CutOut) {
            renderer.AskFaded(batch.material, batch.vertices, batch.namesBones);
        }
    }

    if (model.m_optGeo) {
        for (const M2BatchRange& range : model.m_optGeo->m_batchRanges) {
            const Modern::ModelMaterial& material = file.batches[range.m_first].material;

            if (material.blend <= Modern::ModelBlend::CutOut) {
                const Skinning skinning = SkinningOf(file, range.m_first, range.m_last);
                renderer.AskFaded(material, skinning.vertices, skinning.namesBones);
            }
        }
    }
}

/**
 * What becomes of a batch that is not laid. One the game can project is Kept. One that would be drawn as it lies in the file without all of its
 * textures is Hidden, and so is one with ModelBatch::F_PROJECTED_TEXTURE that neither the game nor a box can ever lay.
 */
ModelFilePrograms::DecalUse UseWithoutLaying(const ModelFileBatch& batch) {
    const bool isHidden = batch.isSheet && !batch.isProjectedByGame && (!batch.sheet.isWholeFlat || (batch.isProjectedByNone && !batch.decal));
    return isHidden ? ModelFilePrograms::DecalUse::Hidden : ModelFilePrograms::DecalUse::Kept;
}

/// What becomes of a batch: what ChooseDecals found in the world, and always the same in a window, where nothing is laid.
ModelFilePrograms::DecalUse UseOf(const ModelFileBatch& batch, bool isWindow) {
    return isWindow ? UseWithoutLaying(batch) : batch.decalUse;
}

/**
 * What becomes of the decals of a file in this frame. One whose programs are not there, or never will be, is Kept. So is one the game can
 * project when the setting hides them all: the game follows that setting itself, and shows those of some spells all the same. But one that
 * would be drawn as it lies in the file without all of its textures is Hidden: the one that is not read is its mask, and its whole square
 * would be seen.
 *
 * One with ModelBatch::F_PROJECTED_TEXTURE that the game has no effect for is Hidden by the setting as any other, and always when no box can
 * stand for it, whatever the setting is. The second is a choice of this client: what the newer client shows of it is not known, and as it lies in
 * the file it is a bright sheet with hard edges.
 */
void ChooseDecals(ModelRenderer& renderer, ModelFileSurfaces& file) {
    using Use = ModelFilePrograms::DecalUse;
    const Use use = s_source.decals ? s_source.decals() : Use::Kept;
    file.drawsDecals = false;

    for (ModelFileBatch& batch : file.batches) {
        batch.decalUse = batch.decal ? use : Use::Kept;

        if (batch.decalUse == Use::Drawn && renderer.FindDecalKind(batch.material) != ModelRenderer::Kind::Ready) {
            batch.decalUse = Use::Kept;
        }

        if (batch.decalUse == Use::Kept || (batch.decalUse == Use::Hidden && batch.isProjectedByGame)) {
            batch.decalUse = UseWithoutLaying(batch);
        }

        file.drawsDecals |= batch.decalUse == Use::Drawn;
    }
}

/**
 * Whether the programs draw all the batches of a file in this frame, one by one, for one of its models. The answer is asked once a frame,
 * with the quality the picture of the frame will have, and kept: the one for the targets of the world stays for the view of a mirror, and
 * not the other way. A window takes the quality there is, and is asked again for other targets.
 */
ModelRenderer::Kind KindOfFile(ModelRenderer& renderer, WorldRenderer& world, const CM2Model& model, ModelFileSurfaces& file, int32_t frame, bool isWindow) {
    if (!isWindow && s_qualityFrame != frame && s_source.quality) {
        ModernPrograms::BuildingQuality quality;
        ModernPrograms::SceneWays ways;
        s_source.quality(quality, ways);
        renderer.SetQuality(quality, ways);
        s_qualityFrame = frame;
    }

    ModelFileAnswer& answer = file.AnswerFor(isWindow);
    const bool isOfWorldTargets = !isWindow && renderer.HasWorldTargets();
    const uint64_t targets = renderer.TargetsNumber();

    // Before the first model of the world no targets are known to be its own.
    if (answer.frame != frame || answer.isOfSky != s_sky.has_value() || (!answer.isOfWorldTargets && (isOfWorldTargets || answer.targets != targets))) {
        answer.frame = frame;
        answer.isOfWorldTargets = isOfWorldTargets;
        answer.targets = targets;
        answer.isOfSky = s_sky.has_value();
        answer.kind = ModelRenderer::Kind::Ready;
        answer.hasWords = false;

        if (!s_sky && !isWindow) {
            ChooseDecals(renderer, file);
        }

        for (const ModelFileBatch& batch : file.batches) {
            // Its own triangles are not drawn.
            if (!s_sky && UseOf(batch, isWindow) != ModelFilePrograms::DecalUse::Kept) {
                continue;
            }

            const bool isRefused = IsRefusedShader(batch.material.shader);
            const ModelRenderer::Kind kind = isRefused ? ModelRenderer::Kind::Never
                : s_sky                                ? FindSkyKind(renderer, batch)
                : isWindow                             ? renderer.FindWindowKind(WindowMaterial(batch.material), batch.vertices, batch.namesBones, ModelCover::Whole, targets)
                                                       : renderer.FindKind(batch.material, batch.vertices, batch.namesBones, ModelCover::Whole);

            if (isRefused) {
                SayStockRefused(model, batch.material, static_cast<uint32_t>(&batch - file.batches.data()));
            }

            if (kind == ModelRenderer::Kind::Never) {
                answer.kind = kind;
                break;
            }

            if (kind == ModelRenderer::Kind::Later) {
                answer.kind = kind;
            }
        }

        if (answer.kind == ModelRenderer::Kind::Ready && !file.hasGivenTextures) {
            answer.hasWords = FindWords(world, model, answer.words);
        }
    }

    return answer.kind;
}

/// Whether the programs draw a model of a file in this frame: KindOfFile, and what the model joined.
ModelRenderer::Kind KindOf(ModelRenderer& renderer, WorldRenderer& world, const CM2Model& model, ModelFileSurfaces& file, int32_t frame, bool isWindow) {
    ModelRenderer::Kind kind = KindOfFile(renderer, world, model, file, frame, isWindow);
    const bool isOfWorldTargets = !isWindow && renderer.HasWorldTargets();
    const uint64_t targets = renderer.TargetsNumber();

    // What the model joined is drawn another way than the batches of the file one by one.
    if (model.m_optGeo && kind != ModelRenderer::Kind::Never) {
        for (const M2BatchRange& range : model.m_optGeo->m_batchRanges) {
            if (range.m_first >= file.batches.size()) {
                return ModelRenderer::Kind::Never;
            }

            const Skinning skinning = SkinningOf(file, range.m_first, range.m_last);
            const ModelFileBatch& first = file.batches[range.m_first];

            if (!s_sky && UseOf(first, isWindow) != ModelFilePrograms::DecalUse::Kept) {
                continue;
            }

            const ModelRenderer::Kind joined = isWindow ? renderer.FindWindowKind(WindowMaterial(first.material), skinning.vertices, skinning.namesBones, ModelCover::Whole, targets)
                                                        : renderer.FindKind(s_sky ? SkyMaterial(first.material, 1.0f) : first.material, skinning.vertices, skinning.namesBones, ModelCover::Whole);

            if (joined == ModelRenderer::Kind::Never) {
                return joined;
            }

            if (joined == ModelRenderer::Kind::Later) {
                kind = joined;
            }
        }
    }

    // What fades needs pipelines of its own: they are on their way before a model fades. Those of the models that are joined in another
    // way than this one may still be asked for by the first fade, which begins with a noise then. A mirror may have been the one to ask,
    // for its own targets: those of the world do not wait for the next time. A model of a window seldom fades, and asks for them then.
    ModelFileAnswer& answer = file.AnswerFor(isWindow);
    const bool isFadedDue = answer.fadedFrame < 0 || frame - answer.fadedFrame >= ASK_FADED_EVERY || (isOfWorldTargets && answer.fadedTargets != targets);

    if (!s_sky && !isWindow && kind == ModelRenderer::Kind::Ready && isFadedDue) {
        answer.fadedFrame = frame;
        answer.fadedTargets = targets;
        AskFaded(renderer, model, file);
    }

    return kind;
}

} // namespace

ModelFilePrograms::Drawable ModelFilePrograms::FindDrawable(const CM2Scene& scene, const CM2Model& model) {
    JOBS_ASSERT_SERIAL();
    const std::vector<bool>& leftOut = model.m_shared->GetDraws().leftOut;
    Drawable drawable;
    drawable.batches = static_cast<uint32_t>(leftOut.size());
    drawable.byGamePrograms = static_cast<uint32_t>(std::ranges::count(leftOut, false));
    ModelRenderer* const renderer = s_enabled && s_source.applies ? g_theGxDevicePtr->Models() : nullptr;
    ModelRenderer::Kind kind = ModelRenderer::Kind::Never;

    if (!drawable.batches) {
        drawable.answer = Drawable::Answer::NoBatches;
        return drawable;
    }

    if (renderer && g_theGxDevicePtr->World() && renderer->HasPrograms() && s_source.applies(scene)) {
        ModelFileSurfaces& file = FindFile(*model.m_shared);

        if (!file.isStock || (s_source.stockToo && s_source.stockToo())) {
            FillFile(*model.m_shared, file);
            kind = file.isDrawn ? WorldKindOf(*renderer, model, file, g_theGxDevicePtr->m_frameCount) : kind;
        }
    }

    if (kind == ModelRenderer::Kind::Ready) {
        drawable.byFilePrograms = drawable.batches;
    }

    if (kind == ModelRenderer::Kind::Later && drawable.byGamePrograms < drawable.batches) {
        drawable.answer = Drawable::Answer::NotKnownYet;
    } else {
        drawable.answer = drawable.byFilePrograms || drawable.byGamePrograms ? Drawable::Answer::Yes : Drawable::Answer::No;
    }

    return drawable;
}

void ModelFilePrograms::SetSource(const Source& source) {
    s_source = source;
}

ModelFilePrograms::SkyScope::SkyScope(const Modern::SkyView& view, float alpha) {
    JOBS_ASSERT_SERIAL();
    STORM_ASSERT(!s_sky && alpha > 0.0f);
    s_sky = { view, alpha };

    if (ModelRenderer* const renderer = g_theGxDevicePtr->Models()) {
        renderer->SetSky(&view);
    }
}

ModelFilePrograms::SkyScope::~SkyScope() {
    s_sky.reset();

    if (ModelRenderer* const renderer = g_theGxDevicePtr->Models()) {
        renderer->SetSky(nullptr);
    }
}

bool ModelFilePrograms::IsSky() {
    return s_sky.has_value();
}

bool ModelFilePrograms::FindFrame(const CM2Scene& scene, const C44Matrix& toView, Modern::SceneFrame& frame) {
    return s_source.applies && s_source.frame && s_source.applies(scene) && s_source.frame(toView, frame);
}

void ModelFilePrograms::SetEnabled(bool enabled) {
    s_enabled = enabled;
}

void ModelFilePrograms::SetFailing(bool fails) {
    s_fails = fails;
}

bool ModelFilePrograms::Decide(const CM2Scene& scene, CM2Model& model) {
    JOBS_ASSERT_SERIAL();
    ModelRenderer* const renderer = s_enabled && s_source.applies ? g_theGxDevicePtr->Models() : nullptr;
    WorldRenderer* const world = g_theGxDevicePtr->World();
    const int32_t frame = g_theGxDevicePtr->m_frameCount;
    model.m_fileProgramsFrame = -1;
    model.m_fileProgramsAsked = frame;
    model.m_lastFilePrograms = CM2Model::FilePrograms::No;

    if (!renderer || !world || !Applies(scene)) {
        return false;
    }

    const bool isWindow = IsWindow(scene);
    ModelFileSurfaces& file = FindFile(*model.m_shared);

    // The shadows and the clicks are of the world.
    if (!isWindow) {
        file.wasTaken = false;
    }

    // Those keep the programs of the game in every window.
    if (isWindow && file.isStock) {
        return false;
    }

    if (!renderer->HasPrograms()) {
        SayRefused(model, file, false, "no program of the player's files is there");
        return false;
    }

    if (file.isStock && !TakesStockFiles()) {
        SayRefused(model, file, true, "it is a file of the stock client, and those keep the programs of the game on this map");
        return false;
    }

    FillFile(*model.m_shared, file);

    if (!file.isDrawn) {
        SayRefused(model, file, true, "it has no batch, or more bones than a draw holds");
        return false;
    }

    const ModelRenderer::Kind kind = KindOf(*renderer, *world, model, file, frame, isWindow);
    ModelFileAnswer& answer = file.AnswerFor(isWindow);
    static std::vector<uint32_t> s_words;
    uint32_t missing = UINT32_MAX;
    const bool hasWords = kind == ModelRenderer::Kind::Ready && (file.hasGivenTextures ? FindWords(*world, model, s_words, &missing) : answer.hasWords);

    if (kind == ModelRenderer::Kind::Never) {
        SayRefused(model, file, true, "the programs of the player's files have nothing for one of its batches");
        return false;
    }

    if (!hasWords) {
        if (isWindow) {
            CountsOfWindows().late++;
            s_lateInWindows++;
        } else {
            if (s_lateFrame != frame) {
                s_lateFrame = frame;
                s_late = 0;
            }

            s_late++;
        }

        // One that stays late is drawn by the programs of the game all that time: the log says what it waits for, once a file.
        if (answer.lateSince < 0 || frame < answer.lateSince) {
            answer.lateSince = frame;
        } else if (frame - answer.lateSince >= LATE_FRAMES && !answer.saidLate) {
            answer.saidLate = true;
            const ModelData& data = model.m_shared->Model();

            if (kind != ModelRenderer::Kind::Ready) {
                CGxDevice::Log("Model: %s: the programs of the player's files for it are not ready after %d frames: the programs of the game draw it", model.m_shared->m_fileName, LATE_FRAMES);
            } else if (missing < data.textures.size()) {
                CGxDevice::Log("Model: %s: its texture %u (kind %u) is not ready after %d frames: the programs of the game draw it", model.m_shared->m_fileName, missing, data.textures[missing].kind, LATE_FRAMES);
            } else {
                CGxDevice::Log("Model: %s: a texture of its file is not ready after %d frames: the programs of the game draw it", model.m_shared->m_fileName, LATE_FRAMES);
            }
        }

        return false;
    }

    answer.lateSince = -1;

    if (!isWindow) {
        file.wasTaken = true;
    }

    model.m_fileProgramsFrame = frame;
    model.m_lastFilePrograms = CM2Model::FilePrograms::Yes;
    return true;
}

void ModelFilePrograms::AddDecals(const CM2Scene& scene, CM2Model& model) {
    JOBS_ASSERT_SERIAL();
    const int32_t frame = g_theGxDevicePtr->m_frameCount;

    if (s_sky || scene.m_isWindow || !IsTaken(model) || !model.m_shared->m_fileSurfaces || !model.m_shared->m_fileSurfaces->drawsDecals) {
        return;
    }

    if (s_decalFrame != frame || s_decalScene != &scene) {
        s_decalFrame = frame;
        s_decalScene = &scene;
        s_decalModels.clear();
        s_decalDraws = 0;
    }

    s_decalModels.push_back(&model);
}

bool ModelFilePrograms::DecideLeaving(const CM2Scene& scene, const CM2Model& model) {
    JOBS_ASSERT_SERIAL();

    // It has the textures of the model, those the game gave too, which are there when the model is taken.
    if (!IsTaken(model) || !Applies(scene)) {
        return false;
    }

    ModelFileSurfaces& file = FindFile(*model.m_leavingFile);
    FillFile(*model.m_leavingFile, file);
    const bool isWindow = IsWindow(scene);
    return file.isDrawn && KindOfFile(*g_theGxDevicePtr->Models(), *g_theGxDevicePtr->World(), model, file, g_theGxDevicePtr->m_frameCount, isWindow) == ModelRenderer::Kind::Ready
        && (file.hasGivenTextures || file.AnswerFor(isWindow).hasWords);
}

bool ModelFilePrograms::IsDepthLate(CM2Shared& shared) {
    JOBS_ASSERT_SERIAL();
    ModelRenderer* const renderer = s_enabled ? g_theGxDevicePtr->Models() : nullptr;

    if (!renderer || !renderer->HasPrograms() || !s_source.prepass || !s_source.prepass()) {
        return false;
    }

    ModelFileSurfaces& file = FindFile(shared);
    FillFile(shared, file);
    bool isLate = false;

    // All of them are asked for, so that they are made at once.
    for (const ModelFileBatch& batch : file.batches) {
        const bool isSolid = batch.material.blend <= Modern::ModelBlend::CutOut && batch.material.writesDepth && !IsRefusedShader(batch.material.shader);
        isLate |= isSolid && renderer->FindDepthKind(batch.material, batch.vertices, batch.namesBones) == ModelRenderer::Kind::Later;
    }

    return isLate;
}

bool ModelFilePrograms::IsLaid(const CM2Scene& scene, const CM2Shared& shared, uint32_t batch) {
    const ModelFileSurfaces* const file = shared.m_fileSurfaces.get();
    return file && batch < file->batches.size() && UseOf(file->batches[batch], scene.m_isWindow) != DecalUse::Kept;
}

bool ModelFilePrograms::CanDraw(const CM2Scene& scene, CM2Model& model) {
    // A formula of the groups is not enough: it does not draw a batch that fades.
    return Decide(scene, model) || std::ranges::none_of(model.m_shared->GetDraws().effects, [](const CShaderEffect* effect) { return !effect; });
}

bool ModelFilePrograms::IsTaken(const CM2Model& model) {
    return model.m_fileProgramsFrame == g_theGxDevicePtr->m_frameCount;
}

bool ModelFilePrograms::WasTaken(const CM2Model& model) {
    if (model.m_lastFilePrograms != CM2Model::FilePrograms::NotAsked) {
        return model.m_lastFilePrograms == CM2Model::FilePrograms::Yes;
    }

    return model.m_shared->m_fileSurfaces && model.m_shared->m_fileSurfaces->wasTaken;
}

namespace {

/// The frame of a window: its view, with a light and no more. It has nothing of the world, which need not be there.
void MakeWindowFrame(const C44Matrix& toView, const Modern::Light& light, Modern::Frame& frame) {
    frame.groundToView = Values(toView);
    frame.viewToClip = Values(g_theGxDevicePtr->m_projNative);
    frame.previousGroundToView = frame.groundToView;
    frame.previousViewToClip = frame.viewToClip;
    // Each model has its own.
    frame.light = light;
}

/**
 * Makes the marked elements of a list ready for one of the passes they are drawn in.
 *
 * @param toOther  the view that is drawn when it is not that of the scene: PassOf::Beside
 */
void WriteParts(const CM2Scene& scene, const C44Matrix& toView, std::span<const M2Element> elements, std::span<const uint32_t> order, PassOf pass, const C44Matrix* toOther = nullptr) {
    s_pass++;
    s_cursor = 0;
    s_drawnUpTo = UINT32_MAX;
    s_surfaces.clear();
    s_states.clear();
    s_places.clear();
    s_bones.clear();
    s_models.clear();
    s_runs.clear();
    s_parts.clear();
    s_drawn.clear();
    s_ownLights.clear();
    s_lightOfLighting.clear();
    s_toAttachments.clear();
    s_laidOtherwise.clear();
    s_fromBeside = toOther ? std::optional(toOther->AffineInverse() * toView) : std::nullopt;
    s_inWindow = IsWindow(scene);
    s_windowFogs.clear();
    s_windowLights.clear();
    s_windowLamps.clear();
    ModelRenderer* const renderer = g_theGxDevicePtr->Models();
    WorldRenderer* const world = g_theGxDevicePtr->World();

    const auto first = std::ranges::find_if(order, [&](uint32_t element) { return (elements[element].m_flags & M2Element::FLAGS::FILE_PROGRAMS) != 0; });

    if (!renderer || !world || (!s_inWindow && !s_source.frame) || first == order.end()) {
        return;
    }

    if (s_inWindow) {
        // Its counts add up over the frame.
    } else if (s_frameOfCounts != g_theGxDevicePtr->m_frameCount) {
        s_frameOfCounts = g_theGxDevicePtr->m_frameCount;
        s_countsBefore = {};
    } else {
        s_countsBefore.draws += s_counts.draws;
        s_countsBefore.elements += s_counts.elements;
        s_countsBefore.left += s_counts.left;
    }

    if (!s_inWindow) {
        s_counts = {};
        s_counts.late = ModelFilePrograms::LateModels();
    }

    s_frame = {};
    s_toView = toView;
    s_lampBearer = !s_inWindow && s_source.lampBearer ? s_source.lampBearer() : nullptr;

    if (!Applies(scene)) {
        return;
    }

    if (s_inWindow) {
        MakeWindowFrame(toView, *FindLight(*elements[*first].m_model->m_currentLighting), s_frame.frame);
    } else if (!s_source.frame(toOther ? *toOther : toView, s_frame)) {
        NoteShort(0, nullptr);
        return;
    }

    MakeParts(*world, *renderer, elements, order, pass);
    MakeWindowLamps(s_windowLights, toView, s_windowLamps);

    for (uint32_t i = 0; pass != PassOf::Decals && i < s_parts.size(); i++) {
        const Part& drawn = s_drawn[i];
        const M2Element& element = elements[order[drawn.place]];
        CM2Model& model = *element.m_model;
        ModelGeometryStore& geometry = *element.File().GetGeometry();

        // Without its buffers the part is left out.
        if (drawn.isJoined ? model.SetBuffers() : geometry.FillBuffers()) {
            s_parts[i].vertexBuffer = geometry.VertexBuffer();
            s_parts[i].indices = drawn.isJoined ? model.m_optGeo->m_indexBuf : geometry.IndexBuffer();
        }
    }

    ModelView view;
    view.frame = s_frame;
    view.surfaces = s_surfaces;
    view.states = s_states;
    view.places = s_places;
    view.bones = s_bones;
    view.runs = s_runs;
    view.parts = s_parts;
    view.prepass = pass == PassOf::Depths;
    view.decals = pass == PassOf::Decals;
    const C44Matrix toDrawn = toOther ? toView.AffineInverse() * *toOther : C44Matrix();
    view.beside = toOther ? &toDrawn : nullptr;
    view.window = s_inWindow;
    view.lamps = s_windowLamps;
    const uint32_t ready = renderer->Prepare(view);

    // The pass before the colours takes a part of them only. A view may turn out to have no depth for the decals.
    if (pass == PassOf::Colours && ready < s_parts.size()) {
        const ModelCounts counts = renderer->Counts();
        s_lateInWindows += s_inWindow ? counts.loading + counts.notReady : 0;
        NoteShort(static_cast<uint32_t>(s_parts.size()), &counts);
    }
}

} // namespace

bool ModelFilePrograms::FindWindowView(const CM2Scene& scene, const C44Matrix& toView, std::span<const CM2Lighting* const> lightings, WindowView& view) {
    JOBS_ASSERT_SERIAL();

    if (!IsWindow(scene) || !DrawsWindows()) {
        return false;
    }

    std::vector<const CM2Light*> lights;

    for (const CM2Lighting* const lighting : lightings) {
        NotePointLights(*lighting, lights);

        if (view.fogs.empty() && HasWindowFog(*lighting)) {
            view.fogs.push_back(WindowFogOf(*lighting));
        }
    }

    MakeEffectLamps(lights, toView, view.lamps);
    MakeWindowFrame(toView, lightings.empty() ? Modern::Light() : WindowLight(*lightings.front(), toView), view.frame.frame);
    view.frame.frame.fogs = view.fogs;
    return true;
}

Modern::Light ModelFilePrograms::WindowLight(const CM2Lighting& lighting, const C44Matrix& toView) {
    Modern::Light light;
    light.sunColour = Values(lighting.m_sunDiffuse);
    light.skyAmbient = light.horizonAmbient = light.groundAmbient = Values(lighting.m_sunAmbient);

    // Lights without a sun leave the lighting a way that is of none of them: toward the eye.
    if (!AreEqual(light.sunColour, Modern::Vector3())) {
        light.sunDirection = SunWay(lighting, toView);
    }

    return light;
}

bool ModelFilePrograms::HasWindowFog(const CM2Lighting& lighting) {
    return lighting.m_fogScale > 0.0f;
}

uint32_t ModelFilePrograms::Write(const CM2Scene& scene, const C44Matrix& toView, std::span<const M2Element> elements, std::span<const uint32_t> order) {
    JOBS_ASSERT_SERIAL();
    WriteParts(scene, toView, elements, order, PassOf::Colours);
    return s_pass;
}

namespace {

/// The parts of one batch, from the first of them on.
struct PartsOfBatch {
    /// The batch itself.
    uint32_t batch = 0;
    uint32_t end = 0;
    /// All that the batch needs can be drawn: what is added waits for it, and it waits for its depth.
    bool canDraw = false;
};

PartsOfBatch FindPartsOfBatch(const ModelRenderer& renderer, uint32_t first) {
    PartsOfBatch parts;
    parts.batch = first;
    parts.canDraw = true;

    while (s_drawn[parts.batch].isExtra) {
        parts.canDraw &= renderer.CanDraw(parts.batch);
        parts.batch++;
    }

    parts.canDraw &= renderer.CanDraw(parts.batch);
    parts.end = parts.batch + 1;

    while (parts.end < s_drawn.size() && s_drawn[parts.end].isExtra && s_drawn[parts.end].place == s_drawn[first].place) {
        parts.end++;
    }

    return parts;
}

/// Whether a part writes the depth of its batch, and waits for no other to do it.
bool GivesDepth(const ModelPart& part) {
    const Modern::ModelMaterial& material = s_surfaces[part.surface].material;
    return part.writesDepth && !part.equalDepth && material.writesDepth && material.blend <= Modern::ModelBlend::CutOut;
}

/// Draws the parts of a batch that can be, and says how many.
uint32_t DrawPartsOfBatch(ModelRenderer& renderer, uint32_t first, const PartsOfBatch& parts) {
    uint32_t draws = 0;
    [[maybe_unused]] bool hasDepth = false;

    for (uint32_t part = first; part < parts.end; part++) {
        if (!renderer.CanDraw(part)) {
            continue;
        }

        // Else it would show nothing where no pass came before, as in a mirror.
        STORM_ASSERT(!s_parts[part].equalDepth || hasDepth);
        hasDepth |= GivesDepth(s_parts[part]);
        renderer.Draw(part);
        draws++;

        if (const std::optional<Modern::ModelEffectPart>& effect = s_surfaces[s_parts[part].surface].material.effect) {
            OpenEffectCounts(g_theGxDevicePtr->m_frameCount);
            s_effectDraws[static_cast<size_t>(*effect)]++;
        }
    }

    return draws;
}

/// Draws a list at once, in its order. The counts stay those of the colours.
uint32_t DrawAll(const CM2Scene& scene, const C44Matrix& toView, std::span<const M2Element> elements, std::span<const uint32_t> order, PassOf pass, const C44Matrix* toOther = nullptr) {
    const ModelFilePrograms::Counts counts = s_counts;
    const ModelFilePrograms::Counts countsBefore = s_countsBefore;
    const int32_t frameOfCounts = s_frameOfCounts;
    WriteParts(scene, toView, elements, order, pass, toOther);
    s_counts = counts;
    s_countsBefore = countsBefore;
    s_frameOfCounts = frameOfCounts;
    ModelRenderer* const renderer = g_theGxDevicePtr->Models();
    uint32_t draws = 0;

    for (uint32_t part = 0; renderer && part < s_parts.size();) {
        const PartsOfBatch parts = FindPartsOfBatch(*renderer, part);

        if (parts.canDraw) {
            if (!draws) {
                renderer->Begin();
            }

            draws += DrawPartsOfBatch(*renderer, part, parts);
        }

        part = parts.end;
    }

    return draws;
}

/// Adds an element for a batch of a model these programs take, made outside of the scene.
void AddOwnElement(CM2Model& model, uint32_t number, float alpha) {
    const ModelBatch& batch = model.GetDrawnBatches()[number].batch;
    M2Element element = {};
    element.m_type = M2_ELEMENT_BATCH;
    element.m_model = &model;
    element.m_flags = M2Element::FLAGS::FILE_PROGRAMS | (model.m_optGeo ? M2Element::FLAGS::OPTIMIZED : 0u);
    element.m_alpha = alpha;
    element.index = static_cast<int32_t>(number);
    element.m_batch = &batch;
    element.m_skinSection = &model.GetDrawnSections()[batch.section];
    s_ownOrder.push_back(static_cast<uint32_t>(s_ownElements.size()));
    s_ownElements.push_back(element);
}

} // namespace

uint32_t ModelFilePrograms::DrawDepths(const CM2Scene& scene, const C44Matrix& toView, std::span<const M2Element> elements, std::span<const uint32_t> order) {
    JOBS_ASSERT_SERIAL();

    if (order.empty() || s_fails || scene.m_isWindow || !s_source.prepass || !s_source.prepass()) {
        return 0;
    }

    return DrawAll(scene, toView, elements, order, PassOf::Depths);
}

bool ModelFilePrograms::HasDecals(const CM2Scene& scene) {
    return s_decalFrame == g_theGxDevicePtr->m_frameCount && s_decalScene == &scene && !s_decalModels.empty() && !s_fails;
}

bool ModelFilePrograms::TakesDecals(const CM2Model& model) {
    return !s_source.takesDecals || s_source.takesDecals(model);
}

uint32_t ModelFilePrograms::DrawDecals(const CM2Scene& scene, const C44Matrix& toView) {
    JOBS_ASSERT_SERIAL();

    if (!HasDecals(scene)) {
        return 0;
    }

    s_ownElements.clear();
    s_ownOrder.clear();
    // What is blended lies in this order as well.
    std::ranges::stable_sort(s_decalModels, std::ranges::greater(), &CM2Model::m_scaleSq);

    for (CM2Model* const model : s_decalModels) {
        const size_t first = s_ownOrder.size();
        const ModelFileSurfaces& file = FindFile(*model->m_shared);
        const std::span<const ModelDrawnBatch> batches = model->GetDrawnBatches();

        for (uint32_t i = 0; i < batches.size(); i++) {
            const ModelBatch& batch = batches[i].batch;
            const float alpha = model->GetBatchAlpha(batch);

            if (file.batches[model->GetDrawnPart(i)].decalUse != DecalUse::Drawn || !model->IsBatchShown(batch) || alpha < CM2Model::LEAST_ALPHA) {
                continue;
            }

            AddOwnElement(*model, i, alpha);
        }

        std::ranges::stable_sort(s_ownOrder.begin() + static_cast<ptrdiff_t>(first), s_ownOrder.end(), {}, [](uint32_t number) { return s_ownElements[number].m_batch->priority; });
    }

    s_decalDraws += DrawAll(scene, toView, s_ownElements, s_ownOrder, PassOf::Decals);
    // The models may go before the next frame begins.
    s_decalModels.clear();
    return s_decalDraws;
}

uint32_t ModelFilePrograms::DrawBeside(const CM2Scene& scene, const C44Matrix& toView, const C44Matrix& toOther, std::span<CM2Model* const> models) {
    JOBS_ASSERT_SERIAL();
    s_ownElements.clear();
    s_ownOrder.clear();

    if (s_fails || s_sky) {
        return 0;
    }

    for (CM2Model* const model : models) {
        if (!model->IsDrawable(0, 0)) {
            continue;
        }

        // An answer the elements of the scene were made by stays.
        if (model->m_fileProgramsAsked != g_theGxDevicePtr->m_frameCount) {
            Decide(scene, *model);
        }

        if (!IsTaken(*model)) {
            continue;
        }

        const std::span<const ModelDrawnBatch> batches = model->GetDrawnBatches();

        for (uint32_t i = 0; i < batches.size(); i++) {
            const ModelBatch& batch = batches[i].batch;
            const ModelFileMaterial& material = model->m_shared->Model().materials[batch.material];
            const float alpha = model->GetBatchAlpha(batch);
            const bool isSolid = material.blend <= M2BLEND_ALPHA_KEY && !(material.flags & (ModelFileMaterial::F_NO_DEPTH_TEST | ModelFileMaterial::F_NO_DEPTH_WRITE));

            if (isSolid && !(batch.flags & ModelBatch::F_PROJECTED_TEXTURE) && alpha >= CM2Model::LEAST_ALPHA && model->IsBatchShown(batch) && !IsLaid(scene, *model->m_shared, model->GetDrawnPart(i))) {
                AddOwnElement(*model, i, alpha);
            }
        }
    }

    // As in the first pass of the scene: layer after layer, and the same batch of the models of a file together.
    std::ranges::sort(s_ownOrder, {}, [](uint32_t number) {
        const M2Element& element = s_ownElements[number];
        return std::tuple(element.m_batch->layer, element.m_model->m_shared->GetSortKey(), element.index, element.m_model->m_number);
    });
    return DrawAll(scene, toView, s_ownElements, s_ownOrder, PassOf::Beside, &toOther);
}

uint32_t ModelFilePrograms::Draw(uint32_t pass, uint32_t index) {
    // Another scene may be drawn in the middle of a pass, by the callback of a model.
    if (pass != s_pass) {
        return 0;
    }

    while (s_cursor < s_drawn.size() && s_drawn[s_cursor].place < index) {
        s_cursor++;
    }

    if (s_cursor == s_drawn.size() || s_drawn[s_cursor].place != index) {
        return 0;
    }

    ModelRenderer& renderer = *g_theGxDevicePtr->Models();
    const uint32_t first = s_cursor;
    const PartsOfBatch parts = FindPartsOfBatch(renderer, first);
    const Part& drawn = s_drawn[parts.batch];
    s_cursor = parts.end;

    if (s_fails || !parts.canDraw) {
        return 0;
    }

    drawn.shared->m_cache->LinkToSharedUpdateList(drawn.shared);

    if (s_drawnUpTo != index) {
        renderer.Begin();
    }

    s_drawnUpTo = index + drawn.places;
    const uint32_t copies = s_runs[s_parts[parts.batch].run].copyCount;
    Counts& counts = CountsOfPass();
    counts.draws += DrawPartsOfBatch(renderer, first, parts);
    counts.elements += copies;
    counts.left -= copies;
    return drawn.places;
}

SurfaceEffects::Draws SurfaceEffects::LastDraws() {
    const int32_t frame = g_theGxDevicePtr->m_frameCount;
    return s_frameOfEffects == frame ? s_effectDrawsBefore : s_frameOfEffects == frame - 1 ? s_effectDraws : Draws();
}

const ModelFilePrograms::Counts& ModelFilePrograms::LastCounts() {
    return s_counts;
}

ModelFilePrograms::Counts ModelFilePrograms::FrameCounts() {
    Counts counts;
    counts.late = LateModels();
    counts.decals = s_decalFrame == g_theGxDevicePtr->m_frameCount ? s_decalDraws : 0;

    if (s_frameOfCounts == g_theGxDevicePtr->m_frameCount) {
        counts.draws = s_countsBefore.draws + s_counts.draws;
        counts.elements = s_countsBefore.elements + s_counts.elements;
        counts.left = s_countsBefore.left + s_counts.left;
    }

    return counts;
}

ModelFilePrograms::Counts ModelFilePrograms::WindowCounts() {
    return CountsOfWindows();
}

uint32_t ModelFilePrograms::LateInWindows() {
    return s_lateInWindows;
}

void ModelFilePrograms::NoteLateInWindow(uint32_t count) {
    s_lateInWindows += count;
}

bool ModelFilePrograms::DrawsWindows() {
    return s_enabled && s_source.applies;
}

bool ModelFilePrograms::IsLateInWindow(CM2Model& model, uint64_t targets) {
    JOBS_ASSERT_SERIAL();
    ModelRenderer* const renderer = DrawsWindows() ? g_theGxDevicePtr->Models() : nullptr;

    if (!renderer || !renderer->HasPrograms()) {
        return false;
    }

    // A window has the whole file, and the model of the world may be at a coarser level.
    CM2Shared* const whole = model.InitializeIfLoaded() ? &model.m_shared->Whole() : nullptr;
    ModelFileSurfaces* const file = whole ? &FindFile(*whole) : nullptr;

    if (file && !file->isStock) {
        FillFile(*whole, *file);
        bool isLate = false;

        for (const ModelFileBatch& batch : file->batches) {
            if (UseOf(batch, true) != DecalUse::Kept) {
                continue;
            }

            const ModelRenderer::Kind kind = IsRefusedShader(batch.material.shader) ? ModelRenderer::Kind::Never
                                                                                    : renderer->FindWindowKind(WindowMaterial(batch.material), batch.vertices, batch.namesBones, ModelCover::Whole, targets);

            // The programs of the game draw it for good.
            if (kind == ModelRenderer::Kind::Never) {
                isLate = false;
                break;
            }

            isLate |= kind == ModelRenderer::Kind::Later;
        }

        if (isLate) {
            return true;
        }
    }

    for (CM2Model* child = model.m_attachList; child; child = child->m_attachNext) {
        if (IsLateInWindow(*child, targets)) {
            return true;
        }
    }

    return false;
}

uint32_t ModelFilePrograms::LateModels() {
    return s_lateFrame == g_theGxDevicePtr->m_frameCount ? s_late : 0;
}
