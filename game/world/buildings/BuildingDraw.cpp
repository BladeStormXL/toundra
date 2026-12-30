#include "game/world/buildings/BuildingDraw.h"

#include <algorithm>
#include <array>
#include <functional>
#include <iterator>
#include <optional>
#include <ranges>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>
#include "engine/console/IConsole.h"
#include "engine/graphics/device/BuildingFormulas.h"
#include "engine/graphics/device/CGxDevice.h"
#include "engine/graphics/device/Gx.h"
#include "engine/graphics/device/gpu-resources/CGxTex.h"
#include "engine/graphics/device/world-programs/Formulas.h"
#include "engine/graphics/shader-effects/CShaderEffect.h"
#include "engine/graphics/shader-effects/ShadowCache.h"
#include "engine/graphics/shader-effects/ShadowRecords.h"
#include "engine/graphics/textures/Texture.h"
#include "engine/math/C44Matrix.h"
#include "engine/math/c4vector.h"
#include "engine/math/geometry/CAaBox.h"
#include "engine/models/M2Light.h"
#include "engine/storm/storm.h"
#include "game/world/World.h"
#include "game/world/buildings/BuildingAmbient.h"
#include "game/world/buildings/BuildingData.h"
#include "game/world/buildings/BuildingScene.h"
#include "game/world/buildings/CMapObj.h"
#include "game/world/buildings/MapObjDef.h"
#include "game/world/buildings/MapObjGroup.h"
#include "game/world/buildings/StockBuildingLight.h"
#include "game/world/lighting/DayNight.h"
#include "game/world/lighting/DayNight__DNInfo.h"
#include "game/world/lighting/MapLight.h"
#include "game/world/map/CMap.h"
#include "game/world/map/Types.h"
#include "game/world/terrain/GroundDraw.h"
#include "game/world/terrain/ViewFogs.h"
#include "game/world/visibility/ScreenFogDraw.h"
#include "game/world/visibility/ScreenPassDraw.h"

