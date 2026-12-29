#include "game/world/terrain/GrassDraw.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <functional>
#include <iterator>
#include <optional>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>
#include "engine/base/Handle.h"
#include "engine/console/ConsoleVar.h"
#include "engine/console/Types.h"
#include "engine/graphics/device/CGxDevice.h"
#include "engine/graphics/device/GrassRenderer.h"
#include "engine/graphics/device/Gx.h"
#include "engine/graphics/textures/Texture.h"
#include "engine/math/C44Matrix.h"
#include "engine/math/NTempest.h"
#include "engine/math/cmath.h"
#include "engine/models/M2Model.h"
#include "engine/models/M2Scene.h"
#include "engine/models/M2Shared.h"
#include "engine/models/ModelFilePrograms.h"
#include "engine/models/ModelGeometry.h"
#include "engine/models/data/ModelData.h"
#include "game/data/Tables.h"
#include "game/data/db2/GroundEffectRows.h"
#include "game/world/World.h"
#include "game/world/doodads/CDetailDoodadData.h"
#include "game/world/doodads/DetailDoodad.h"
#include "game/world/lighting/ViewFrame.h"
#include "game/world/map/CMap.h"
#include "game/world/terrain/CMapChunk.h"
#include "game/world/terrain/GrassRoom.h"
#include "game/world/terrain/GrassTurn.h"
#include "game/world/terrain/GroundPlants.h"
#include "game/world/time/FrameTime.h"
#include "game/world/visibility/SortTable.h"
#include "game/world/visibility/WorldScene.h"

namespace {

using namespace ModernPrograms;

CVar* s_fade;
CVar* s_farDensity;
CVar* s_thinFrom;
CVar* s_shadows;
CVar* s_lamps;
CVar* s_lampSize;
CVar* s_wind;

/// The most of modernGrassLampSize: a finer picture shows nothing more.
constexpr int32_t MOST_LAMP_SIZE = 1024;
/// The distance the picture of the lamps has the texels of modernGrassLampSize for: nearer grass has as many for each yard.
constexpr float LAMP_SIZE_DISTANCE = 320.0f;
constexpr uint32_t LAMP_SIZE_STEP = 64;
/// The densities a chunk is planted up to, one of which is enough past GROUND_PLANTS_NEAR. Steps of GRASS_DENSITY_STEP.
constexpr uint32_t PLANTED_DENSITIES[] = { 16, 32, 48, 64, 96, 128, 192, GRASS_FULL_DENSITY };
/// How far from its middle the size of a plant goes.
constexpr float SIZE_SPREAD = 0.33f;

/** A model with its picture, which only a map of the newer rows asks for. */
struct NewerPlant {
    /// How often a file that is there, but cannot be opened, is asked for: for about a minute. Then the grass of its chunks comes without it.
    static constexpr uint32_t MOST_TRIES = 60000 / CDetailDoodadData::ASKED_AGAIN_AFTER;

    CM2Model* model = nullptr;
    HTEXTURE texture = nullptr;
    uint32_t flags = 0;
    float sway = 1.0f;
    float push = 0.0f;
    /// The file of the model, 0 for one that is not there, and when it is asked for again as long as there is no model.
    uint32_t file = 0;
    uint32_t tries = 0;
    uint32_t askedAgain = 0;

    void AskModel() {
        this->model = World::s_m2Scene->CreateModel(FileKey(this->file), 0);
        this->tries++;
        this->askedAgain = FrameTime::s_curTimeMs + CDetailDoodadData::ASKED_AGAIN_AFTER;

        if (!this->model && this->tries >= MOST_TRIES) {
            this->file = 0;
        }
    }

    /// Whether nothing more is to come.
    bool IsDone() const { return this->model ? this->texture || this->model->m_shared->GetLoadState() == ModelLoadState::Refused : !this->file; }
};

/** A row of GroundEffectDoodad, of the newer or of the older table. */
struct Doodad {
    uint32_t row = 0;
    bool isNewer = false;
    /// Of a number of a chunk: it names a row.
    bool isUsed = false;

