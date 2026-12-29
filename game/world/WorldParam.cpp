#include "game/world/WorldParam.h"
#include "engine/models/DetailLevels.h"
#include "engine/models/ModelFileParticles.h"
#include "engine/models/ParticleEdges.h"
#include "engine/console/ConsoleVar.h"
#include "engine/console/GraphicsQuality.h"
#include "engine/graphics/device/CGxDevice.h"
#include "engine/graphics/device/modern-programs/Ground.h"
#include "engine/storm/storm.h"
#include "game/app/Types.h"
#include <new>
#include "engine/graphics/particles/GfxSingletonManager.h"
#include "engine/graphics/particles/RibbonEmitter.h"
#include "engine/graphics/textures/Texture.h"
#include "engine/graphics/textures/TextureLevels.h"
#include "engine/graphics/shader-effects/CShaderEffect.h"
#include "engine/graphics/shader-effects/ShadowCache.h"
#include "game/world/doodads/PlacedObjects.h"
#include "game/world/queries/AaBsp.h"
#include "game/ui/unit-frames/PortraitButton.h"
#include "game/world/map/CMap.h"
#include "game/world/map/Types.h"
#include "game/world/World.h"
#include "game/world/post-effects/SmoothEdges.h"
#include "game/world/lighting/DayNight.h"
#include "game/world/lighting/SkyDraw.h"
#include "game/world/lighting/SunRayDraw.h"
#include "game/world/visibility/MirrorDraw.h"
#include "game/world/visibility/PlaceFogDraw.h"
#include "game/world/visibility/ScreenFogDraw.h"
#include "game/world/terrain/GrassDraw.h"
#include "game/world/liquid/WaterDraw.h"
#include "game/world/visibility/ScreenPassDraw.h"
#include "engine/console/IConsole.h"
#include "game/app/console/ConsoleDevice.h"
#include "game/entities/effects/NewerTrails.h"

void CWorldParam::Destroy() {
    RemoveConsoleDeviceDefaultCallback(CWorldParam::SetDefaults);
}

void CWorldParam::SetDefaults(OPTION_PAGE page) {
    if (page != OPTION_PAGE_1) {
        return;
    }

    GraphicsQuality::Restore();

    for (const char* const name : { "ffxDeath", "ffxGlow" }) {
        if (CVar* const setting = CVar::Lookup(name)) {
            setting->Default();
        }
    }
}

CVar* CWorldParam::cvar_mapShadows;

CVar* CWorldParam::cvar_shadowLevel;

CVar* CWorldParam::cvar_farClip;

CVar* CWorldParam::cvar_specular;

CVar* CWorldParam::cvar_particleDensity;

CVar* CWorldParam::cvar_baseMip;
CVar* CWorldParam::cvar_textureLeastSide;

CVar* CWorldParam::cvar_horizonFarClip;

CVar* CWorldParam::cvar_showFootprints;

CVar* CWorldParam::cvar_bspCache;

CVar* CWorldParam::cvar_footstepBias;

CVar* CWorldParam::cvar_occlusion;

CVar* CWorldParam::cvar_groundEffectDensity;

CVar* CWorldParam::cvar_groundEffectDist;

CVar* CWorldParam::cvar_terrainAlphaBitDepth;

CVar* CWorldParam::cvar_farClipOverride;

CVar* CWorldParam::cvar_objectFade;

CVar* CWorldParam::cvar_objectFadeZFill;

CVar* CWorldParam::cvar_environmentDetail;

CVar* CWorldParam::cvar_modernGround;
CVar* CWorldParam::cvar_modernGroundBlend;
CVar* CWorldParam::cvar_modernGroundLayers;
CVar* CWorldParam::cvar_modernFarGround;
CVar* CWorldParam::cvar_wmoLodFade;
CVar* CWorldParam::cvar_modernModels;
CVar* CWorldParam::cvar_modernStockModels;
CVar* CWorldParam::cvar_modernStockMaps;
CVar* CWorldParam::cvar_modernModelsEverywhere;
CVar* CWorldParam::cvar_modernParticles;
CVar* CWorldParam::cvar_modernSoftParticles;
CVar* CWorldParam::cvar_particleFarDistance;