namespace {

/** The lights a surface may be in. */
enum LIGHTING : uint32_t {
    OUTSIDE,
    OUTSIDE_UNLIT,
    INSIDE,
    INSIDE_WINDOW,
    /// Each vertex says how much of it is outside. The rest has the light of INSIDE.
    BETWEEN,
    BETWEEN_UNLIT,
    BETWEEN_WINDOW,
    LIGHTINGS,
};

/** A part as our own programs draw it. Its records are made once it is known that they do: the player's programs read none of them. */
struct OwnDraw {
    /// Null for a part of a stock building: no program of ours draws it.
    BuildingDrawData::Material* drawn = nullptr;
    /// Its number and the light it gives by itself, which are far from here by then.
    uint32_t material = 0;
    CImVector glow;
    /// In BuildingsInView::groups.
    uint32_t group = 0;
    LIGHTING lighting = OUTSIDE;
    bool isFogged = false;
    /// Once it was asked for. 0: there is no room.
    std::optional<uint32_t> instance;
    WorldDraw draw;
};

struct SeenThrough {
    /// Of its group, from the camera, and the place of the group among those of the frame.
    float distance;
    uint32_t group;
    OwnDraw draw;
    BuildingPart part;
    /// As in BuildingsInView::stockOf.
    uint32_t stock;
};

/** What is drawn while the program of a surface is not ready: it reads the same record, and no more than its first texture. */
constexpr uint32_t PLAIN = GXVK_FORMULA_BUILDING_ONE_LAYER;

struct PlacedBuilding {
    /// Relative to the camera.
    C44Matrix toWorld;
    /// The record of our own programs. 0: not yet, or there is no room.
    uint32_t object = 0;
    /// In the scene of the player's programs, and one more: 0 is not yet.
    uint32_t place = 0;
};

/** What the records of the parts of a placed group are made from, until the next Begin. */
struct OwnGroup {
    PlacedBuilding* building = nullptr;
    /// BuildingAmbient, for the scene of the player's programs too.
    CImVector room;
    /// The settings that were added for it, with fog and without. 0: not yet.
    uint32_t lights[LIGHTINGS][2] = {};
    /// The torches and the spells that reach it, in BuildingsInView::locals.
    uint32_t firstLocal = 0;
    uint32_t localCount = 0;
    bool isHighlighted = false;
    bool hasRoomFog = false;
};

/** A group of a stock building that the programs of the player's files are to draw, all of it or nothing. */
struct StockGroup {
    CMapObjDefGroup* placed = nullptr;
    /// The programs of the game have to draw it in this view.
    bool isLeft = false;
};

/** What the visible buildings of a frame have in common. */
struct BuildingsInView {
    uint32_t number = 0;
    /// Between Begin and End, and once one of the groups is for us.
    bool open = false;
    /// The records our own programs share are there.
    bool prepared = false;
    bool sceneAsked = false;
    bool isMirrored = false;
    /// Something was left out.
    bool refused = false;
    uint32_t view = 0;
    ShadowNumbers shadows;
    /// Until the next Begin, as groups, for DrawSeenThrough.
    std::unordered_map<const CMapObjDef*, PlacedBuilding> buildings;
    std::vector<OwnGroup> groups;
    /// Those the game gives its own programs. The lights themselves may have moved when a part is drawn.
    std::vector<GxVk::LocalLightGpu> locals;
    std::vector<OwnDraw> draws;
    /// Of each of the draws: the place of its group in stockGroups, and one more. 0 for one of a newer building.
    std::vector<uint32_t> stockOf;
    std::vector<SeenThrough> seenThrough;
    /// Until the next Begin, for DrawSeenThrough.
    std::vector<StockGroup> stockGroups;
    std::vector<CMapObjDefGroup*> left;
    BuildingDraw::StockCounts stockCounts;
    /// The programs of the player's files are asked: the scene is for them, and the parts are draws, then seenThrough.
    bool hasScene = false;
    /// The scene was opened for this view, by a building or by the passes: it holds until the next Begin, for who shares it.
    bool isSceneOpen = false;
    BuildingScene scene;
    std::vector<BuildingPart> parts;
    /// The part of the first of seenThrough.
    uint32_t firstPartSeenThrough = 0;
};

struct Placed {
    const CMapObjDef* def = nullptr;
    CMapObjDefGroup* group = nullptr;
    const CM2Lighting* lighting = nullptr;
    bool highlighted = false;
    uint32_t place = 0;
    /// Its place in BuildingsInView::groups, and one more. 0: not yet.
    uint32_t own = 0;
    /// Its lights in the scene, and one more: 0 is not yet.
    uint32_t sceneLights[LIGHTINGS] = {};
    /// The same of a stock building, by StockLightNumber.
    std::array<uint32_t, 64> stockLights = {};
    /// As in BuildingsInView::stockOf, once it is there.
    uint32_t stock = 0;
    /// As in BuildingDraw::SetLevel.
    float share = 1.0f;
    float paneShare = 1.0f;
};

BuildingsInView s_frame;
Placed s_placed;
bool s_enabled = true;
bool s_playersPrograms = true;

void Set(GxVk::float3& target, const C3Vector& value) {
    target[0] = value.x;
    target[1] = value.y;
    target[2] = value.z;
}

void Set(GxVk::float3& target, const CImVector& color) {
    const C4Vector value(color);
    target[0] = value.x;
    target[1] = value.y;
    target[2] = value.z;
}

/**
 * Opens the scene for the programs of the player's files when the first group for them comes.
 *
 * @return false when the player has none
 */
bool OpenScene() {
    if (!s_frame.sceneAsked) {
        s_frame.sceneAsked = true;
        BuildingRenderer* const players = s_playersPrograms ? g_theGxDevicePtr->Buildings() : nullptr;
        s_frame.hasScene = players && players->HasPrograms();

        if (s_frame.hasScene) {
            C44Matrix view;
            GxXformView(view);
            s_frame.scene.Open(view, s_frame.isMirrored);
            s_frame.isSceneOpen = true;
        }
    }

    return s_frame.hasScene;
}

/** What the newer groups of a frame share, added when the first of them comes: most places have none. */
bool PrepareFrame(WorldRenderer& renderer) {
    if (!s_frame.prepared) {
        s_frame.prepared = true;
        C44Matrix view;
        GxXformView(view);
        const C44Matrix clip = view * g_theGxDevicePtr->m_projNative;
        GxVk::ViewGpu record = {};
        std::copy_n(&clip.a0, std::size(record.viewProjection), record.viewProjection);
        SetRows(record.toView, view);
        record.fogFromEye = IsFogFromEye() ? 1.0f : 0.0f;
        s_frame.view = renderer.AddView(record);
        // Where they have no room the walls are drawn without shadows, for one frame.
        s_frame.shadows = ScreenPassDraw::ShowsSunShadows() ? AddShadowRecords(renderer, CShadowCache::s_view) : ShadowNumbers();
        OpenScene();
    }

    return s_frame.view != 0;
}

WorldPipeline PipelineOf(uint32_t formula, EGxBlend blend) {
    WorldPipeline pipeline;
    pipeline.formula = formula;
    pipeline.vertices = GxVBF_PNC2T2;
    pipeline.blend = blend;
    pipeline.depthWrite = blend <= GxBlend_AlphaKey;
    return pipeline;
}

EGxBlend BlendOf(const BuildingMaterial& material) {
    return material.blendMode < GxBlends_Last ? static_cast<EGxBlend>(material.blendMode) : GxBlend_Opaque;
}

/** Calls a function with the pipeline of a formula with shadows and without: the setting can change in game. */
template<typename Function>
void WithShadowAndWithout(uint32_t formula, EGxBlend blend, Function&& function) {
    WorldPipeline pipeline = PipelineOf(formula, blend);

    for (const bool shadow : { true, false }) {
        pipeline.shadow = shadow;
        function(pipeline);
    }
}

PlacedBuilding& FindBuilding(const CMapObjDef& def) {
    const auto [found, isNew] = s_frame.buildings.try_emplace(&def);
    PlacedBuilding& building = found->second;

    if (isNew) {
        const C3Vector& camera = CWorldScene::s_activeWorldView;
        building.toWorld = def.mat;
        building.toWorld.d0 -= camera.x;
        building.toWorld.d1 -= camera.y;
        building.toWorld.d2 -= camera.z;
    }

    return building;
}

/** The place of a placed building in the scene. */
uint32_t FindPlace(PlacedBuilding& building) {
    if (!building.place) {
        building.place = s_frame.scene.AddPlace(building.toWorld) + 1;
    }

    return building.place - 1;
}

void SetFog(GxVk::LightGpu& light, bool fogged, bool inside) {
    light.fogOffset = 1.0f;
    light.fogDensity = 1.0f;

    if (!fogged || !g_theGxDevicePtr->MasterEnable(GxMasterEnable_Fog)) {
        return;
    }

    const DayNight::DNInfo& info = *DayNight::GetInfo();
    const DNFogInfo& fog = inside ? info.fogInterior : info.fog;
    const double scale = 1.0 / (fog.end - fog.start);
    light.fogScale = static_cast<float>(-(CShaderEffect::s_fogMul * scale));
    light.fogOffset = static_cast<float>(fog.end * scale);
    light.fogDensity = fog.density;
    Set(light.fogColor, fog.color);
}

/** Keeps the group of s_placed. */
void AddOwnGroup(const CMapObjGroup& group, PlacedBuilding& building) {
    OwnGroup& own = s_frame.groups.emplace_back();
    s_placed.own = static_cast<uint32_t>(s_frame.groups.size());
    own.building = &building;
    own.room = BuildingAmbient(*group.parent->root, *group.data, static_cast<uint32_t>(s_placed.def->doodadSet));
    own.isHighlighted = s_placed.highlighted;
    own.hasRoomFog = s_placed.group->flags & MAPOBJ_FLAG_INT_FOG;
    own.firstLocal = static_cast<uint32_t>(s_frame.locals.size());
    const CM2Lighting& lighting = *s_placed.lighting;

    for (uint32_t i = 0; i < lighting.m_lightCount; i++) {
        const CM2Light& light = *lighting.m_lights[i];

        if (light.m_type == M2LIGHT_POINT) {
            GxVk::LocalLightGpu& local = s_frame.locals.emplace_back();
            own.localCount++;
            Set(local.position, light.m_pos - CWorldScene::s_activeWorldView);
            Set(local.color, light.m_dirColor);
            Set(local.attenuation, C3Vector(light.m_constantAttenuation, light.m_linearAttenuation, light.m_quadraticAttenuation));
        }
    }
}

/** @return 0 when there is no room for it, or for one it needs */
uint32_t FindLight(WorldRenderer& renderer, OwnGroup& own, LIGHTING lighting, bool fogged) {
    uint32_t& number = own.lights[lighting][fogged];

    if (number) {
        return number;
    }

    const DNLightInfo& day = DayNight::GetInfo()->light1;
    const bool inside = lighting == INSIDE || lighting == INSIDE_WINDOW;
    GxVk::LightGpu record = {};
    record.rule = GXVK_LIGHT_ADDED;
    record.shadow = inside ? s_frame.shadows.inside : s_frame.shadows.outside;
    Set(record.sunDirection, CMap::s_mapLight->light.m_dir);

    switch (lighting) {
        case OUTSIDE:
        case BETWEEN:
            Set(record.sunColor, day.diffuse);
            Set(record.ambient, day.ambient);
            break;

        case INSIDE_WINDOW:
        case BETWEEN_WINDOW:
            Set(record.sunColor, day.mid0);
            Set(record.ambient, day.mid1);
            break;

        case INSIDE:
            Set(record.ambient, own.room);
            break;

        case OUTSIDE_UNLIT:
            record.rule = GXVK_LIGHT_NONE;
            break;

        default:
            // Unlit, but for what comes from inside.
            break;
    }

    if (lighting >= BETWEEN) {
        record.rule = GXVK_LIGHT_BETWEEN;
        record.inside = FindLight(renderer, own, INSIDE, true);

        if (!record.inside) {
            return 0;
        }
    }

    SetFog(record, fogged, inside && own.hasRoomFog);
    number = renderer.AddLight(record, std::span(s_frame.locals).subspan(own.firstLocal, own.localCount));
    return number;
}

uint32_t FindSceneLight(LIGHTING lighting) {
    uint32_t& number = s_placed.sceneLights[lighting];

    if (!number) {
        BuildingScene::GroupLight light;
        light.room = s_frame.groups[s_placed.own - 1].room;
        light.isWindow = lighting == INSIDE_WINDOW || lighting == BETWEEN_WINDOW;
        light.isBetween = lighting >= BETWEEN;
        light.isUnlit = lighting == OUTSIDE_UNLIT || lighting == BETWEEN_UNLIT;
        light.isLitAsOutside = lighting == OUTSIDE || lighting == OUTSIDE_UNLIT;
        light.isHighlighted = s_placed.highlighted;
        light.hasRoomFog = (lighting == INSIDE || lighting == INSIDE_WINDOW) && s_placed.group->flags & MAPOBJ_FLAG_INT_FOG;
        number = s_frame.scene.AddLight(light) + 1;
    }

    return number - 1;
}

LIGHTING LightingOf(const CMapObjGroup& group, bool between, const BuildingMaterial& material) {
    const bool unlit = material.flags & BuildingMaterial::F_UNLIT;
    const bool window = material.flags & BuildingMaterial::F_WINDOW;

    if (between) {
        return unlit ? BETWEEN_UNLIT : window ? BETWEEN_WINDOW : BETWEEN;
    }

    if (group.flags & BuildingGroup::F_EXTERIOR_CLASSIFICATION_MASK) {
        return unlit ? OUTSIDE_UNLIT : OUTSIDE;
    }

    return window ? INSIDE_WINDOW : INSIDE;
}

/** As the game, which reads the flag nowhere else. */
bool IsFogged(LIGHTING lighting, const BuildingMaterial& material) {
    return lighting < BETWEEN || !(material.flags & BuildingMaterial::F_UNFOGGED);
}

/** How the scene hears the flags. The game hears that of the light outside alone: between the two the light of the group says it. */
BuildingScene::SurfaceUse UseOf(LIGHTING lighting, bool fogged) {
    return { .isUnlit = lighting == OUTSIDE_UNLIT, .isFogged = fogged };
}

/**
 * The light a material gives by itself: windows at night, and the whole building when the player points at it. An unlit surface has
 * neither, as in the game.
 */
CImVector GlowOf(const BuildingMaterial& material, LIGHTING lighting) {
    const CImVector own = material.flags & BuildingMaterial::F_SIDN ? material.frameSidnColor : CImVector();

    if (lighting == OUTSIDE_UNLIT || (!s_placed.highlighted && !own.r && !own.g && !own.b)) {
        return CImVector();
    }

    const CImVector highlight = s_placed.highlighted ? DayNight::GetInfo()->light1.ambient : CImVector();
    // As the game: in whole steps, and half of it.
    const auto add = [](uint32_t a, uint32_t b) { return static_cast<uint8_t>(std::min(a + b, 255u) >> 1); };
    return CImVector(add(own.b, highlight.b), add(own.g, highlight.g), add(own.r, highlight.r), 0);
}

/**
 * @param[out] parameters  for InstanceGpu::parameters
 * @return                 false when there is no room
 */
bool FindGlow(WorldRenderer& renderer, const OwnDraw& part, bool isHighlighted, uint32_t& parameters) {
    if (!part.glow.r && !part.glow.g && !part.glow.b) {
        parameters = 0;
        return true;
    }

    uint32_t& number = part.drawn->glow[isHighlighted];

    if (!number) {
        const C4Vector row(part.glow);
        number = renderer.AddParameters({ &row, 1 });
    }

    parameters = number;
    return number != 0;
}

/** @return false when a record it names has no room: in a record 0 is the number of something else than what is meant */
bool FindRecords(WorldRenderer& renderer, const OwnDraw& part, GxVk::InstanceGpu& instance) {
    OwnGroup& own = s_frame.groups[part.group];
    instance.object = own.building->object;
    instance.light = FindLight(renderer, own, part.lighting, part.isFogged);
    instance.material = part.material;
    return instance.object && instance.light && FindGlow(renderer, part, own.isHighlighted, instance.parameters);
}

/** Adds the records of the buildings of these parts, those that have none. */
void AddObjects(WorldRenderer& renderer, std::span<OwnDraw* const> parts) {
    static std::vector<PlacedBuilding*> s_added;
    static std::vector<GxVk::ObjectGpu> s_objects;
    s_added.clear();
    s_objects.clear();

    for (const OwnDraw* const part : parts) {
        PlacedBuilding& building = *s_frame.groups[part->group].building;

        if (!building.object) {
            const C44Matrix& toWorld = building.toWorld;
            GxVk::ObjectGpu& record = s_objects.emplace_back();
            SetRows(record.toWorld, toWorld);
            record.scale = C3Vector(toWorld.a0, toWorld.a1, toWorld.a2).Mag();
            record.color = UINT32_MAX;
            s_added.push_back(&building);
            building.object = static_cast<uint32_t>(s_added.size());
        }
    }

    const uint32_t first = s_objects.empty() ? 0 : renderer.AddObjects(s_objects);

    for (PlacedBuilding* const building : s_added) {
        building->object = first ? first + building->object - 1 : 0;
    }
}

/** Adds the records of parts that our own programs draw, together: one by one they cost much more. */
void AddRecords(WorldRenderer& renderer, std::span<OwnDraw* const> parts) {
    static std::vector<GxVk::InstanceGpu> s_instances;
    s_instances.clear();
    AddObjects(renderer, parts);

    for (OwnDraw* const part : parts) {
        GxVk::InstanceGpu instance = {};
        part->instance = 0;

        if (FindRecords(renderer, *part, instance)) {
            s_instances.push_back(instance);
            part->instance = static_cast<uint32_t>(s_instances.size());
        }
    }

    const uint32_t first = s_instances.empty() ? 0 : renderer.AddInstances(s_instances);
    uint32_t leftOut = 0;

    for (OwnDraw* const part : parts) {
        part->instance = first && *part->instance ? first + *part->instance - 1 : 0;
        leftOut += !*part->instance;
    }

    s_frame.refused |= leftOut != 0;
    renderer.CountLeftOut(leftOut);
}

/** Draws a part with our own programs, in the prepass as in the colours. */
void DrawOwn(WorldRenderer& renderer, OwnDraw& part) {
    // Of a stock building, whose program was there when its group was taken: the game draws a group whole or not at all.
    if (!part.drawn) {
        return;
    }

    // The player's programs could draw it until now.
    if (!part.instance) {
        OwnDraw* const one = &part;
        AddRecords(renderer, { &one, 1 });
    }

    if (*part.instance) {
        renderer.DrawWorld(part.draw, *part.instance, 1);
    }
}

/** @return false while one of them is on its way */
bool FindTextures(WorldRenderer& renderer, const BuildingMaterial& material, std::array<uint32_t, BuildingMaterial::MAX_TEXTURES>& words) {
    for (uint32_t i = material.FirstTexture(); i < words.size(); i++) {
        if (material.textures[i]) {
            CGxTex* const texture = TextureGetGxTex(material.textures[i], 0, nullptr);

            if (!texture) {
                return false;
            }

            // The game's own programs change how a texture repeats at any draw; here the material says it.
            words[i] = WrapTextureWord(renderer.TextureWord(texture), true, true);
        }
    }

    return true;
}

/** What is kept of a material. */
BuildingDrawData::Material& DrawnMaterial(CMapObj& building, uint32_t index) {
    if (!building.drawData) {
        building.drawData = std::make_unique<BuildingDrawData>();
        building.drawData->materials.resize(building.root->materials.size());
    }

    return building.drawData->materials[index];
}

/**
 * Tells the textures of a material that they are in use: when memory is short, those nobody uses lose their levels first. The programs of the
 * player's files name them in no record of the renderer, and TextureWord, which says it once, is not asked again. Once for each value of the
 * clock is enough.
 */
void MarkTextures(BuildingDrawData::Material& drawn, const BuildingMaterial& material) {
    const uint32_t clock = g_theGxDevicePtr->m_videoMemory.clock;

    if (drawn.marked == clock) {
        return;
    }

    drawn.marked = clock;

    for (const HTEXTURE texture : material.textures) {
        if (CGxTex* const image = texture ? TextureGetGxTex(texture, 0, nullptr) : nullptr) {
            image->m_lastUsed.store(clock, std::memory_order_relaxed);
        }
    }
}

/**
 * The textures of a material of a stock building, for the programs of the player's files alone.
 *
 * @return null while one is on its way
 */
BuildingDrawData::Material* FindStockMaterial(WorldRenderer& renderer, CMapObj& building, uint32_t index) {
    BuildingDrawData::Material& drawn = DrawnMaterial(building, index);

    if (drawn.frame == s_frame.number) {
        return drawn.ready ? &drawn : nullptr;
    }

    const uint32_t replacements = TextureReplacements();
    drawn.frame = s_frame.number;
    drawn.surfaces = {};

    if (!drawn.ready || drawn.replacements != replacements) {
        drawn.words = {};
        drawn.ready = FindTextures(renderer, building.root->materials[index], drawn.words);
        drawn.replacements = replacements;
    }

    if (!drawn.ready) {
        return nullptr;
    }

    MarkTextures(drawn, building.root->materials[index]);
    return &drawn;
}

/** As the game chooses its program, for the batches of the unified renderer and the others. */
uint32_t StockShader(const BuildingMaterial& material) {
    const bool isPlain = material.shader == static_cast<uint32_t>(BuildingMaterial::FileShader::Diffuse) && !material.blendMode;
    return isPlain && !TextureIsOpaque(material.textures[BuildingMaterial::MAPID_DIFFUSE]) ? static_cast<uint32_t>(BuildingMaterial::FileShader::Opaque) : material.shader;
}

uint32_t StockLightNumber(const BuildingScene::GroupLight& light) {
    return (light.isWindow ? 1 : 0) + (light.isBetween ? 2 : 0) + (light.isUnlit ? 4 : 0) + (light.isLitAsOutside ? 8 : 0) + (light.isHighlighted ? 16 : 0) + (light.hasRoomFog ? 32 : 0);
}

/**
 * Writes the record of a material the first time all its textures are there, and again when one of them has another number.
 *
 * @return null while a texture is on its way, or without room
 */
BuildingDrawData::Material* FindMaterial(WorldRenderer& renderer, CMapObj& building, uint32_t index) {
    BuildingDrawData::Material& drawn = DrawnMaterial(building, index);

    if (drawn.frame == s_frame.number) {
        return drawn.ready ? &drawn : nullptr;
    }

    const uint32_t replacements = TextureReplacements();
    const BuildingMaterial& material = building.root->materials[index];
    drawn.frame = s_frame.number;
    drawn.glow = {};
    drawn.surfaces = {};
    MarkTextures(drawn, material);

    if (drawn.ready && drawn.replacements == replacements) {
        return &drawn;
    }

    std::array<uint32_t, BuildingMaterial::MAX_TEXTURES> words = {};
    drawn.ready = false;

    if (!FindTextures(renderer, material, words)) {
        return nullptr;
    }

    if (!drawn.number.value || drawn.words != words) {
        const EGxBlend blend = BlendOf(material);
        GxVk::MaterialGpu record = {};
        // What nothing is seen through leaves an alpha of 1 on the target.
        record.flags = blend == GxBlend_Opaque ? GXVK_MATERIAL_SOLID : 0;
        // To the last bit what the game gives its own programs, for the alphas that are the limit itself.
        record.alphaTest = static_cast<float>(CGxDevice::s_alphaRef[blend]) * (1.0f / 255.0f);
        const uint32_t formula = SetBuildingMaterial(record, { material.fileShader, words, !(material.flags & BuildingMaterial::F_CLAMP_S), !(material.flags & BuildingMaterial::F_CLAMP_T), material.diffColor });
        drawn.pipeline = PipelineOf(formula, blend);
        drawn.pipeline.culling = material.flags & BuildingMaterial::F_UNCULLED ? 0 : 1;
        drawn.words = words;
        renderer.ReplaceMaterial(drawn.number, record);
    }

    drawn.replacements = replacements;
    drawn.ready = drawn.number.value != 0;
    s_frame.refused |= !drawn.ready;
    return drawn.ready ? &drawn : nullptr;
}

/** Makes the scene of the view ready with the parts that are still to be drawn. */
void PrepareParts(BuildingRenderer& renderer) {
    // The solid ones are drawn.
    if (!s_frame.open && s_frame.firstPartSeenThrough) {
        s_frame.parts.erase(s_frame.parts.begin(), s_frame.parts.begin() + std::min<size_t>(s_frame.firstPartSeenThrough, s_frame.parts.size()));
        s_frame.firstPartSeenThrough = 0;
    }

    s_frame.scene.Prepare(renderer, s_frame.parts);
}

/**
 * Draws what the programs of the player's files are ready for, in a list of draws whose others go another way.
 */
class PlayersDraws {
    public:
    PlayersDraws() : m_renderer(s_frame.hasScene ? g_theGxDevicePtr->Buildings() : nullptr) {
        // Something between two lists may have ended the submission the first was made ready in.
        if (this->m_renderer && (!s_frame.scene.IsPrepared() || !this->m_renderer->IsCurrent())) {
            PrepareParts(*this->m_renderer);
        }
    }