    bool Is(uint32_t other, bool isOtherNewer) const { return this->row == other && this->isNewer == isOtherNewer; }
};

using Doodads = std::array<Doodad, GRASS_MAX_RUNS>;

/** What the card has of a chunk. */
struct Kept {
    /// The number the renderer gave, GrassRenderer::NONE where nothing grows.
    uint32_t chunk = GrassRenderer::NONE;
    uint32_t plants = 0;
    /// Its plants are those that come under this density.
    uint32_t density = 0;
    /// The last view it was in.
    uint32_t seen = 0;
    /// It has none only because a file could not be opened, and is asked for again at this time.
    bool isForNow = false;
    uint32_t askedAgain = 0;
};

enum class Planting : uint8_t {
    Done,
    /// A model or its picture is on its way, or nothing can be recorded now.
    Later,
    NoRoom
};

std::unordered_map<uint32_t, NewerPlant> s_newerPlants;
/// The models the renderer has, by the number it gave.
std::vector<Doodad> s_models;
/// By KeyOf.
std::unordered_map<uint32_t, Kept> s_kept;
uint32_t s_keptPlants = 0;
/// Those of the view.
uint32_t s_viewPlants = 0;
uint32_t s_view = 0;
/// GrassDraw::Distance, and the setting it was made of.
float s_distance = 0.0f;
float s_asked = 0.0f;
GrassDraw::Counts s_counts;
/// GrassRenderer::Memory the ones above are for.
uint64_t s_memory = 0;
/// Whether the rows of the newer tables say what grows, and the frame that was found in.
bool s_takesRows = false;
int32_t s_takesRowsFrame = -1;
/// GrassDraw::IsTaken, and the frame it was found in.
bool s_isTaken = false;
int32_t s_isTakenFrame = -1;
GrassRoom s_room;

// Kept from call to call for their memory.
std::vector<GrassPlant> s_list;
std::vector<GrassInstance> s_plants;
std::vector<CDetailDoodadInst*> s_missing;
std::vector<std::pair<uint32_t, uint32_t>> s_unseen;
std::vector<GrassChunkDrawn> s_shown;
std::vector<CGxTex*> s_pictures;
std::vector<GrassVertex> s_vertices;

CVar* Add(const char* name, const char* help, const char* value, const CVarLimits& limits) {
    return CVar::Register(name, help, CVAR_FLAGS::CVAR_ARCHIVE, value, nullptr, CATEGORY_GRAPHICS, false, nullptr, false, limits);
}

GrassRenderer* Renderer() {
    return g_theGxDevicePtr ? g_theGxDevicePtr->Grass() : nullptr;
}

bool IsWanted() {
    return s_shadows && CMap::DrawsNewer() && Renderer();
}

/// The list of a chunk holds the plants of the density the player asked for: the card draws all of it, but for what the distance takes away.
GrassSettings ReadSettings(float distance) {
    GrassSettings settings;
    settings.groundEffectDist = distance;
    settings.groundEffectFade = GroundPlantsFade(s_fade->m_floatValue, settings.groundEffectDist);
    settings.farDensity = static_cast<uint32_t>(s_farDensity->m_intValue);
    settings.thinFrom = s_thinFrom->m_floatValue;
    settings.sunShadows = s_shadows->m_intValue != 0;
    settings.lamps = s_lamps->m_intValue != 0;
    // The lamps light no plant that is farther.
    const float texels = s_lampSize->m_floatValue * std::min(settings.groundEffectDist, GROUND_PLANTS_NEAR) / LAMP_SIZE_DISTANCE;
    settings.lampPictureSize = std::clamp(static_cast<uint32_t>(std::ceil(texels / LAMP_SIZE_STEP)) * LAMP_SIZE_STEP, SMALLEST_GRASS_LAMP_PICTURE, LARGEST_GRASS_LAMP_PICTURE);
    return settings;
}

bool IsFar() {
    return s_distance > GROUND_PLANTS_NEAR;
}

/// The settings of a distance they count for.
GrassSettings HoldNear(GrassSettings settings) {
    settings.groundEffectDist = std::min(settings.groundEffectDist, GROUND_PLANTS_NEAR);
    return settings;
}

/// The density of a chunk that near. Past GROUND_PLANTS_NEAR at least that of its nearest plants: the card finds that of each.
uint32_t FindDensity(const GrassSettings& settings, const GrassThinning& thinning, float distance) {
    if (distance < GROUND_PLANTS_NEAR || !(distance < settings.groundEffectDist)) {
        return GrassDensityAt(HoldNear(settings), distance);
    }

    const uint32_t steps = static_cast<uint32_t>(std::ceil(std::min(thinning.LimitAt(distance), thinning.density) * static_cast<float>(GRASS_DENSITY_STEPS)));
    return steps * GRASS_DENSITY_STEP;
}

GrassThinning FindThinning(const GrassSettings& settings) {
    if (!(settings.groundEffectDist > GROUND_PLANTS_NEAR)) {
        return {};
    }

    return { GROUND_PLANTS_NEAR, static_cast<float>(GrassDensityAt(HoldNear(settings), std::nextafter(GROUND_PLANTS_NEAR, 0.0f))) / static_cast<float>(GRASS_FULL_DENSITY) };
}

/// The density a chunk is to be planted up to, whatever the settings thin out: what is needed one chunk nearer.
uint32_t FindPlanted(float distance) {
    distance -= GRASS_CHUNK_SIDE;

    if (!IsFar() || distance <= GROUND_PLANTS_NEAR) {
        return GRASS_FULL_DENSITY;
    }

    const float needed = GrassThinning{ GROUND_PLANTS_NEAR }.LimitAt(distance) * static_cast<float>(GRASS_FULL_DENSITY);
    const auto* const found = std::ranges::find_if(PLANTED_DENSITIES, [needed](uint32_t density) { return static_cast<float>(density) >= needed; });
    return found != std::end(PLANTED_DENSITIES) ? *found : GRASS_FULL_DENSITY;
}

uint32_t KeyOf(const CMapChunk& chunk) {
    return static_cast<uint32_t>(chunk.cOffset.x) | static_cast<uint32_t>(chunk.cOffset.y) << 16;
}

/// What the renderer was given is gone.
void ForgetAll() {
    s_models.clear();
    s_kept.clear();
    s_keptPlants = 0;
}

void ReleaseNewerPlants() {
    for (auto& [row, plant] : s_newerPlants) {
        if (plant.texture) {
            HandleClose(static_cast<HOBJECT>(static_cast<void*>(plant.texture)));
        }

        if (plant.model) {
            plant.model->Release();
        }
    }

    s_newerPlants.clear();
}

/// Lets go of what the card has of a chunk. @return whether there were plants
bool Drop(GrassRenderer& renderer, uint32_t key) {
    const auto kept = s_kept.find(key);

    if (kept == s_kept.end()) {
        return false;
    }

    const bool isAnyGone = kept->second.chunk != GrassRenderer::NONE;

    if (isAnyGone) {
        renderer.RemoveChunk(kept->second.chunk);
    }

    s_keptPlants -= kept->second.plants;
    s_kept.erase(kept);
    return isAnyGone;
}

/// Has the plants of a chunk of the view in place of what there was of it.
void Replace(GrassRenderer& renderer, uint32_t key, const Kept& kept) {
    if (const auto former = s_kept.find(key); former != s_kept.end()) {
        s_viewPlants -= former->second.plants;
        Drop(renderer, key);
    }

    s_kept[key] = kept;
    s_keptPlants += kept.plants;
    s_viewPlants += kept.plants;
}

/// Lets go of chunks out of view, those seen last at the end, until no more plants and chunks than these are kept. @return whether one went
bool DropUnseen(GrassRenderer& renderer, uint32_t plants, size_t chunks) {
    s_unseen.clear();

    for (const auto& [key, kept] : s_kept) {
        if (kept.seen != s_view) {
            s_unseen.push_back({ s_view - kept.seen, key });
        }
    }

    std::ranges::sort(s_unseen, std::greater());
    bool isAnyGone = false;

    for (const auto& [age, key] : s_unseen) {
        if (s_keptPlants <= plants && s_kept.size() <= chunks) {
            break;
        }

        isAnyGone |= Drop(renderer, key);
    }

    return isAnyGone;
}

// ---------------------------------------------------------------------------------------------------------------
// The newer rows
// ---------------------------------------------------------------------------------------------------------------

/// Null for a row that is not there. A place of an effect that is not used names no row.
const NewerPlant* FindNewerPlant(uint32_t row) {
    const auto found = s_newerPlants.find(row);

    if (found != s_newerPlants.end()) {
        return &found->second;
    }

    const GroundEffectDoodadRow* const values = g_table<GroundEffectDoodadRow>.FindNewer(row);

    if (!values) {
        return nullptr;
    }

    NewerPlant& plant = s_newerPlants[row];
    plant.flags = values->flags;
    plant.sway = values->animScale;
    plant.push = values->pushScale;
    plant.file = values->model && CMap::ModelIsThere(values->model) ? values->model : 0;

    if (plant.file) {
        plant.AskModel();
    }

    return &plant;
}

/// Asks for the picture once the file of the model is read. @return false while something of it is on its way
bool LoadNewerPlant(uint32_t row) {
    FindNewerPlant(row);
    const auto found = s_newerPlants.find(row);

    if (found == s_newerPlants.end() || found->second.IsDone()) {
        return true;
    }

    NewerPlant& plant = found->second;

    if (!plant.model && static_cast<int32_t>(FrameTime::s_curTimeMs - plant.askedAgain) >= 0) {
        plant.AskModel();
    }

    if (!plant.model) {
        return plant.IsDone();
    }

    if (!plant.model->IsLoaded(0, 0) || !plant.model->EnsureInitialized()) {
        return plant.IsDone();
    }

    const ModelData& data = plant.model->m_shared->Model();
    plant.texture = data.textures.empty() ? nullptr : CMap::LoadTexture(data.File(data.textures[0].file));

    if (!plant.texture) {
        // It has nothing to be drawn with.
        plant.model->Release();
        plant.model = nullptr;
        plant.file = 0;
    }

    return true;
}

const GroundEffectTextureRow* FindEffect(const TerrainLayer& layer) {
    return layer.effect ? g_table<GroundEffectTextureRow>.FindNewer(layer.effect) : nullptr;
}

/// Whether only the older rows know what grows on a layer.
bool HasOlderPlants(const CMapChunk& chunk) {
    return std::ranges::any_of(chunk.tile->Layers(*chunk.data), [](const TerrainLayer& layer) { return layer.effect && !FindEffect(layer) && g_table<GroundEffectTextureRow>.FindStock(static_cast<int32_t>(layer.effect)); });
}

/// Whether this is so of the model of any older row of a chunk. The game sets no plant on it before all of them are there.
bool IsAnyGameModel(const CMapChunk& chunk, bool (*is)(uint32_t row)) {
    return std::ranges::any_of(chunk.tile->Layers(*chunk.data), [is](const TerrainLayer& layer) {
        const GroundEffectTextureRow* const effect = layer.effect ? g_table<GroundEffectTextureRow>.FindStock(static_cast<int32_t>(layer.effect)) : nullptr;
        return effect && std::ranges::any_of(effect->doodadId, [is](uint32_t row) { return row && is(row); });
    });
}

/// Whether both newer tables are there: without one of them the older rows say all.
bool HasNewerRows() {
    return !g_table<GroundEffectTextureRow>.NewerRows().empty() && !g_table<GroundEffectDoodadRow>.NewerRows().empty();
}

/// Asks for all models of the newer rows a chunk may need. @return whether all are there, or will never be
bool HasNewerPlants(const CMapChunk& chunk) {
    bool isReady = true;

    for (const TerrainLayer& layer : chunk.tile->Layers(*chunk.data)) {
        const GroundEffectTextureRow* const effect = FindEffect(layer);

        for (uint32_t i = 0; effect && i < GroundEffectTextureRow::DOODADS; i++) {
            isReady &= LoadNewerPlant(effect->doodadId[i]);
        }
    }

    return isReady;
}

/**
 * Found once a frame. When the answer changes, the plants of all chunks are to be made again, those of the game or these: the world does it
 * before it culls the next frame.
 */
bool TakesRows() {
    const int32_t now = g_theGxDevicePtr->m_frameCount;

    if (s_takesRowsFrame != now) {
        s_takesRowsFrame = now;
        const bool takes = CMap::s_map.filesByNumber && GrassDraw::IsTaken() && HasNewerRows();

        if (takes != s_takesRows) {
            s_takesRows = takes;
            CDetailDoodad::s_bPoolsDirty = 1;
        }
    }

    return s_takesRows;
}

// ---------------------------------------------------------------------------------------------------------------
// The plants of a chunk
// ---------------------------------------------------------------------------------------------------------------

/// The number the renderer has for the model of a row, given now if it has none. Nothing: without room for it now.
std::optional<uint32_t> FindModel(GrassRenderer& renderer, uint32_t row, bool isNewer) {
    const auto found = std::ranges::find_if(s_models, [&](const Doodad& model) { return model.Is(row, isNewer); });

    if (found != s_models.end()) {
        return static_cast<uint32_t>(found - s_models.begin());
    }

    CM2Model* model = nullptr;
    float sway = 1.0f;

    if (isNewer) {
        const auto plant = s_newerPlants.find(row);
        model = plant != s_newerPlants.end() && plant->second.texture ? plant->second.model : nullptr;
        sway = model ? plant->second.sway : sway;
    } else {
        const CDetailDoodadData* const data = CDetailDoodad::s_doodadList[row];
        model = data->model;
        // What lies on the ground stands still: bones, stones, leaves.
        sway = data->groundEffectDoodad->flags & GROUND_EFFECT_DOODAD_ALIGN_TO_TERRAIN ? 0.0f : sway;
    }

    if (!model || !model->EnsureInitialized() || !model->m_shared->GetGeometry()) {
        return GRASS_NO_MODEL;
    }

    const ModelGeometryStore& geometry = *model->m_shared->GetGeometry();
    s_vertices.clear();

    for (const ModelVertex& vertex : geometry.Vertices()) {
        GrassVertex& to = s_vertices.emplace_back();
        to.place = { vertex.position.x, vertex.position.y, vertex.position.z };
        to.texture = { vertex.texCoords[0].x, vertex.texCoords[0].y };
        to.sways = GrassSways(vertex.position.z) ? 1.0f : 0.0f;
        to.sway = sway;
        to.second = { vertex.texCoords[1].x, vertex.texCoords[1].y };
    }

    const size_t vertices = s_vertices.size();

    // Of a file that is not right its plants alone are missing.
    if (!vertices || geometry.Indices().size() < 3 || std::ranges::any_of(geometry.Indices(), [vertices](uint16_t index) { return index >= vertices; })) {
        return GRASS_NO_MODEL;
    }

    // The game shows both sides of the plants of its own rows, whatever their files say.
    const ModelSkin* const skin = model->m_shared->GetSkin();
    const std::span<const ModelFileMaterial> materials = model->m_shared->Model().materials;
    const uint16_t material = skin && !skin->batches.empty() ? skin->batches[0].material : 0;
    const bool isOneSided = isNewer && material < materials.size() && !(materials[material].flags & ModelFileMaterial::F_TWO_SIDED);
    const uint32_t number = renderer.AddModel({ s_vertices, geometry.Indices(), isOneSided });

    if (number == GrassRenderer::NONE) {
        return std::nullopt;
    }

    s_models.resize(std::max(s_models.size(), static_cast<size_t>(number) + 1));
    s_models[number] = { row, isNewer, true };
    return number;
}

const TerrainLayer* LayerAt(const CMapChunk& chunk, uint32_t row, uint32_t column) {
    return chunk.tile->PredominantLayer(*chunk.data, column, row);
}

/**
 * Adds the plants the game set in a chunk, a list for each texture. How far each comes in its own list is when it goes as grass gets thinner,
 * so the lists are gone through side by side.
 *
 * @param upTo  only the plants that come under this density
 */
void ListGamePlants(const CDetailDoodadInst& inst, uint32_t upTo, Doodads& doodads, std::vector<GrassPlant>& list) {
    for (const CDetailDoodadInstBatch& batch : inst.batches) {
        const uint32_t count = batch.m_adds.Count();
        const std::span<const CDetailDoodadInstAdd> adds(batch.m_adds.m_data, count);
        // The plants of a triangle that lean with it are all turned as its first one.
        uint32_t cell = UINT32_MAX;
        std::array<std::optional<float>, 4> turns;

        for (uint32_t i = 0; i < count; i++) {
            const CDetailDoodadInstAdd& add = adds[i];
            const uint32_t place = add.m_triIndex / 4u;
            const uint32_t density = i * GRASS_FULL_DENSITY / count;

            if (density >= upTo) {
                break;
            }

            // The newer rows say what grows there.
            if (const TerrainLayer* const layer = s_takesRows ? LayerAt(*inst.chunk, place / GRASS_CELLS, place % GRASS_CELLS) : nullptr; layer && FindEffect(*layer)) {
                continue;
            }

            auto doodad = std::ranges::find_if(doodads, [&](const Doodad& one) { return one.isUsed && one.Is(add.m_doodadId, false); });

            if (doodad == doodads.end()) {
                doodad = std::ranges::find(doodads, false, &Doodad::isUsed);

                if (doodad == doodads.end()) {
                    continue;
                }

                *doodad = { add.m_doodadId, false, true };
            }

            GrassPlant plant;
            plant.row = static_cast<uint8_t>(place / GRASS_CELLS);
            plant.column = static_cast<uint8_t>(place % GRASS_CELLS);
            plant.doodad = static_cast<uint8_t>(doodad - doodads.begin());
            plant.density = static_cast<uint8_t>(density);
            plant.down = std::clamp(-add.m_position.x - static_cast<float>(plant.row) * GRASS_CELL_SIDE, 0.0f, GRASS_CELL_SIDE);
            plant.across = std::clamp(-add.m_position.y - static_cast<float>(plant.column) * GRASS_CELL_SIDE, 0.0f, GRASS_CELL_SIDE);
            plant.turn = add.m_rotation;
            plant.size = add.m_scale;

            if (CDetailDoodad::s_doodadList[add.m_doodadId]->groundEffectDoodad->flags & GROUND_EFFECT_DOODAD_ALIGN_TO_TERRAIN) {
                if (place != cell) {
                    cell = place;
                    turns = {};
                }

                std::optional<float>& turn = turns[add.m_triIndex % 4u];
                turn = turn.value_or(add.m_rotation);
                plant.turn = *turn;
            }

            list.push_back(plant);
        }
    }
}

/// The plants the newer rows name for a chunk, those that come under a density. Row i of layer n is number n * GroundCover::DOODADS + i.
void ListNewerPlants(const CMapChunk& chunk, const GrassChunk& ground, uint32_t upTo, Doodads& doodads, std::vector<GrassPlant>& list) {
    GroundCover cover;
    std::array<GroundCover::Effect, GroundCover::LAYERS> effects;
    const std::span<const TerrainLayer> layers = chunk.tile->Layers(*chunk.data);

    for (uint32_t i = 0; i < std::min<size_t>(layers.size(), effects.size()); i++) {
        const GroundEffectTextureRow* const values = FindEffect(layers[i]);

        if (!values) {
            continue;
        }

        GroundCover::Effect& effect = effects[i];
        effect.density = values->density;

        for (uint32_t doodad = 0; doodad < GroundCover::DOODADS; doodad++) {
            const uint32_t row = values->doodadId[doodad];
            doodads[i * GroundCover::DOODADS + doodad] = { row, true, true };
            effect.doodads[doodad] = { s_newerPlants.contains(row), 1.0f - SIZE_SPREAD, 1.0f + SIZE_SPREAD };
            effect.weights[doodad] = static_cast<float>(values->doodadWeight[doodad]);
        }

        cover.effects[i] = &effect;
    }

    for (uint32_t row = 0; row < GRASS_CELLS; row++) {
        for (uint32_t column = 0; column < GRASS_CELLS; column++) {
            const TerrainLayer* const layer = LayerAt(chunk, row, column);
            const uint32_t bit = 1u << column;
            cover.layers[row][column] = layer ? static_cast<uint8_t>(layer - layers.data()) : static_cast<uint8_t>(GroundCover::LAYERS);
            cover.holes[row] = static_cast<uint8_t>(cover.holes[row] | (chunk.IsHole(static_cast<int32_t>(column), static_cast<int32_t>(row)) ? bit : 0));
            cover.empty[row] = static_cast<uint8_t>(cover.empty[row] | (TerrainIsHole(chunk.data->noGrass, column, row) ? bit : 0));
        }
    }

    // A lower density is the start of the list of the full one.
    const uint32_t density = static_cast<uint32_t>(std::clamp(CDetailDoodad::s_density, 1, static_cast<int32_t>(GRASS_FULL_DENSITY)));
    SetGroundPlants(ground, cover, GRASS_FULL_DENSITY, list, (density * upTo + GRASS_FULL_DENSITY - 1) / GRASS_FULL_DENSITY);

    for (GrassPlant& plant : list) {
        plant.density = static_cast<uint8_t>(plant.density * GRASS_FULL_DENSITY / density);
    }
}

/// Gives the card the plants of a chunk up to a density. What it had of the chunk goes once they are there.
Planting Plant(GrassRenderer& renderer, CDetailDoodadInst& inst, uint32_t upTo) {
    CMapChunk& chunk = *inst.chunk;

    if (s_takesRows && !HasNewerPlants(chunk)) {
        return Planting::Later;
    }

    // A far chunk of the game's plants: they are set for this alone, and their memory is given back.
    const bool isBare = inst.isBare && chunk.layers.size() && (!s_takesRows || HasOlderPlants(chunk));

    if (isBare) {
        chunk.CreateDetailDoodads();

        if (inst.isBare) {
            // Without one of its models the chunk has no plant near the eye either.
            const bool isRefused = IsAnyGameModel(chunk, CDetailDoodad::IsRefused);

            if (!isRefused && !IsAnyGameModel(chunk, CDetailDoodad::IsAbsent)) {
                return Planting::Later;
            }

            Kept none;
            none.seen = s_view;
            none.density = GRASS_FULL_DENSITY;
            none.isForNow = !isRefused;
            none.askedAgain = FrameTime::s_curTimeMs + CDetailDoodadData::ASKED_AGAIN_AFTER;
            Replace(renderer, KeyOf(chunk), none);
            return isRefused ? Planting::Done : Planting::Later;
        }

        for (const CDetailDoodadInstBatch& batch : inst.batches) {
            s_counts.set += batch.m_adds.Count();
        }
    }

    GrassChunk ground;
    ground.column = static_cast<uint32_t>(chunk.cOffset.x);
    ground.row = static_cast<uint32_t>(chunk.cOffset.y);
    ground.corner = { chunk.topLeftCoords.x, chunk.topLeftCoords.y, chunk.topLeftCoords.z };
    ground.heights = std::span<const float>(chunk.height, chunk.height ? GRASS_CHUNK_VERTICES : 0);
    std::array<std::array<uint8_t, 3>, GRASS_CHUNK_VERTICES> colours;

    if (chunk.vertexShading) {
        for (uint32_t i = 0; i < colours.size(); i++) {
            const CImVector& colour = chunk.vertexShading[i];
            colours[i] = { colour.r, colour.g, colour.b };
        }

        ground.colours = colours;
    }

    Doodads rows;
    Kept kept;
    kept.seen = s_view;
    kept.density = upTo;
    s_list.clear();

    if (s_takesRows) {
        ListNewerPlants(chunk, ground, upTo, rows, s_list);
    }

    ListGamePlants(inst, upTo, rows, s_list);
    std::ranges::stable_sort(s_list, {}, &GrassPlant::density);

    if (isBare) {
        inst.Strip();
    } else {
        s_counts.set += static_cast<uint32_t>(s_list.size());
    }

    if (s_list.empty()) {
        Replace(renderer, KeyOf(chunk), kept);
        return Planting::Done;
    }

    std::array<GrassDoodad, GRASS_MAX_RUNS> doodads;

    for (const GrassPlant& plant : s_list) {
        GrassDoodad& doodad = doodads[plant.doodad];

        if (doodad.model != GRASS_NO_MODEL) {
            continue;
        }

        const Doodad& named = rows[plant.doodad];
        const std::optional<uint32_t> model = FindModel(renderer, named.row, named.isNewer);

        if (!model) {
            return renderer.IsFull() ? Planting::NoRoom : Planting::Later;
        }

        doodad.model = *model;
        doodad.flags = named.isNewer ? s_newerPlants[named.row].flags : CDetailDoodad::s_doodadList[named.row]->groundEffectDoodad->flags;
        doodad.push = named.isNewer ? s_newerPlants[named.row].push : 0.0f;
    }

    // The ground shows the shadow of its file only with the flag, and the plants are lit as it is.
    const uint8_t* const shadow = chunk.data->flags & TerrainChunk::F_SHADOWS ? chunk.shadowMap : nullptr;

    for (GrassPlant& plant : s_list) {
        const bool isShaded = IsInStoredShadow(shadow, chunk.tile->weightsShift, static_cast<float>(plant.row) * GRASS_CELL_SIDE + plant.down, static_cast<float>(plant.column) * GRASS_CELL_SIDE + plant.across);
        plant.sun = isShaded ? 0.0f : 1.0f;
    }

    ground.doodads = doodads;
    s_plants.resize(s_list.size());
    std::array<GrassRun, GRASS_MAX_RUNS> runs;
    GrassPlanted planted;

    if (!PlantGrass(ground, s_list, {}, s_plants, runs, planted) || !planted.plants) {
        Replace(renderer, KeyOf(chunk), kept);
        return Planting::Done;
    }

    const std::span<GrassInstance> plants = std::span(s_plants).first(planted.plants);
    RankGroundPlants(std::span(runs).first(planted.runs), plants);
    // No lamp lights what is far.
    const bool hasGround = chunk.normals && upTo == GRASS_FULL_DENSITY;
    const std::span<const float> heights = hasGround ? ground.heights : std::span<const float>();
    const std::span<const int8_t> normals(chunk.normals, hasGround ? 3 * GRASS_CHUNK_VERTICES : 0);
    kept.chunk = renderer.AddChunk({ ground.corner, plants, std::span(runs).first(planted.runs), GRASS_FULL_DENSITY, heights, normals });

    if (kept.chunk == GrassRenderer::NONE) {
        return renderer.IsFull() ? Planting::NoRoom : Planting::Later;
    }

    kept.plants = planted.plants;

    Replace(renderer, KeyOf(chunk), kept);
    return Planting::Done;
}

/// How far the farthest chunk of the view is that has plants.
float FindFarthest() {
    auto& list = CWorldScene::sortTable.visDetailDoodadList;
    float farthest = 0.0f;

    for (CDetailDoodadInst* inst = list.Head(); inst; inst = list.Next(inst)) {
        if (const auto kept = s_kept.find(KeyOf(*inst->chunk)); kept != s_kept.end() && kept->second.plants) {
            farthest = std::max(farthest, inst->chunk->distToCamera);
        }
    }

    return farthest;
}

/**
 * Gives the card the plants of the chunks of a view it does not have, or not up to the density it needs now, the nearest first.
 *
 * @return false without room for all of them
 */
bool PlantMissing(GrassRenderer& renderer) {
    std::ranges::stable_sort(s_missing, {}, [](const CDetailDoodadInst* inst) { return inst->chunk->distToCamera; });
    const uint32_t now = FrameTime::s_curTimeMs;
    const bool isHeld = s_room.IsHeld(now) || s_room.IsMakingRoom();
    const float fade = GroundPlantsFade(s_fade->m_floatValue, std::min(s_distance, GROUND_PLANTS_NEAR));
    bool hasRoom = !isHeld;
    GrassTurn turn;

    for (CDetailDoodadInst* const inst : s_missing) {
        const float distance = inst->chunk->distToCamera;
        const bool isFaded = distance > fade;
        Planting planting = Planting::Later;

        // Those that started to fade, and all past GROUND_PLANTS_NEAR, wait for their turn.
        if (hasRoom && !(isFaded && turn.IsOver(s_counts.set))) {
            planting = Plant(renderer, *inst, FindPlanted(distance));
            hasRoom = planting != Planting::NoRoom;

            if (distance >= GROUND_PLANTS_NEAR) {
                turn.CountFar(planting == Planting::Later);
            }
        }

        // What it has of a chunk is drawn until there is more.
        if (planting != Planting::Done && !s_kept.contains(KeyOf(*inst->chunk))) {
            (isFaded ? s_counts.fadedWaiting : s_counts.waiting)++;
        }
    }

    if (!hasRoom && !isHeld) {
        const uint32_t kept = s_keptPlants;
        const bool isAnyGone = DropUnseen(renderer, 0, 0);

        if (IsFar() && !isAnyGone) {
            s_room.RefuseFar(now, kept, FindFarthest());
        } else {
            s_room.RefusePlants(now, kept, isAnyGone);
        }
    }

    return hasRoom;
}

CGxTex* FindPicture(const Doodad& model) {
    HTEXTURE texture = nullptr;

    if (!model.isNewer) {
        texture = CDetailDoodad::s_doodadList[model.row]->texture;
    } else if (const auto plant = s_newerPlants.find(model.row); plant != s_newerPlants.end()) {
        texture = plant->second.texture;
    }

    return texture ? TextureGetGxTex(texture, 0, nullptr) : nullptr;
}

/// The chunks of s_shown, the pictures of the models and the wind.
void FillView(GrassView& view) {
    s_pictures.clear();

    for (const Doodad& model : s_models) {
        s_pictures.push_back(FindPicture(model));
    }

    view.moment.wind = s_wind->m_intValue ? 1.0f : 0.0f;
    // Without any wind the programs still have a plant sway a little: only a time that does not go on stops it.
    view.moment.time = view.moment.wind > 0.0f ? FrameTime::s_curTimeMs / 1000.0 : 0.0;
    view.chunks = s_shown;
    view.pictures = s_pictures;
}

/// A number made of all lamps that reach the grass. 0: none does.
uint64_t StampLamps(std::span<const Lamp> lamps, float distance) {
    constexpr uint64_t START = 14695981039346656037u;
    constexpr uint64_t PRIME = 1099511628211u;
    uint64_t stamp = 0;

    for (const Lamp& lamp : lamps) {
        if (std::hypot(lamp.place.x, lamp.place.y, lamp.place.z) - lamp.end > distance) {
            continue;
        }

        const float values[] = { lamp.place.x, lamp.place.y, lamp.place.z, lamp.colour.x, lamp.colour.y, lamp.colour.z, lamp.start, lamp.end, lamp.cone ? 1.0f : 0.0f,
            lamp.direction.x, lamp.direction.y, lamp.direction.z, lamp.innerAngle, lamp.outerAngle, lamp.edgePower };
        stamp = stamp ? stamp : START;

        for (const float value : values) {
            stamp = (stamp ^ std::bit_cast<uint32_t>(value)) * PRIME;
        }
    }

    return stamp;
}

} // namespace

