#include "game/world/visibility/ScreenPassDraw.h"

#include <algorithm>

#include "engine/console/ConsoleVar.h"
#include "engine/console/Types.h"
#include "engine/graphics/device/CGxDevice.h"
#include "engine/graphics/device/Gx.h"
#include "engine/graphics/device/ScreenPassRenderer.h"
#include "engine/graphics/shader-effects/ShadowCache.h"
#include "engine/models/M2Scene.h"
#include "game/world/World.h"
#include "game/world/WorldParam.h"
#include "game/world/buildings/BuildingScene.h"
#include "game/world/lighting/ViewFrame.h"
#include "game/world/map/CMap.h"

namespace {

CVar* s_ssao;
CVar* s_assaoBlurPassCount;
CVar* s_assaoRadius;
CVar* s_assaoShadowMult;
CVar* s_ssaoStrength;
CVar* s_assaoShadowPower;
CVar* s_assaoShadowClamp;
CVar* s_assaoFadeOutFrom;
CVar* s_assaoFadeOutTo;
CVar* s_assaoHorizonAngleThresh;
CVar* s_assaoSharpness;
CVar* s_assaoDetailShadowStrength;
CVar* s_assaoAdaptiveQualityLimit;
CVar* s_shadowMode;
CVar* s_prepassModels;
CVar* s_depthFade;
CVar* s_shadowBlendCascades;
CVar* s_localLights;
CVar* s_maxLightDist;
CVar* s_lightBufferPacked;
CVar* s_depthEqual;
bool s_isOpen;
ModernPrograms::PassSettings s_settings;

CVar* Add(const char* name, const char* help, const char* value, const CVarLimits& limits) {
    return CVar::Register(name, help, CVAR_FLAGS::CVAR_ARCHIVE, value, nullptr, CATEGORY_GRAPHICS, false, nullptr, false, limits);
}

CVarLimits Within(const ModernPrograms::Bounds<float>& bounds) {
    return CVarLimits::Between(bounds.least, bounds.most);
}

ModernPrograms::OcclusionValues ReadOcclusion() {
    ModernPrograms::OcclusionValues values;
    values.radius = s_assaoRadius->m_floatValue;
    values.multiplier = s_assaoShadowMult->m_floatValue;
    values.strength = s_ssaoStrength->m_floatValue;
    values.power = s_assaoShadowPower->m_floatValue;
    values.clamp = s_assaoShadowClamp->m_floatValue;
    values.fadeTo = s_assaoFadeOutTo->m_floatValue;
    values.fadeFrom = std::min(s_assaoFadeOutFrom->m_floatValue, values.fadeTo);
    values.horizon = s_assaoHorizonAngleThresh->m_floatValue;
    values.sharpness = s_assaoSharpness->m_floatValue;
    values.detail = s_assaoDetailShadowStrength->m_floatValue;
    values.adaptiveLimit = s_assaoAdaptiveQualityLimit->m_floatValue;
    return values;
}

ModernPrograms::PassSettings ReadSettings() {
    ModernPrograms::PassSettings settings;
    settings.ssao = static_cast<uint32_t>(s_ssao->m_intValue);
    settings.ssaoBlur = static_cast<uint32_t>(s_assaoBlurPassCount->m_intValue);
    // Without maps of the sun there is nothing for the mask to read.
    const bool fitted = CShadowCache::IsFitted();
    const uint32_t maps = fitted ? CShadowCache::s_mapCount : ModernPrograms::MAX_SHADOW_MAPS;
    settings.shadowMaps = ScreenPassDraw::ShowsSunShadows() && CWorldParam::cvar_extShadowQuality->m_intValue > 0 ? maps : 0;
    settings.shadowBlendCascades = s_shadowBlendCascades->m_intValue != 0;
    // Only the maps fitted to the view leave a margin around what they hold for the wider read.
    settings.shadowSoft = fitted && CShadowCache::s_fit.soft;
    // That of the player alone too.
    settings.localLights = ViewFrame::HasLamps();
    settings.lightFormat = s_lightBufferPacked->m_intValue ? ModernPrograms::LightImageFormat::Packed : ModernPrograms::LightImageFormat::Float16;
    settings.motion = false;
    // The see-through models that fade against the depth take the one the passes need: without a pass they do not fade.
    settings.depthReadLater = false;
    return settings;
}

bool HasPass(const ModernPrograms::PassSettings& settings) {
    return settings.ssao || settings.shadowMaps || settings.localLights;
}

ScreenPassRenderer* Renderer() {
    return g_theGxDevicePtr ? g_theGxDevicePtr->ScreenPasses() : nullptr;
}

} // namespace