CVar* CWorldParam::cvar_modernGroundLightScale;

CVar* CWorldParam::cvar_modernReflections;

CVar* CWorldParam::cvar_modernMaterialLayers;
CVar* CWorldParam::cvar_modernFullLight;
CVar* CWorldParam::cvar_modernBlendedLamps;
CVar* CWorldParam::cvar_playerLamp;

CVar* CWorldParam::cvar_hwPCF;

CVar* CWorldParam::cvar_extShadowQuality;

CVar* CWorldParam::cvar_projectedTextures;

bool CWorldParam::TextureFilteringCallback(CVar* var, const char* oldValue, const char* value, void* arg) {
    TextureSetFilteringMode(SStrToInt(value));

    return true;
}

bool CWorldParam::MapShadowsCallback(CVar* var, const char* oldValue, const char* newValue, void* arg) {
    if (SStrToInt(newValue)) {
        ConsoleWrite("Terrain shadows enabled.", DEFAULT_COLOR);
        CWorld::enables |= Enables::Enable_Shadow;
    } else {
        ConsoleWrite("Terrain shadows disabled.", DEFAULT_COLOR);
        CWorld::enables &= ~Enables::Enable_Shadow;
    }

    return true;
}

bool CWorldParam::FarClipCallback(CVar* var, const char* oldValue, const char* value, void* arg) {
    World::SetFarClip(SStrToFloat(value));

    return true;
}

bool CWorldParam::HorizonFarClipScaleCallback(CVar* var, const char* oldValue, const char* value, void* arg) {
    World::SetHorizonFarClipScale(SStrToFloat(value));

    return true;
}

bool CWorldParam::ParticleDensityCallback(CVar* var, const char* oldValue, const char* value, void* arg) {
    ParticleSystemManager::SetScaler(SStrToFloat(value));

    return true;
}

bool CWorldParam::ShowFootprintsCallback(CVar* var, const char* oldValue, const char* value, void* arg) {
    if (SStrToInt(value)) {
        ConsoleWrite("Showing foot prints.", DEFAULT_COLOR);
        CWorld::enables |= Enables::Enable_Footprints;
    } else {
        ConsoleWrite("Hiding foot prints.", DEFAULT_COLOR);
        CWorld::enables &= ~Enables::Enable_Footprints;
    }

    return true;
}

bool CWorldParam::FootstepBiasCallback(CVar* var, const char* oldValue, const char* value, void* arg) {
    char buffer[256];
    SStrPrintf(buffer, sizeof(buffer), "Footstep bias set to %f", SStrToFloat(value));
    ConsoleWrite(buffer, DEFAULT_COLOR);

    return true;
}

bool CWorldParam::HardwareOcclusionCallback(CVar* var, const char* oldValue, const char* value, void* arg) {
    if (SStrToInt(value)) {
        ConsoleWrite("Using hardware occlusion test.", DEFAULT_COLOR);
    } else {
        ConsoleWrite("Disabled hardware occlusion test.", DEFAULT_COLOR);
    }

    return true;
}

bool CWorldParam::TerrainAlphaBitDepthCallback(CVar* var, const char* oldValue, const char* value, void* arg) {
    uint32_t depth = SStrToInt(value);

    if (depth == 4 || depth == 8) {
        char buffer[256];
        SStrPrintf(buffer, sizeof(buffer), "Alpha map bit depth set to %dbit on restart.", depth);
        ConsoleWrite(buffer, DEFAULT_COLOR);

        return true;
    }

    ConsoleWrite("Alpha map bit depth must be 4 or 8.", DEFAULT_COLOR);

    return false;
}

bool CWorldParam::GroundEffectDensityCallback(CVar* var, const char* oldValue, const char* value, void* arg) {
    World::SetDetailDoodadDensity(SStrToInt(value));

    return true;
}