void GrassDraw::Register() {
    s_fade = Add("groundEffectFade", "With the newer grass: how far away the grass starts to fade, never farther than 0.85 of groundEffectDist. For a distance of 320: where the grass goes farther, the fade does as well", "280", CVarLimits::Between(0.0f, GROUND_PLANTS_NEAR));
    s_farDensity = Add("modernGrassFarDensity", "With the newer grass: how much of the grass is left at groundEffectDist (0-256), from modernGrassThinFrom of the way on. 256 for all of it", "256", CVarLimits::Whole(0, static_cast<int32_t>(GRASS_FULL_DENSITY)));
    s_thinFrom = Add("modernGrassThinFrom", "With modernGrassFarDensity under 256: from which part of groundEffectDist on there is less and less grass (0-1). At once", "0.5", CVarLimits::Between(GRASS_THIN_FROM_BOUNDS.least, GRASS_THIN_FROM_BOUNDS.most));
    s_shadows = Add("modernGrassShadows", "With the newer grass: the grass is in the shadow of what stands in the sun (0-1)", "1", CVarLimits::Switch());
    s_lamps = Add("modernGrassLamps", "With the newer grass: the lamps light the grass (0-1)", "1", CVarLimits::Switch());
    s_lampSize = Add("modernGrassLampSize", "With modernGrassLamps: how fine their light on the grass is (64-1024), in points for a groundEffectDist of 320", "1024", CVarLimits::Whole(static_cast<int32_t>(SMALLEST_GRASS_LAMP_PICTURE), MOST_LAMP_SIZE));
    s_wind = Add("grassWind", "With the newer grass: the wind moves the grass (0-1)", "1", CVarLimits::Switch());
}