    /// Whether Draw draws a part.
    bool CanDraw(uint32_t part) const { return this->m_renderer && this->m_renderer->CanDraw(part); }

    /**
     * Into the prepass of the passes over the screen, where the part is in it.
     *
     * @return false when it is not
     */
    bool DrawPrepass(uint32_t part) {
        if (!this->m_renderer || !this->m_renderer->IsInPrepass(part)) {
            this->m_begins = true;
            return false;
        }

        if (this->m_begins) {
            this->m_begins = false;
            this->m_renderer->Begin();
        }

        this->m_renderer->DrawPrepass(part);
        return true;
    }

    /// Something else was drawn since the last part.
    void Restart() { this->m_begins = true; }

    /// @return false when the caller has to draw it
    bool Draw(uint32_t part) {
        if (!this->m_renderer || !this->m_renderer->CanDraw(part)) {
            this->m_begins = true;
            return false;
        }

        if (this->m_begins) {
            this->m_begins = false;
            this->m_renderer->Begin();
        }

        this->m_renderer->Draw(part);
        return true;
    }

    private:
    BuildingRenderer* m_renderer;
    bool m_begins = true;
};

/** Whether the other of two levels stands for a part the player's programs do not draw: our own know no share. */
bool IsInPart(uint32_t part) {
    return s_frame.hasScene && (s_frame.parts[part].drawnShare < 1.0f || s_frame.parts[part].paneShare < 0.5f);
}

/** Adds the records of the parts that the player's programs do not draw. @param first  the part of the first of them */
void AddRecordsOf(WorldRenderer& renderer, const PlayersDraws& players, std::ranges::input_range auto&& parts, uint32_t first) {
    static std::vector<OwnDraw*> s_ours;
    s_ours.clear();

    for (OwnDraw& part : parts) {
        if (part.drawn && !players.CanDraw(first) && !IsInPart(first)) {
            s_ours.push_back(&part);
        }

        first++;
    }

    AddRecords(renderer, s_ours);
}

/// @param stock  as in BuildingsInView::stockOf
bool IsLeft(uint32_t stock) {
    return stock && s_frame.stockGroups[stock - 1].isLeft;
}

/** Whether a building is a stock one on a stock map that newer programs draw: the stock ones stay with the game on the maps of the newer files. */
bool IsStockOfNewer(const BuildingRoot& root) {
    return !root.filesByNumber && !CMap::s_map.filesByNumber && CMap::DrawsNewer();
}

/** AddGroup for a group of a stock building. What it cannot give to the programs of the player's files leaves the whole group to the game. */
bool AddStockGroup(WorldRenderer& renderer, CMapObjGroup& group, uint32_t index) {
    if (!OpenScene()) {
        return false;
    }

    if (!s_placed.stock) {
        s_frame.stockGroups.push_back({ s_placed.group });
        s_placed.stock = static_cast<uint32_t>(s_frame.stockGroups.size());
    }

    StockGroup& stock = s_frame.stockGroups[s_placed.stock - 1];
    CMapObj& building = *group.parent;
    const BuildingRoot& root = *building.root;
    BuildingPart part;
    uint32_t leftOut = 0;
    group.timer = 0.0f;

    for (BuildingBatch& batch : group.data->batches.first(StockBuildingLight::DrawnBatches(root, *group.data))) {
        if (!index) {
            batch.flags &= ~BuildingBatch::F_RENDERED;
        }

        if (stock.isLeft || (batch.flags & BuildingBatch::F_RENDERED) || !batch.count || CMapObj::CullBatch(&batch)) {
            continue;
        }

        batch.flags |= BuildingBatch::F_RENDERED;
        const BuildingMaterial& material = root.materials[batch.material];
        const uint32_t number = static_cast<uint32_t>(&batch - group.data->batches.data());
        StockBuildingLight::BatchLight lit = StockBuildingLight::LightOf(root, *group.data, number, s_placed.group->flags & MAPOBJ_FLAG_INT_FOG);

        if (!lit.use.isSolid && (material.blendMode >= GxBlends_Last || !BuildingScene::KnowsBlend(BlendOf(material)))) {
            s_frame.stockCounts.otherBlend++;
            stock.isLeft = true;
            continue;
        }

        BuildingDrawData::Material* const drawn = FindStockMaterial(renderer, building, batch.material);

        if (!drawn) {
            // While the files come over a network the game draws the batch with a texture that stands in. Else it leaves it out as well.
            if (CMap::s_isStreamingMode) {
                s_frame.stockCounts.notReady++;
                stock.isLeft = true;
            } else {
                leftOut++;
            }

            continue;
        }

        if (!part.vertices) {
            const StockBuildingLight::Colors colors = StockBuildingLight::ColorsOf(root, *group.data);
            group.UseTwoColors();
            part.building = s_placed.def;
            part.hasFirstColors = colors == StockBuildingLight::Colors::OfVertices;
            part.isOutside = colors == StockBuildingLight::Colors::Outside;
            part.firstColors = part.hasFirstColors ? group.PrepareStockColors() : nullptr;

            if (!group.PrepareBuffers(part.vertices, part.indices) || (part.hasFirstColors && !part.firstColors)) {
                s_frame.stockCounts.noMemory++;
                stock.isLeft = true;
                continue;
            }

            part.place = FindPlace(FindBuilding(*s_placed.def));
        }

        uint32_t& surface = drawn->surfaces[lit.use.Number()];

        if (!surface) {
            surface = s_frame.scene.AddSurface(material, StockShader(material), lit.use.isSolid ? GxBlend_Opaque : BlendOf(material), drawn->words, lit.use) + 1;
        }

        lit.light.isHighlighted = s_placed.highlighted && lit.use.hasGlow;
        uint32_t& light = s_placed.stockLights[StockLightNumber(lit.light)];

        if (!light) {
            light = s_frame.scene.AddLight(lit.light) + 1;
        }

        part.batch = &batch;
        part.surface = surface - 1;
        part.light = light - 1;
        part.firstIndex = batch.indexStart;
        part.indexCount = batch.count;
        part.culling = material.flags & BuildingMaterial::F_UNCULLED ? 0 : 1;
        s_frame.stockCounts.batches++;

        if (lit.use.isSolid || BlendOf(material) <= GxBlend_AlphaKey) {
            s_frame.draws.emplace_back();
            s_frame.stockOf.push_back(s_placed.stock);
            s_frame.parts.push_back(part);
        } else {
            s_frame.seenThrough.push_back({ s_placed.group->distanceToCamera, s_placed.place, {}, part, s_placed.stock });
        }
    }

    renderer.CountLeftOut(leftOut);
    return true;
}

/** Once the scene is ready: the stock groups with a part that cannot be drawn now are left to the game, whole. */
void LeaveStockGroups(const PlayersDraws* players) {
    const auto leave = [&](uint32_t stock, size_t part) {
        if (stock && !s_frame.stockGroups[stock - 1].isLeft && !(players && players->CanDraw(static_cast<uint32_t>(part)))) {
            s_frame.stockGroups[stock - 1].isLeft = true;
            s_frame.stockCounts.notReady++;
        }
    };

    for (size_t i = 0; i < s_frame.draws.size(); i++) {
        leave(s_frame.stockOf[i], i);
    }

    for (size_t i = 0; i < s_frame.seenThrough.size(); i++) {
        leave(s_frame.seenThrough[i].stock, s_frame.firstPartSeenThrough + i);
    }

    for (const StockGroup& group : s_frame.stockGroups) {
        if (group.isLeft) {
            s_frame.left.push_back(group.placed);
        }
    }

    s_frame.stockCounts.groups = static_cast<uint32_t>(s_frame.stockGroups.size() - s_frame.left.size());
    s_frame.stockCounts.left = static_cast<uint32_t>(s_frame.left.size());
}

} // namespace