bool CWorldParam::GroundEffectDistCallback(CVar* var, const char* oldValue, const char* value, void* arg) {
    World::SetDetailDoodadDist(SStrToFloat(value));

    return true;
}

bool CWorldParam::ObjectFadeCallback(CVar* var, const char* oldValue, const char* value, void* arg) {
    if (SStrToInt(value)) {
        ConsoleWrite("Object distance fade enabled.", DEFAULT_COLOR);
        CWorld::enables |= Enables::Enable_ObjectFade;
    } else {
        ConsoleWrite("Object distance fade disabled.", DEFAULT_COLOR);
        CWorld::enables &= ~Enables::Enable_ObjectFade;
    }

    return true;
}

bool CWorldParam::ObjectFadeZFillCallback(CVar* var, const char* oldValue, const char* value, void* arg) {
    if (SStrToInt(value)) {
        ConsoleWrite("Object distance fade ZFill pass enabled.", DEFAULT_COLOR);
        CWorld::enables |= Enables::Enable_ObjectFadeZFill;
    } else {
        ConsoleWrite("Object distance fade ZFill pass disabled.", DEFAULT_COLOR);
        CWorld::enables &= ~Enables::Enable_ObjectFadeZFill;
    }

    return true;
}

bool CWorldParam::EnvironmentDetailCallback(CVar* var, const char* oldValue, const char* value, void* arg) {
    CWorldScene::ScaleFadeDist(SStrToFloat(value));

    return true;
}

bool CWorldParam::ExtShadowQualityCallback(CVar* var, const char* oldValue, const char* value, void* arg) {
    uint32_t mode = SStrToInt(value);
    ConsoleWrite(CShadowCache::GetShadowModeDesc(mode), DEFAULT_COLOR);

    if (!CShadowCache::ValidateShadowMode(static_cast<EShadowMode>(mode))) {
        return false;
    }

    CShadowCache::SetShadowMode(static_cast<EShadowMode>(mode));

    return true;
}

bool CWorldParam::ProjectedTexturesCallback(CVar* var, const char* oldValue, const char* value, void* arg) {
    if (SStrToInt(value)) {
        ConsoleWrite("Projected textures enabled.", DEFAULT_COLOR);
        CWorld::enables2 |= Enable_ProjectedTextures;
    } else {
        ConsoleWrite("Projected textures disabled.", DEFAULT_COLOR);
        CWorld::enables2 &= ~Enable_ProjectedTextures;
    }

    return true;
}

bool CWorldParam::SpecularCallback(CVar* var, const char* oldValue, const char* newValue, void* arg) {
    if (!SStrToInt(newValue)) {
        ConsoleWrite("Specular disabled on restart.", DEFAULT_COLOR);
        CWorld::enables &= ~Enables::Enable_Specular;

        return true;
    }

    if (g_theGxDevicePtr->Caps().m_shaderTargets[GxSh_Pixel] <= GxShPS_none) {
        ConsoleWrite("Specular not enabled.  Requires pixel shaders.", DEFAULT_COLOR);

        return false;
    }

    ConsoleWrite("Specular enabled on restart.", DEFAULT_COLOR);
    CWorld::enables |= Enables::Enable_Specular;

    return true;
}

bool CWorldParam::BaseMipCallback(CVar* var, const char* oldValue, const char* newValue, void* arg) {
    uint32_t level = SStrToInt(newValue);

    if (level == g_theGxDevicePtr->DeviceBaseMipLevel()) {
        return true;
    }

    g_theGxDevicePtr->DeviceSetBaseMipLevel(level);
    TextureNotifyGxRestart();
    UpdateAllPortraits();
    World::s_texCacheDirty = 1;

    char buffer[256];
    SStrPrintf(buffer, sizeof(buffer), "BaseMip level changed to %d", level);
    ConsoleWrite(buffer, DEFAULT_COLOR);

    return true;
}