void GrassDraw::Destroy() {
    ReleaseNewerPlants();
    ForgetAll();
    s_memory = 0;
}

void GrassDraw::Unload() {
    if (GrassRenderer* const renderer = Renderer()) {
        renderer->Clear();
    }

    GrassDraw::Clear();
    ForgetAll();
    ReleaseNewerPlants();
    s_takesRows = false;
}

void GrassDraw::Clear() {
    GrassRenderer* const renderer = Renderer();

    for (const auto& [key, kept] : s_kept) {
        if (renderer && kept.chunk != GrassRenderer::NONE && renderer->Memory() == s_memory) {
            renderer->RemoveChunk(kept.chunk);
        }
    }

    s_kept.clear();
    s_keptPlants = 0;
    s_room = {};
}

void GrassDraw::StartView() {
    s_view++;
    s_counts = {};

    // Who chooses another distance has the card asked again.
    if (s_asked != CWorld::detailDoodadDist) {
        s_asked = CWorld::detailDoodadDist;
        s_room = {};
    }

    s_distance = s_room.ReachAt(FrameTime::s_curTimeMs, GroundPlantsReach(s_asked, World::farClip));
}

float GrassDraw::Distance() {
    return s_distance;
}

bool GrassDraw::IsTaken() {
    const int32_t now = g_theGxDevicePtr->m_frameCount;

    if (s_isTakenFrame != now) {
        s_isTakenFrame = now;
        bool isTaken = IsWanted();

        // The grass waits for the programs, but stays while another choice of these is on its way.
        if (isTaken) {
            const bool isReady = Renderer()->HasPrograms(ReadSettings(s_distance));
            isTaken = isReady || (s_isTaken && !Renderer()->IsRefused());
        }

        s_isTaken = isTaken;
    }

    return s_isTaken;
}