BuildingDrawData::~BuildingDrawData() {
    WorldRenderer* const renderer = g_theGxDevicePtr ? g_theGxDevicePtr->World() : nullptr;

    if (renderer) {
        for (const Material& material : this->materials) {
            renderer->DestroyMaterial(material.number);
        }
    }
}

void BuildingDraw::Prepare(const BuildingRoot& root) {
    WorldRenderer* const renderer = g_theGxDevicePtr->World();

    if (!root.filesByNumber || !renderer) {
        return;
    }

    for (const BuildingMaterial& material : root.materials) {
        WithShadowAndWithout(PLAIN, BlendOf(material), [renderer](const WorldPipeline& pipeline) { renderer->PreparePipeline(pipeline, true); });
    }

    for (const BuildingMaterial& material : root.materials) {
        // Any number for those the file names. One the archives do not have makes the surface a plain one.
        std::array<uint32_t, BuildingMaterial::MAX_TEXTURES> words = {};
        std::ranges::transform(material.textureFiles, words.begin(), [](const FileRef& file) { return file.id ? 1u : 0u; });
        GxVk::MaterialGpu record = {};
        const uint32_t formula = SetBuildingMaterial(record, { material.fileShader, words });
        WithShadowAndWithout(formula, BlendOf(material), [renderer](const WorldPipeline& pipeline) { renderer->PreparePipeline(pipeline); });
    }

    renderer->StartPipelines();
}