void ScreenPassDraw::Register() {
    s_ssao = Add("ssao", "The occlusion of the corners on the maps that the programs of the newer client draw (0-4), 0 for none", "4", CVarLimits::Whole(0, 4));
    s_assaoBlurPassCount = Add("assaoBlurPassCount", "How many times the occlusion of the corners is smoothed (0-2)", "2", CVarLimits::Whole(0, 2));
    using Occlusion = ModernPrograms::OcclusionValues;
    s_assaoRadius = Add("assaoRadius", "How far around a point the occlusion of the corners looks, in yards (0.5-10). At once", "1.85", Within(Occlusion::RADIUS_BOUNDS));
    s_assaoShadowMult = Add("assaoShadowMult", "How much the occlusion of the corners darkens (0-5), 0 for not at all. At once", "1.1", Within(Occlusion::MULTIPLIER_BOUNDS));
    s_ssaoStrength = Add("ssaoStrength", "Multiplies assaoShadowMult (0-4.3). At once", "2", Within(Occlusion::STRENGTH_BOUNDS));
    s_assaoShadowPower = Add("assaoShadowPower", "The power of the occlusion of the corners (0.5-5): a larger one leaves the light corners lighter. At once", "1.34", Within(Occlusion::POWER_BOUNDS));
    s_assaoShadowClamp = Add("assaoShadowClamp", "The most the occlusion of the corners darkens a point (0-1). At once", "0.98", Within(Occlusion::CLAMP_BOUNDS));
    s_assaoFadeOutFrom = Add("assaoFadeOutFrom", "From how far on the occlusion of the corners fades out, in yards (0-1000). Past assaoFadeOutTo it is taken as that. At once", "50", Within(Occlusion::FADE_BOUNDS));
    s_assaoFadeOutTo = Add("assaoFadeOutTo", "How far away the occlusion of the corners ends, in yards (0-1000). At once", "300", Within(Occlusion::FADE_BOUNDS));
    s_assaoHorizonAngleThresh = Add("assaoHorizonAngleThresh", "How far something must rise over a surface for the occlusion of the corners to count it (0-0.5): more leaves flat surfaces clean, and loses low edges. At once", "0.06", Within(Occlusion::HORIZON_BOUNDS));
    s_assaoSharpness = Add("assaoSharpness", "How well the smoothing of the occlusion of the corners stops at edges (0-1). At once", "0.98", Within(Occlusion::SHARPNESS_BOUNDS));
    s_assaoDetailShadowStrength = Add("assaoDetailShadowStrength", "How much the occlusion of the corners shows of the smallest details (0-1). At once", "0.5", Within(Occlusion::DETAIL_BOUNDS));
    s_assaoAdaptiveQualityLimit = Add("assaoAdaptiveQualityLimit", "With ssao 4, the share of its points that the occlusion of the corners may take over the whole picture (0-1). At once", "0.45", Within(Occlusion::ADAPTIVE_LIMIT_BOUNDS));
    s_shadowMode = Add("shadowMode", "The shadow of the sun on the ground and the walls of the maps that the programs of the newer client draw (0-1), 0 for none", "1", CVarLimits::Switch());
    s_shadowBlendCascades = Add("shadowBlendCascades", "Mixes two shadow maps of the sun where they meet (0-1)", "1", CVarLimits::Switch());
    s_localLights = Add("localLights", "The lamps of the maps that the programs of the newer client draw give light (0-1). The one the player carries has its own setting, playerLamp", "1", CVarLimits::Switch());
    s_maxLightDist = Add("maxLightDist", "How far the lamps give light to what does not read the picture of the lamps, in yards (100-2048): see-through surfaces, lit fog, grass and what is not in the prepass. The solid ground, walls and models take the lamps at any distance. A far one parts the lamps less well near the eye. At once", "800",
        CVarLimits::Between(ModernPrograms::LEAST_LIGHT_DISTANCE, ModernPrograms::MOST_LIGHT_DISTANCE));
    s_lightBufferPacked = Add("lightBufferPacked", "The picture of the lamps takes half the memory, for the same picture within 1 of 255 (0-1)", "0", CVarLimits::Switch());
    s_prepassModels = Add("prepassModels", "On the maps that the programs of the newer client draw the models give their depth before the colours, so that the occlusion of the corners sees furniture, fences and trees, and the card works out no colour behind them (0-1)", "1", CVarLimits::Switch());
    s_depthFade = Add("DepthBasedOpacity", "On the maps that the programs of the newer client draw mist and other see-through models fade out where they come near the ground and the walls (0-1). It needs ssao, shadowMode, localLights or playerLamp: with all of them at 0 there is no depth to fade against", "1", CVarLimits::Switch());
    s_depthEqual = Add("prepassDepthEqual", "After the prepass of the passes over the screen the colours are drawn where the depth is equal, without writing it (0-1)", "1", CVarLimits::Switch());
}