bool GrassDraw::Keep(CMapChunk& chunk) {
    const bool takesRows = TakesRows();
    // The game draws none of these: its plants are set in one when its turn comes (Plant).
    const bool isFar = IsFar() && chunk.distToCamera >= GROUND_PLANTS_NEAR;

    if (!takesRows && !isFar) {
        return false;
    }

    if (!chunk.detailDoodadInst || (chunk.detailDoodadInst->isBare && !isFar)) {
        if (!isFar && HasOlderPlants(chunk)) {
            return false;
        }

        if (!chunk.detailDoodadInst) {
            chunk.detailDoodadInst = CDetailDoodad::AllocInst();
            chunk.detailDoodadInst->chunk = &chunk;
        }

        chunk.detailDoodadInst->isBare = isFar;
    }

    CWorldScene::AddChunkToSortList(chunk.detailDoodadInst);
    return true;
}

bool GrassDraw::Draw() {
    auto& list = CWorldScene::sortTable.visDetailDoodadList;
    GrassRenderer* const renderer = Renderer();

    if (renderer && renderer->Memory() != s_memory) {
        ForgetAll();
        ReleaseNewerPlants();
        s_memory = renderer->Memory();
        s_room.ForgetLimit();
    }

    for (CDetailDoodadInst* inst = list.Head(); inst; inst = list.Next(inst)) {
        s_counts.chunks++;
    }

    s_counts.isFormer = s_counts.chunks != 0;

    if (!list.Head() || !IsWanted()) {
        return false;
    }

    s_missing.clear();
    s_viewPlants = 0;
    GrassView view;
    view.settings = ReadSettings(s_distance);
    view.thinning = FindThinning(view.settings);
    const uint32_t now = FrameTime::s_curTimeMs;

    for (CDetailDoodadInst* inst = list.Head(); inst; inst = list.Next(inst)) {
        // The settings leave nothing of the grass out there.
        if (inst->chunk->distToCamera >= GROUND_PLANTS_NEAR && !FindDensity(view.settings, view.thinning, inst->chunk->distToCamera)) {
            Drop(*renderer, KeyOf(*inst->chunk));
            continue;
        }

        if (const auto kept = s_kept.find(KeyOf(*inst->chunk)); kept != s_kept.end()) {
            kept->second.seen = s_view;
            s_viewPlants += kept->second.plants;

            // Once the game has set its plants, near the eye, they are there.
            const bool isOver = kept->second.isForNow && (!inst->isBare || static_cast<int32_t>(now - kept->second.askedAgain) >= 0);

            if (isOver || kept->second.density < FindPlanted(inst->chunk->distToCamera)) {
                s_missing.push_back(inst);
            }
        } else {
            s_missing.push_back(inst);
        }
    }

    // Without room the view of an older map is the game's as a whole, and stays so. What the newer rows name is not in the game: the card
    // draws what it has, and what lacks is not to wait. So it is with far grass, whose end only has to come nearer, and once it came all the
    // way: the card has the view then, and only takes a moment to be done with what went. A chunk that comes into view waits no longer than that.
    const auto isOnCard = [] { return s_takesRows || IsFar() || (s_room.IsCut() && s_viewPlants); };

    if (s_room.IsHeld(now) || s_room.IsMakingRoom()) {
        // What goes out of view leaves its room to what is asked for next.
        const bool isAnyGone = DropUnseen(*renderer, 0, 0);

        if (isAnyGone && (s_takesRows || IsFar())) {
            s_room.Shorten(now);
        }

        if (!isOnCard() || s_room.IsViewHeld()) {
            return false;
        }
    }

    if (!renderer->HasPrograms(view.settings)) {
        return false;
    }

    const CGxMatrixStack& toView = g_theGxDevicePtr->m_xforms[GxXform_View];
    const C44Matrix& matrix = toView.m_mtx[toView.m_level];

    if (!ModelFilePrograms::FindFrame(*World::s_m2Scene, matrix, view.frame)) {
        return false;
    }

    const bool hasRoom = s_missing.empty() || PlantMissing(*renderer);

    if (!hasRoom && !isOnCard()) {
        return false;
    }

    const uint32_t most = s_room.MostPlants(s_viewPlants, s_distance);
    const uint32_t mostChunks = GrassRoom::MostChunksUpTo(s_distance);

    if (s_keptPlants > most || s_kept.size() > mostChunks) {
        DropUnseen(*renderer, most / 8 * 7, mostChunks / 8 * 7);
    }

    if (view.settings.lamps) {
        view.lampStamp = StampLamps(ViewFrame::OfView(matrix).Lamps(), std::min(s_distance, GROUND_PLANTS_NEAR));
        view.hasLamps = view.lampStamp != 0;
    }

    while (true) {
        view.thinning = FindThinning(view.settings);
        view.values.lampSpan = IsFar() ? 2.0f * GROUND_PLANTS_NEAR : 0.0f;
        s_shown.clear();

        for (CDetailDoodadInst* inst = list.Head(); inst; inst = list.Next(inst)) {
            const uint32_t density = FindDensity(view.settings, view.thinning, inst->chunk->distToCamera);

            if (const auto kept = s_kept.find(KeyOf(*inst->chunk)); density && kept != s_kept.end() && kept->second.chunk != GrassRenderer::NONE) {
                s_shown.push_back({ kept->second.chunk, density });
            }
        }

        FillView(view);

        if (renderer->Prepare(view)) {
            break;
        }

        if (!renderer->IsFull()) {
            return false;
        }

        DropUnseen(*renderer, 0, 0);

        if (!IsFar()) {
            s_room.RefuseView(now);
            return false;
        }

        // Rather a shorter view than none.
        constexpr float SHORTER = 0.8f;
        const float refused = std::exchange(s_distance, std::max(s_distance * SHORTER, GROUND_PLANTS_NEAR));
        s_room.CutFar(now, refused, s_distance);
        view.settings = ReadSettings(s_distance);
    }

    // A chunk that is drawn with the plants it has, but has no room for those it needs, is counted in neither.
    s_room.Accept(now, hasRoom && !s_counts.waiting && !s_counts.fadedWaiting);

    // The buffers the game has drawn it with, if it did, are of no more use.
    for (CDetailDoodadInst* inst = list.Head(); inst; inst = list.Next(inst)) {
        if (inst->HasBatches()) {
            inst->FreeBuffers();
        }
    }

    renderer->Draw();
    s_counts.isFormer = false;
    return true;
}