void BuildingDraw::FinishPlain() {
    if (WorldRenderer* const renderer = g_theGxDevicePtr->World()) {
        renderer->FinishStandIns();
    }
}

bool BuildingDraw::TakesStock(const BuildingRoot& root) {
    if (!s_enabled || !s_playersPrograms || !IsStockOfNewer(root)) {
        return false;
    }

    BuildingRenderer* const players = g_theGxDevicePtr->Buildings();
    return players && players->HasPrograms();
}

void BuildingDraw::Begin(bool isMirrored) {
    s_frame.number++;
    s_frame.isMirrored = isMirrored;
    s_frame.open = true;
    s_frame.prepared = false;
    s_frame.sceneAsked = false;
    s_frame.isSceneOpen = false;
    s_frame.view = 0;
    s_frame.shadows = {};
    // Those of a view whose models were not drawn. Their numbers may be of a frame that is over.
    s_frame.seenThrough.clear();
    s_frame.buildings.clear();
    s_frame.groups.clear();
    s_frame.locals.clear();
    s_frame.hasScene = false;
    s_frame.parts.clear();
    s_frame.firstPartSeenThrough = 0;
    s_frame.stockGroups.clear();
    s_frame.left.clear();
    s_frame.stockCounts = {};
}

void BuildingDraw::SetGroup(const CMapObjDef& def, CMapObjDefGroup& group, const CM2Lighting& lighting, bool highlighted) {
    s_placed = { &def, &group, &lighting, highlighted, s_placed.place + 1 };
}