bool ScreenPassDraw::AsksForModels() {
    return Renderer() && s_ssao && CMap::DrawsNewer() && HasModels() && (HasPass(ReadSettings()) || Renderer()->TakesPrepassAlone());
}

bool ScreenPassDraw::ExpectsDepth() {
    return AsksForModels() && Renderer()->ExpectsDepth();
}

bool ScreenPassDraw::Open() {
    s_isOpen = false;
    ScreenPassRenderer* const renderer = Renderer();

    if (!renderer || !s_ssao || !CMap::DrawsNewer()) {
        return false;
    }

    renderer->BeginView(s_depthFade->m_intValue != 0);

    // The pictures are of the whole target, and what reads them takes a pixel of the target for a pixel of the view.
    constexpr float EDGE = 1.0f / 65536.0f;
    float minX, maxX, minY, maxY, minZ, maxZ;
    GxXformViewport(minX, maxX, minY, maxY, minZ, maxZ);

    if (minX > EDGE || minY > EDGE || maxX < 1.0f - EDGE || maxY < 1.0f - EDGE) {
        return false;
    }

    // All off: the prepass alone.
    s_settings = ReadSettings();
    s_isOpen = renderer->Prepare(s_settings);
    return s_isOpen;
}

bool ScreenPassDraw::IsOpen() {
    ScreenPassRenderer* const renderer = Renderer();
    return s_isOpen && renderer && renderer->IsReady();
}

bool ScreenPassDraw::ShowsSunShadows() {
    return !s_shadowMode || s_shadowMode->m_intValue > 0;
}

bool ScreenPassDraw::ShowsLamps() {
    return !s_localLights || s_localLights->m_intValue != 0;
}

float ScreenPassDraw::LampDistance() {
    return s_maxLightDist ? s_maxLightDist->m_floatValue : ModernPrograms::USUAL_LIGHT_CELLS.farthest;
}

bool ScreenPassDraw::HasPasses() {
    return HasPass(s_settings);
}

bool ScreenPassDraw::HasOcclusion() {
    return s_settings.ssao != 0;
}

bool ScreenPassDraw::HasModels() {
    return !s_prepassModels || s_prepassModels->m_intValue != 0;
}

bool ScreenPassDraw::TestsDepthEqual() {
    ScreenPassRenderer* const renderer = Renderer();

    if (!IsOpen() || !renderer->SharesDepth()) {
        return false;
    }

    return s_depthEqual->m_intValue != 0;
}

bool ScreenPassDraw::Begin() {
    ScreenPassRenderer* const renderer = Renderer();
    return IsOpen() && renderer->Begin();
}

void ScreenPassDraw::End(BuildingScene& scene) {
    // The models are drawn after the world: their depths and normals come here, ahead of their colours.
    if (CM2Scene* const models = World::s_m2Scene) {
        models->DrawDepths();
    }

    ScreenPassFrame frame;
    frame.frame = scene.Frame();
    frame.sun = scene.Sun();
    frame.lamps = s_settings.localLights ? scene.Lamps() : std::span<const ModernPrograms::Lamp>();
    frame.occlusion = ReadOcclusion();
    Renderer()->End(frame);
}

void ScreenPassDraw::Close() {
    s_isOpen = false;
}