void GrassDraw::DrawMirrored(std::span<CMapChunk* const> chunks) {
    GrassRenderer* const renderer = Renderer();

    // Memory: what is kept is of a card that has it no more.
    if (!(CWorld::enables & Enables::Enable_DetailDoodads) || s_kept.empty() || !GrassDraw::IsTaken() || renderer->Memory() != s_memory) {
        return;
    }

    GrassView view;
    view.settings = ReadSettings(std::min(s_distance, GROUND_PLANTS_NEAR));
    view.isMirrored = true;
    s_shown.clear();

    for (const CMapChunk* const chunk : chunks) {
        const auto kept = s_kept.find(KeyOf(*chunk));

        if (kept == s_kept.end() || kept->second.chunk == GrassRenderer::NONE) {
            continue;
        }

        // What CMapChunk::distToCamera is for a chunk of the screen, which this one may not be.
        const float distance = CMath::sqrt_(NTempest::DistanceSquared(chunk->bbox, CWorldScene::s_activeWorldView));

        if (const uint32_t density = GrassDensityAt(view.settings, distance)) {
            s_shown.push_back({ kept->second.chunk, density });
        }
    }

    if (s_shown.empty()) {
        return;
    }

    C44Matrix toView;
    GxXformView(toView);
    FillView(view);

    if (ModelFilePrograms::FindFrame(*World::s_m2Scene, toView, view.frame) && renderer->Prepare(view)) {
        renderer->Draw();
    }
}

const GrassDraw::Counts& GrassDraw::LastView() {
    return s_counts;
}