bool BuildingDraw::CanFade() {
    return s_enabled && s_frame.open && s_placed.def && s_placed.def->mapObj->root->filesByNumber && g_theGxDevicePtr->World() && OpenScene();
}

void BuildingDraw::SetLevel(float share, float paneShare) {
    // The light of its rooms is its own.
    s_placed = { s_placed.def, s_placed.group, s_placed.lighting, s_placed.highlighted, s_placed.place };
    s_placed.share = share;
    s_placed.paneShare = paneShare;
}

FadeState BuildingDraw::AskFade(CMapObj& building, uint32_t groupNum, uint32_t level) {
    const CMapObjGroup& group = *building.GetGroupLevel(building.GetGroup(groupNum, 0), level);
    BuildingRenderer* const players = s_enabled && s_playersPrograms ? g_theGxDevicePtr->Buildings() : nullptr;
    const bool hasPrograms = players && players->HasPrograms();
    FadeState state = FadeState::Ready;

    for (uint32_t i = 0; i < group.data->batches.size(); i++) {
        const BuildingMaterial& material = building.root->materials[group.data->batches[i].material];

        for (uint32_t texture = material.FirstTexture(); texture < BuildingMaterial::MAX_TEXTURES; texture++) {
            // Asking for one has it read sooner.
            if (material.textures[texture] && !TextureGetGxTex(material.textures[texture], 0, nullptr) && !TextureIsLoaded(material.textures[texture])) {
                state = std::max(state, FadeState::Loading);
            }
        }

        if (hasPrograms) {
            const LIGHTING lighting = LightingOf(group, i < group.transBatchCount, material);
            state = std::max(state, players->AskFade(BuildingScene::KindOf(material.fileShader, BlendOf(material), UseOf(lighting, IsFogged(lighting, material)))));
        }
    }

    return state;
}

