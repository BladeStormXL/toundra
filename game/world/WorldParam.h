#pragma once

#include <cstdint>
#include "game/app/console/ConsoleDevice.h"

struct CVar;

class CWorldParam {
    public:
    static CVar* cvar_mapShadows;
    static CVar* cvar_shadowLevel;
    static CVar* cvar_farClip;
    static CVar* cvar_specular;
    static CVar* cvar_particleDensity;
    static CVar* cvar_baseMip;
    static CVar* cvar_textureLeastSide;
    static CVar* cvar_horizonFarClip;
    static CVar* cvar_showFootprints;
    static CVar* cvar_bspCache;
    static CVar* cvar_footstepBias;
    static CVar* cvar_occlusion;
    static CVar* cvar_groundEffectDensity;
    static CVar* cvar_groundEffectDist;
    static CVar* cvar_terrainAlphaBitDepth;
    static CVar* cvar_farClipOverride;
    static CVar* cvar_objectFade;
    static CVar* cvar_objectFadeZFill;
    static CVar* cvar_environmentDetail;
    static CVar* cvar_hwPCF;
    static CVar* cvar_extShadowQuality;
    static CVar* cvar_projectedTextures;
    /// GroundDraw reads it when a map is loaded.
    static CVar* cvar_modernGround;
    static CVar* cvar_modernGroundBlend;
    static CVar* cvar_modernGroundLayers;
    /// CoarseGroundDraw reads it in every frame.
    static CVar* cvar_modernFarGround;
    static CVar* cvar_wmoLodFade;
    /// CMap::LoadModelsByNumber reads it when a map is loaded.
    static CVar* cvar_modernModels;
    static CVar* cvar_modernStockModels;
    /// CMap::LoadWdt reads it when a map is loaded: CMap::DrawsNewer.
    static CVar* cvar_modernStockMaps;
    static CVar* cvar_modernModelsEverywhere;
    static CVar* cvar_modernParticles;
    static CVar* cvar_modernSoftParticles;
    static CVar* cvar_particleFarDistance;
    static CVar* cvar_modernGroundLightScale;
    static CVar* cvar_modernReflections;
    static CVar* cvar_modernMaterialLayers;
    static CVar* cvar_modernFullLight;
    static CVar* cvar_modernBlendedLamps;
    static CVar* cvar_playerLamp;

    static bool BspCacheCallback(CVar* var, const char* oldValue, const char* value, void* arg);
    static bool CloudLODCallback(CVar* var, const char* oldValue, const char* value, void* arg);
    static void Destroy();
    static bool EnvironmentDetailCallback(CVar* var, const char* oldValue, const char* value, void* arg);
    static bool ExtShadowQualityCallback(CVar* var, const char* oldValue, const char* value, void* arg);
    static bool FootstepBiasCallback(CVar* var, const char* oldValue, const char* value, void* arg);
    static bool GroundEffectDensityCallback(CVar* var, const char* oldValue, const char* value, void* arg);
    static bool GroundEffectDistCallback(CVar* var, const char* oldValue, const char* value, void* arg);
    static bool HardwareOcclusionCallback(CVar* var, const char* oldValue, const char* value, void* arg);
    static bool HorizonFarClipScaleCallback(CVar* var, const char* oldValue, const char* value, void* arg);
    static bool HWPCFCallback(CVar* var, const char* oldValue, const char* value, void* arg);
    static void Initialize();
    static bool ObjectFadeCallback(CVar* var, const char* oldValue, const char* value, void* arg);
    static bool ObjectFadeZFillCallback(CVar* var, const char* oldValue, const char* value, void* arg);
    static bool ProjectedTexturesCallback(CVar* var, const char* oldValue, const char* value, void* arg);
    static void SetDefaults(OPTION_PAGE page);
    static bool ShowFootprintsCallback(CVar* var, const char* oldValue, const char* value, void* arg);
    static bool TerrainAlphaBitDepthCallback(CVar* var, const char* oldValue, const char* value, void* arg);
    static bool TextureFilteringCallback(CVar* var, const char* oldValue, const char* value, void* arg);

    private:
    static bool BaseMipCallback(CVar* var, const char* oldValue, const char* newValue, void* arg);
    static bool FarClipCallback(CVar* var, const char* oldValue, const char* value, void* arg);
    static bool MapShadowsCallback(CVar* var, const char* oldValue, const char* newValue, void* arg);
    static bool ParticleDensityCallback(CVar* var, const char* oldValue, const char* value, void* arg);
    static bool SpecularCallback(CVar* var, const char* oldValue, const char* newValue, void* arg);
};