bool CWorldParam::BspCacheCallback(CVar* var, const char* oldValue, const char* value, void* arg) {
    if (SStrToInt(value)) {
        if (g_BspDigestCache) {
            ConsoleWrite("Enabling BSP node cache (already enabled, so clearing content.)", DEFAULT_COLOR);
            g_BspDigestCache->Reset();
        } else {
            ConsoleWrite("Enabling BSP node cache (first time - starting up)", DEFAULT_COLOR);
            void* mem = SMemAlloc(sizeof(CAaBspDigestCache), __FILE__, __LINE__, 0);
            g_BspDigestCache = mem ? new (mem) CAaBspDigestCache() : nullptr;
        }
    } else if (g_BspDigestCache) {
        ConsoleWrite("Disabling BSP node cache.", DEFAULT_COLOR);
        CAaBspDigestCache* cache = g_BspDigestCache;

        if (cache) {
            cache->Reset();
            delete cache;
        }

        g_BspDigestCache = nullptr;
    } else {
        ConsoleWrite("BSP node cache already disabled.", DEFAULT_COLOR);
    }

    return true;
}

bool CWorldParam::HWPCFCallback(CVar* var, const char* oldValue, const char* value, void* arg) {
    uint32_t enable = SStrToInt(value);
    uint32_t previous = CWorld::enables2;

    if (enable) {
        if (!g_theGxDevicePtr->Caps().m_rttFormat[12]) {
            ConsoleWrite("Hardware PCF not supported by this graphics card.", DEFAULT_COLOR);

            return false;
        }

        ConsoleWrite("Hardware PCF enabled.", DEFAULT_COLOR);
        CWorld::enables2 |= Enable_HwPcf;
    } else {
        ConsoleWrite("Hardware PCF disabled.", DEFAULT_COLOR);
        CWorld::enables2 &= ~Enable_HwPcf;
    }

    if (previous != CWorld::enables2) {
        CShaderEffect::SetUsePcfFiltering((CWorld::enables2 & Enable_HwPcf) != 0);
        CShadowCache::NotifyTexturesRecreate();
        CMap::InitializePCFShaders();
    }

    return true;
}

/// In yards: the nearest and the farthest World::ValidateFarClip lets the world be seen. The whole number is the end of a slider.
static constexpr float LEAST_FAR_CLIP = 550.0f / 3.0f;
static constexpr float MOST_FAR_CLIP = 1583.0f;

/// What the grass of the newer client is made for. The grass of the game stops nearer: CDetailDoodad::MOST_DIST.
static constexpr float MOST_GROUND_EFFECT_DIST = 320.0f;