bool BuildingDraw::AddGroup(CMapObjGroup& group, uint32_t index) {
    CMapObj& building = *group.parent;
    WorldRenderer* const renderer = g_theGxDevicePtr->World();

    if (!s_enabled || !s_frame.open || !s_placed.def || !renderer) {
        return false;
    }

    if (!building.root->filesByNumber) {
        return IsStockOfNewer(*building.root) && AddStockGroup(*renderer, group, index);
    }

    group.timer = 0.0f;

    if (s_placed.paneShare <= 0.0f) {
        return true;
    }

    OwnDraw own;
    WorldDraw& draw = own.draw;
    draw.standIn = PLAIN;
    BuildingPart part;
    bool lacksRoom = false;
    uint32_t leftOut = 0;

    for (uint32_t i = 0; i < group.data->batches.size(); i++) {
        BuildingBatch& batch = group.data->batches[i];

        if (!index) {
            batch.flags &= ~BuildingBatch::F_RENDERED;
        }

        CAaBox box = batch.box;

        if ((batch.flags & BuildingBatch::F_RENDERED) || !batch.count || CWorldScene::FrustumCull(&box)) {
            continue;
        }

        batch.flags |= BuildingBatch::F_RENDERED;
        BuildingDrawData::Material* const drawn = lacksRoom ? nullptr : FindMaterial(*renderer, building, batch.material);

        if (!drawn) {
            leftOut++;
            continue;
        }

        if (!draw.vertices) {
            if (!PrepareFrame(*renderer) || !group.PrepareBuffers(draw.vertices, draw.indices)) {
                // The others of the group are only counted.
                lacksRoom = true;
                leftOut++;
                continue;
            }

            draw.view = s_frame.view;
            PlacedBuilding& placed = FindBuilding(*s_placed.def);

            if (!s_placed.own) {
                AddOwnGroup(group, placed);
            }

            own.group = s_placed.own - 1;

            if (s_frame.hasScene) {
                part.building = s_placed.def;
                part.place = FindPlace(placed);
                part.vertices = draw.vertices;
                part.indices = draw.indices;
                part.hasFirstColors = !group.data->colors.empty();
                part.isOutside = group.flags & BuildingGroup::F_EXTERIOR;
                // Without memory for them the colours that fade toward the doors stand for them.
                if (!group.PrepareFirstColors(part.firstColors)) {
                    part.firstColors = nullptr;
                }
            }
        }

        const BuildingMaterial& material = building.root->materials[batch.material];
        own.lighting = LightingOf(group, i < group.transBatchCount, material);
        own.isFogged = IsFogged(own.lighting, material);
        own.drawn = drawn;
        own.material = drawn->number.value;
        own.glow = GlowOf(material, own.lighting);

        // Without them the plain formula is drawn.
        if (ReadsTwoStreams(drawn->pipeline.formula) && !draw.layers && !group.PrepareLayers(draw.layers)) {
            draw.layers = nullptr;
            s_frame.refused = true;
        }

        draw.pipeline = drawn->pipeline;
        draw.pipeline.shadow = s_frame.shadows.outside || s_frame.shadows.inside;
        draw.firstIndex = batch.indexStart;
        draw.indexCount = batch.count;

        if (s_frame.hasScene) {
            const BuildingScene::SurfaceUse use = UseOf(own.lighting, own.isFogged);
            uint32_t& surface = drawn->surfaces[use.Number()];

            if (!surface) {
                surface = s_frame.scene.AddSurface(material, material.fileShader, BlendOf(material), drawn->words, use) + 1;
            }

            // As the shader the file names reads them, whatever ours do.
            if (!draw.layers && BuildingScene::ReadsLayers(material) && !group.PrepareLayers(draw.layers)) {
                draw.layers = nullptr;
            }

            part.batch = &batch;
            part.surface = surface - 1;
            part.light = FindSceneLight(own.lighting);
            part.layers = draw.layers;
            part.firstIndex = draw.firstIndex;
            part.indexCount = draw.indexCount;
            part.culling = draw.pipeline.culling;
            part.drawnShare = draw.pipeline.depthWrite ? s_placed.share : 1.0f;
            part.paneShare = draw.pipeline.depthWrite ? 1.0f : s_placed.paneShare;
        }

        if (draw.pipeline.depthWrite) {
            s_frame.draws.push_back(own);
            s_frame.stockOf.push_back(0);

            if (s_frame.hasScene) {
                s_frame.parts.push_back(part);
            }
        } else {
            s_frame.seenThrough.push_back({ s_placed.group->distanceToCamera, s_placed.place, own, part, 0 });
        }
    }

    s_frame.refused |= lacksRoom;
    renderer->CountLeftOut(leftOut);
    return true;
}

std::span<CMapObjDefGroup* const> BuildingDraw::End() {
    WorldRenderer* const renderer = g_theGxDevicePtr->World();
    std::ranges::stable_sort(s_frame.seenThrough, std::ranges::greater(), [](const SeenThrough& seen) { return std::pair(seen.distance, seen.group); });

    if (s_frame.hasScene) {
        std::ranges::transform(s_frame.seenThrough, std::back_inserter(s_frame.parts), &SeenThrough::part);
    }

    s_frame.firstPartSeenThrough = static_cast<uint32_t>(s_frame.draws.size());

    const bool passes = renderer && ScreenPassDraw::IsOpen();
    const uint32_t solid = static_cast<uint32_t>(s_frame.draws.size());

    if (passes) {
        // The passes need the view and the light of the frame, with a newer building in it or without.
        if (!s_frame.hasScene) {
            C44Matrix view;
            GxXformView(view);
            s_frame.scene.Open(view, s_frame.isMirrored);
            s_frame.isSceneOpen = true;
        }

        s_frame.scene.SetPasses({ .prepass = true, .drawn = ScreenPassDraw::HasPasses(), .occlusion = ScreenPassDraw::HasOcclusion(), .depthEqual = ScreenPassDraw::TestsDepthEqual() });
        // Before the prepass is open: the models in it share the scene, which is made ready for the targets of the colours, and may draw
        // the maps of the sun.
        BuildingDraw::PrepareScene();
    }

    if (renderer && (solid || !s_frame.seenThrough.empty() || passes)) {
        PlayersDraws players;
        LeaveStockGroups(&players);
        AddRecordsOf(*renderer, players, s_frame.draws, 0);
        bool afterPrepass = false;

        if (passes && ScreenPassDraw::Begin()) {
            afterPrepass = true;

            for (uint32_t i = 0; i < solid; i++) {
                // What our own programs draw gives its depth and its normal with them: the same place, to the bit, as its colours.
                if (!IsLeft(s_frame.stockOf[i]) && !players.DrawPrepass(i) && !players.CanDraw(i) && !IsInPart(i)) {
                    DrawOwn(*renderer, s_frame.draws[i]);
                }
            }

            ScreenPassDraw::End(s_frame.scene);
            ScreenFogDraw::Fill();
        }

        // The colours of the ground waited for the passes.
        GroundDraw::DrawWaiting(afterPrepass && ScreenPassDraw::TestsDepthEqual());
        players.Restart();

        for (uint32_t i = 0; i < solid; i++) {
            if (IsLeft(s_frame.stockOf[i])) {
                players.Restart();
            } else if (!players.Draw(i) && !IsInPart(i)) {
                DrawOwn(*renderer, s_frame.draws[i]);
            }
        }
    } else {
        LeaveStockGroups(nullptr);
    }

    // Whatever became of the passes, no ground is left waiting.
    GroundDraw::DrawWaiting(false);
    ScreenPassDraw::Close();

    static bool s_said = false;

    if (s_frame.refused && !s_said) {
        s_said = true;
        ConsoleWriteA("No memory to draw all of the newer buildings", WARNING_COLOR);
    }

    s_frame.open = false;
    s_frame.refused = false;
    s_frame.draws.clear();
    s_frame.stockOf.clear();
    s_placed = {};
    return s_frame.left;
}

void BuildingDraw::DrawSeenThrough() {
    WorldRenderer* const renderer = g_theGxDevicePtr->World();

    if (renderer && !s_frame.seenThrough.empty()) {
        PlayersDraws players;
        AddRecordsOf(*renderer, players, s_frame.seenThrough | std::views::transform(&SeenThrough::draw), s_frame.firstPartSeenThrough);

        for (uint32_t i = 0; i < s_frame.seenThrough.size(); i++) {
            SeenThrough& seen = s_frame.seenThrough[i];

            // For a stock one that cannot be drawn any more, for want of memory since End, there is no other program: the game draws a group whole,
            // and its solid batches are there already. It is out for this frame.
            if (!IsLeft(seen.stock) && !players.Draw(s_frame.firstPartSeenThrough + i) && !seen.stock && !IsInPart(s_frame.firstPartSeenThrough + i)) {
                DrawOwn(*renderer, seen.draw);
            }
        }
    }

    s_frame.seenThrough.clear();
    s_frame.hasScene = false;
    s_frame.parts.clear();
}

BuildingScene* BuildingDraw::PrepareScene() {
    BuildingRenderer* const renderer = s_frame.isSceneOpen ? g_theGxDevicePtr->Buildings() : nullptr;

    if (!renderer) {
        return nullptr;
    }

    // Once the buildings are drawn their parts are gone, and the picture is made again for the others alone.
    if (!s_frame.scene.IsPrepared() || !renderer->IsCurrent()) {
        PrepareParts(*renderer);
    }

    return &s_frame.scene;
}

bool BuildingDraw::FarParts::Find(std::span<const std::unique_ptr<CMapObjGroup>> parts) {
    static std::vector<Buffers> s_buffers;
    WorldRenderer* const renderer = g_theGxDevicePtr->World();

    if (!renderer) {
        return false;
    }

    s_buffers.assign(parts.size(), {});

    for (size_t i = 0; i < parts.size(); i++) {
        CMapObjGroup& part = *parts[i];
        const std::span<const BuildingMaterial> materials = part.parent->root->materials;
        Buffers& buffers = s_buffers[i];
        part.timer = 0.0f;

        if (!part.VertexCount()) {
            continue;
        }

        if (!part.PrepareBuffers(buffers.vertices, buffers.indices)) {
            return false;
        }

        if (!part.PrepareFirstColors(buffers.firstColors)) {
            buffers.firstColors = nullptr;
        }

        const bool hasLayers = std::ranges::any_of(part.data->batches, [&](const BuildingBatch& batch) { return BuildingScene::ReadsLayers(materials[batch.material]); });

        if (hasLayers && !part.PrepareLayers(buffers.layers)) {
            buffers.layers = nullptr;
        }
    }

    const uint32_t replacements = TextureReplacements();

    if (this->m_isFound && this->m_replacements == replacements && this->m_buffers == s_buffers) {
        for (const Surface& surface : this->m_surfaces) {
            MarkTextures(*surface.drawn, *surface.material);
        }

        return true;
    }

    this->m_isFound = true;
    this->m_replacements = replacements;
    this->m_buffers = s_buffers;
    this->m_surfaces.clear();
    this->m_parts.clear();

    for (size_t i = 0; i < parts.size(); i++) {
        CMapObjGroup& part = *parts[i];
        CMapObj& building = *part.parent;
        const Buffers& buffers = s_buffers[i];

        if (!buffers.vertices) {
            continue;
        }

        BuildingPart to;
        to.vertices = buffers.vertices;
        to.indices = buffers.indices;
        to.firstColors = buffers.firstColors;
        to.layers = buffers.layers;
        to.hasFirstColors = !part.data->colors.empty();
        // All that is seen of a building from far is its outside, in whichever group its file has it.
        to.isOutside = true;

        for (const BuildingBatch& batch : part.data->batches) {
            const BuildingMaterial& material = building.root->materials[batch.material];

            if (!batch.count || BlendOf(material) > GxBlend_AlphaKey) {
                continue;
            }

            auto surface = std::ranges::find(this->m_surfaces, &material, &Surface::material);

            if (surface == this->m_surfaces.end()) {
                Surface added = { &material, &DrawnMaterial(building, batch.material) };

                if (!FindTextures(*renderer, material, added.words)) {
                    // It is asked for again in the next frame.
                    this->m_isFound = false;
                    continue;
                }

                MarkTextures(*added.drawn, material);
                surface = this->m_surfaces.insert(this->m_surfaces.end(), added);
            }

            to.batch = &batch;
            to.surface = static_cast<uint32_t>(surface - this->m_surfaces.begin());
            to.firstIndex = batch.indexStart;
            to.indexCount = batch.count;
            to.culling = material.flags & BuildingMaterial::F_UNCULLED ? 0 : 1;
            this->m_parts.push_back(to);
        }
    }

    return true;
}

void BuildingDraw::FarPicture::Open(const C44Matrix& toView, const C44Matrix* toClip, uint32_t places) {
    this->m_scene.Open(toView);
    this->m_scene.ShowFar(toClip);
    // The same as the view, so that no other programs are needed. They are in no prepass.
    this->m_scene.SetPasses({ .drawn = ScreenPassDraw::HasPasses(), .occlusion = ScreenPassDraw::HasOcclusion() });
    this->m_scene.ReservePlaces(places);
    this->m_outside = this->m_scene.AddLight({ .isLitAsOutside = true });
    this->m_parts.clear();
}

uint32_t BuildingDraw::FarPicture::AddFile(const FarParts& file) {
    uint32_t first = 0;

    for (const FarParts::Surface& surface : file.m_surfaces) {
        const BuildingMaterial& material = *surface.material;
        const LIGHTING lighting = material.flags & BuildingMaterial::F_UNLIT ? OUTSIDE_UNLIT : OUTSIDE;
        const uint32_t number = this->m_scene.AddSurface(material, material.fileShader, BlendOf(material), surface.words, UseOf(lighting, IsFogged(lighting, material)));
        first = &surface == file.m_surfaces.data() ? number : first;
    }

    return first;
}

void BuildingDraw::FarPicture::Add(const FarParts& file, uint32_t number, const void* name, uint32_t firstPlace, uint32_t count, float share) {
    for (const BuildingPart& of : file.m_parts) {
        BuildingPart& part = this->m_parts.emplace_back(of);
        part.building = name;
        part.place = firstPlace;
        part.placeCount = count;
        part.surface += number;
        part.light = this->m_outside;
        part.drawnShare = share;
    }
}

uint64_t BuildingDraw::FarPicture::Draw() {
    BuildingRenderer* const renderer = g_theGxDevicePtr->Buildings();
    uint64_t triangles = 0;

    if (!renderer) {
        return 0;
    }

    this->m_before = BuildingScene::Last();
    renderer->SetAside();
    this->m_scene.Prepare(*renderer, this->m_parts);

    for (uint32_t i = 0; i < this->m_parts.size(); i++) {
        if (renderer->CanDraw(i)) {
            if (!triangles) {
                renderer->Begin();
            }

            renderer->Draw(i);
            triangles += static_cast<uint64_t>(this->m_parts[i].indexCount / 3) * this->m_parts[i].placeCount;
        }
    }

    return triangles;
}

void BuildingDraw::FarPicture::Close() {
    BuildingRenderer* const renderer = g_theGxDevicePtr->Buildings();

    // Else who draws next in the view has its scene made ready again.
    if (renderer && renderer->TakeBack()) {
        BuildingScene::SetLast(this->m_before);
    }
}

bool BuildingDraw::IsMirrored() {
    return s_frame.isMirrored;
}

const BuildingDraw::StockCounts& BuildingDraw::LastStockCounts() {
    return s_frame.stockCounts;
}

void BuildingDraw::SetEnabled(bool enabled) {
    s_enabled = enabled;
}

void BuildingDraw::UsePlayersPrograms(bool use) {
    s_playersPrograms = use;
}