void CWorldParam::Initialize() {
    GraphicsQuality::Register();
    CWorldParam::cvar_farClipOverride = CVar::Register("farClipOverride", "Override old world graphic settings", CVAR_FLAGS::CVAR_ARCHIVE, "0", nullptr, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Switch());
    CWorldParam::cvar_mapShadows = CVar::Register("mapShadows", "Video option: Toggle map shadows", CVAR_FLAGS::CVAR_ARCHIVE, "1", CWorldParam::MapShadowsCallback, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Switch());
    CWorldParam::cvar_shadowLevel = CVar::Register("shadowLevel", "How small the shadows drawn on the ground of the older maps are (0-1), from the next start on", CVAR_FLAGS::CVAR_ARCHIVE, "1", nullptr, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Whole(0, 1));
    CWorldParam::cvar_farClip = CVar::Register("farclip", "Far clip plane distance", CVAR_FLAGS::CVAR_ARCHIVE, "350", CWorldParam::FarClipCallback, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Between(LEAST_FAR_CLIP, MOST_FAR_CLIP));
    CWorldParam::cvar_specular = CVar::Register("specular", "Specularity", CVAR_FLAGS::CVAR_ARCHIVE, "0", CWorldParam::SpecularCallback, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Switch());
    CWorldParam::cvar_particleDensity = CVar::Register("particleDensity", "Video option: Particle density", CVAR_FLAGS::CVAR_ARCHIVE, "1.0", CWorldParam::ParticleDensityCallback, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Between(0.1f, 1.0f));
    CWorldParam::cvar_baseMip = CVar::Register("baseMip", "base mipmap level", CVAR_FLAGS::CVAR_ARCHIVE, "0", CWorldParam::BaseMipCallback, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Whole(0, 1));
    CWorldParam::cvar_textureLeastSide = CVar::Register("textureLeastSide", "While the memory of the card is short, the textures in use are not made smaller than this, in texels on a side (64-1024), taken for the power of two under it. More is sharper and may not fit. At once", CVAR_FLAGS::CVAR_ARCHIVE, "256", nullptr, CATEGORY_GRAPHICS, false, nullptr, false,
        CVarLimits::Whole(static_cast<int32_t>(LevelsChoice::KEPT_SIDE), 1024));
    TextureLevelsSetLeastSide([] { return static_cast<uint32_t>(CWorldParam::cvar_textureLeastSide->m_intValue); });
    CWorldParam::cvar_horizonFarClip = CVar::Register("horizonFarclipScale", "Far clip plane scale for horizon", CVAR_FLAGS::CVAR_ARCHIVE, "4.0", CWorldParam::HorizonFarClipScaleCallback, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Between(3.0f, 6.0f));
    CWorldParam::cvar_showFootprints = CVar::Register("showfootprints", "toggles rendering of footprints", CVAR_FLAGS::CVAR_ARCHIVE, "1", CWorldParam::ShowFootprintsCallback, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Switch());
    CWorldParam::cvar_bspCache = CVar::Register("bspcache", "BSP node caching", CVAR_FLAGS::CVAR_ARCHIVE, "1", CWorldParam::BspCacheCallback, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Switch());
    CWorldParam::cvar_footstepBias = CVar::Register("footstepBias", "Unit footstep depth bias", CVAR_FLAGS::CVAR_ARCHIVE, "0.125", CWorldParam::FootstepBiasCallback, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Between(0.0f, 1.0f));
    CWorldParam::cvar_occlusion = CVar::Register("occlusion", "Use hardware occlusion test", CVAR_FLAGS::CVAR_ARCHIVE, "1", CWorldParam::HardwareOcclusionCallback, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Switch());
    CWorldParam::cvar_terrainAlphaBitDepth = CVar::Register("terrainAlphaBitDepth", "Terrain alpha map bit depth", CVAR_FLAGS::CVAR_ARCHIVE, "8", CWorldParam::TerrainAlphaBitDepthCallback, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Whole(4, 8));
    CWorldParam::cvar_groundEffectDensity = CVar::Register("groundEffectDensity", "Ground effect density", CVAR_FLAGS::CVAR_ARCHIVE, "16", CWorldParam::GroundEffectDensityCallback, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Whole(16, 256));
    CWorldParam::cvar_groundEffectDist = CVar::Register("groundEffectDist", "Ground effect dist", CVAR_FLAGS::CVAR_ARCHIVE, "70.0", CWorldParam::GroundEffectDistCallback, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Between(0.0f, MOST_GROUND_EFFECT_DIST));
    CWorldParam::cvar_objectFade = CVar::Register("objectFade", "Fade objects into view", CVAR_FLAGS::CVAR_ARCHIVE, "1", CWorldParam::ObjectFadeCallback, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Switch());
    CWorldParam::cvar_objectFadeZFill = CVar::Register("objectFadeZFill", "Fade objects using ZFill pass ", CVAR_FLAGS::CVAR_ARCHIVE, "0", CWorldParam::ObjectFadeZFillCallback, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Switch());
    CWorldParam::cvar_environmentDetail = CVar::Register("environmentDetail", "Environment detail", CVAR_FLAGS::CVAR_ARCHIVE, "1.0", CWorldParam::EnvironmentDetailCallback, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Between(0.5f, 2.0f));
    CWorldParam::cvar_hwPCF = CVar::Register("hwPCF", "Hardware PCF Filtering", CVAR_FLAGS::CVAR_ARCHIVE, "1", CWorldParam::HWPCFCallback, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Switch());
    CWorldParam::cvar_modernReflections = CVar::Register("modernReflections", "The metal and the glass of the newer buildings, models and particles show what is around (0-1)", CVAR_FLAGS::CVAR_ARCHIVE, "1", nullptr, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Switch());
    CWorldParam::cvar_modernMaterialLayers = CVar::Register("modernMaterialLayers", "The surfaces of the newer buildings, models and particles have all of their textures, or the first one alone (0-1)", CVAR_FLAGS::CVAR_ARCHIVE, "1", nullptr, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Switch());
    CWorldParam::cvar_modernFullLight = CVar::Register("modernFullLight", "The newer buildings and models are lit from the sky, the horizon and the ground, each on the sides that face it (0-1). With 0 a cheaper program lights all sides alike, without glow and with fewer mirrors: another picture, not the same one with less in it. At once, some frames later the first time", CVAR_FLAGS::CVAR_ARCHIVE, "1", nullptr, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Switch());
    CWorldParam::cvar_modernBlendedLamps = CVar::Register("modernBlendedLamps", "The lamps and the shadow of the sun reach the see-through surfaces of the newer buildings and models (0-1). At once, some frames later the first time", CVAR_FLAGS::CVAR_ARCHIVE, "1", nullptr, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Switch());
    CWorldParam::cvar_extShadowQuality = CVar::Register("extShadowQuality", "Quality of exterior shadows (0-5)", CVAR_FLAGS::CVAR_ARCHIVE, "0", CWorldParam::ExtShadowQualityCallback, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Whole(0, 5));
    CWorldParam::cvar_projectedTextures = CVar::Register("projectedTextures", "Projected Textures", CVAR_FLAGS::CVAR_ARCHIVE, "0", CWorldParam::ProjectedTexturesCallback, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Switch());
    CWorldParam::cvar_modernGround = CVar::Register("modernGround", "Draws the ground of the newer maps from the card (0-1), from the next map loaded on", CVAR_FLAGS::CVAR_ARCHIVE, "1", nullptr, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Switch());
    CWorldParam::cvar_modernGroundBlend = CVar::Register("modernGroundBlend", "The layers of the ground of the newer maps mix by their pictures of heights (0-1), 0 by their weights alone. At once, some frames later the first time", CVAR_FLAGS::CVAR_ARCHIVE, "1", nullptr, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Switch());
    CWorldParam::cvar_modernGroundLayers = CVar::Register("modernGroundLayers", "How many times four layers the ground of the newer maps shows (1-2): with 1 the layers from the fifth on are left out. At once, some frames later the first time", CVAR_FLAGS::CVAR_ARCHIVE, "2", nullptr, CATEGORY_GRAPHICS, false, nullptr, false,
        CVarLimits::Whole(static_cast<int32_t>(ModernPrograms::GROUND_LAYER_SETS_BOUNDS.least), static_cast<int32_t>(ModernPrograms::GROUND_LAYER_SETS_BOUNDS.most)));
    CWorldParam::cvar_wmoLodFade = CVar::Register("wmoLodFade", "The seconds a newer building or model takes from one level of detail to the next, 0 for a change at once (0-10)", CVAR_FLAGS::CVAR_ARCHIVE, "0.5", nullptr, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Between(0.0f, 10.0f));
    CWorldParam::cvar_modernFarGround = CVar::Register("modernFarGround", "Draws the ground of the newer maps from its own coarse files where it is far (0-1)", CVAR_FLAGS::CVAR_ARCHIVE, "1", nullptr, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Switch());
    CWorldParam::cvar_modernGroundLightScale = CVar::Register("modernGroundLightScale", "The size of the pictures that give the programs of the newer client the shadows and the lamps, to that of the screen (0.25-1)", CVAR_FLAGS::CVAR_ARCHIVE, "1", nullptr, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Between(0.25f, 1.0f));
    ScreenPassDraw::Register();
    ScreenFogDraw::Register();
    PlaceFogDraw::Register();
    SmoothEdges::Register();
    PlacedObjects::Register();
    SkyDraw::Register();
    DayNight::RegisterSettings();
    SunRayDraw::Register();
    GrassDraw::Register();
    WaterDraw::Register();
    MirrorDraw::Register();
    DetailLevels::Register();
    CRibbonEmitter::RegisterSettings();
    NewerTrails::RegisterSettings();
    CWorldParam::cvar_modernModels = CVar::Register("modernModels", "Shows the models that the newer maps and buildings name by number, from the next map loaded on", CVAR_FLAGS::CVAR_ARCHIVE, "1", nullptr, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Switch());
    CWorldParam::cvar_playerLamp = CVar::Register("playerLamp", "Where the programs of the newer client draw the map, the character of the player carries a light, as in that client (0-1), whatever localLights says", CVAR_FLAGS::CVAR_ARCHIVE, "1", nullptr, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Switch());
    CWorldParam::cvar_modernStockModels = CVar::Register("modernStockModels", "Where the programs of the newer client draw the map, has them draw the models of the stock files too (0-1)", CVAR_FLAGS::CVAR_ARCHIVE, "1", nullptr, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Switch());
    CWorldParam::cvar_modernStockMaps = CVar::Register("modernStockMaps", "Draws the maps of the older files with the programs of the newer client (0-1), from the next map loaded on", CVAR_FLAGS::CVAR_ARCHIVE, "1", nullptr, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Switch());
    CWorldParam::cvar_modernModelsEverywhere = CVar::Register("modernModelsEverywhere", "On the stock maps too, and in windows, draws the models of the newer files with the programs of the player's files (0-1)", CVAR_FLAGS::CVAR_ARCHIVE, "1", nullptr, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Switch());
    CWorldParam::cvar_modernParticles = CVar::Register("modernParticles", "Draws the particles of the newer models, with the particle programs of the player's files (0-1)", CVAR_FLAGS::CVAR_ARCHIVE, "1", nullptr, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Switch());
    ModelFileParticles::SetSetting([] { return CWorldParam::cvar_modernParticles->m_intValue != 0; });
    CWorldParam::cvar_modernSoftParticles = CVar::Register("modernSoftParticles", "How the particles of the newer models fade near what is behind them: 0 all of them over one yard, 1 as their files ask, 2 also near the eye and far away", CVAR_FLAGS::CVAR_ARCHIVE, ParticleEdges::DEFAULT_RULE, nullptr, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Whole(0, static_cast<int32_t>(ParticleEdges::Rule::ByFileAndDistance)));
    CWorldParam::cvar_particleFarDistance = CVar::Register("particleFarDistance", "With modernSoftParticles 2: how far away the particles of the newer models are gone, in yards (200-1583). Where farclip is more, it is farclip. At once", CVAR_FLAGS::CVAR_ARCHIVE, "1000", nullptr, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Between(200.0f, 1583.0f));
    ModelFileParticles::SetEdges([] {
        return ParticleEdges::Settings{ static_cast<ParticleEdges::Rule>(CWorldParam::cvar_modernSoftParticles->m_intValue), World::farClip, CWorldParam::cvar_particleFarDistance->m_floatValue };
    });
    // The setting of the water (WaterDraw::Register): one for all that bends what is behind it.
    ModelFileParticles::SetBending([] {
        static const CVar* const s_refraction = CVar::Lookup("refraction");
        return static_cast<uint32_t>(s_refraction->m_intValue);
    });
    CVar::Register("spellEffectLevel", "Video Option: Spell Effects", CVAR_FLAGS::CVAR_ARCHIVE, "9", nullptr, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Whole(0, 9));

    // Another card changes nothing of it: how well the world is drawn is what the player chose, and the highest until then.
    GraphicsQuality::Fill();
    AddConsoleDeviceDefaultCallback(CWorldParam::SetDefaults);
}
