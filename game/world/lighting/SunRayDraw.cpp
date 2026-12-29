#include "game/world/lighting/SunRayDraw.h"

#include <algorithm>
#include <array>
#include <unordered_map>
#include "engine/console/ConsoleVar.h"
#include "engine/console/Types.h"
#include "engine/graphics/device/CGxDevice.h"
#include "engine/math/C44Matrix.h"
#include "engine/math/CImVector.h"
#include "game/data/Tables.h"
#include "game/data/db2/LightRows.h"
#include "game/world/World.h"
#include "game/world/lighting/DayNight.h"
#include "game/world/lighting/DayNight__DNInfo.h"
#include "game/world/lighting/LightState.h"
#include "game/world/map/CMap.h"

namespace {

/// The mountains of the horizon reach s_skyMinZ in the depth buffer, and the sky is behind it: a few steps of a buffer of 24 bits.
constexpr float BEHIND_HORIZON = 3.0e-7f;
/// From this part of the light on, the rows without rays win. A CHOICE OF THIS CLIENT: the files do not say what two lights over one
/// place give when one alone has rays.
constexpr float MOST_OF_LIGHT = 0.5f;

CVar* s_sunShafts;
CVar* s_sunShaftsDownscale;
CVar* s_sunShaftsPasses;

ModernPrograms::Matrix Values(const C44Matrix& matrix) {
    ModernPrograms::Matrix values;
    std::copy_n(&matrix.a0, values.m.size(), values.m.begin());
    return values;
}

using ShaftsByLight = std::unordered_map<uint32_t, const LightShaftRow*>;

/// By the id of the LightData row. The tables stay as they are for the session.
const ShaftsByLight& Shafts() {
    static const ShaftsByLight s_shafts = [] {
        ShaftsByLight shafts;

        for (const LightParamsLightShaftRow& row : g_table<LightParamsLightShaftRow>.Rows()) {
            if (const LightShaftRow* const shaft = g_table<LightShaftRow>.Find(row.lightShaftId)) {
                shafts.emplace(row.lightDataId, shaft);
            }
        }

        return shafts;
    }();
    return s_shafts;
}

/** The mean of what the lights over a place say of the rays, each by the part it has in the light. */
class LightMix {
    public:
    /// Null: a light that says nothing of them.
    void Add(const LightShaftRow* row, float part) {
        ModernPrograms::SunRayLight light;

        if (row) {
            light.length = row->length;
            light.strength = row->strength;
            light.colour = { static_cast<float>(row->color >> 16 & 0xFF) / 255.0f, static_cast<float>(row->color >> 8 & 0xFF) / 255.0f, static_cast<float>(row->color & 0xFF) / 255.0f };
            light.colourShare = row->color & 0xFFFFFF ? 1.0f : 0.0f;
        }

        if (!(light.length > 0.0f) || !(light.strength > 0.0f)) {
            this->m_without += part;
            return;
        }

        this->m_with += part;
        this->m_sum.length += light.length * part;
        this->m_sum.strength += light.strength * part;
        this->m_sum.colourShare += light.colourShare * part;
        this->m_sum.colour.x += light.colour.x * part;
        this->m_sum.colour.y += light.colour.y * part;
        this->m_sum.colour.z += light.colour.z * part;
    }

    /// A light without rays is taken or left, never mixed with the others.
    ModernPrograms::SunRayLight Result() const {
        if (this->m_without > MOST_OF_LIGHT || !(this->m_with > 0.0f)) {
            ModernPrograms::SunRayLight none;
            none.length = none.strength = 0.0f;
            return none;
        }

        ModernPrograms::SunRayLight light = this->m_sum;

        for (float* const number : { &light.length, &light.strength, &light.colourShare, &light.colour.x, &light.colour.y, &light.colour.z }) {
            *number /= this->m_with;
        }

        return light;
    }

    private:
    ModernPrograms::SunRayLight m_sum = { {}, 0.0f, 0.0f, 0.0f };
    float m_with = 0.0f;
    float m_without = 0.0f;
};

/// Without a row a light has what ModernPrograms::SunRayLight says of such a place.
ModernPrograms::SunRayLight LightOfPlace() {
    const DayNight::LightState& state = DayNight::State();
    const ShaftsByLight& shafts = Shafts();

    if (shafts.empty() || state.liquidLight || state.overrideLight) {
        return {};
    }

    const auto find = [&](const LightDataRow* row) {
        const auto found = row ? shafts.find(row->id) : shafts.end();
        return found == shafts.end() ? nullptr : found->second;
    };
    LightMix mix;
    float left = 1.0f;

    for (uint32_t i = 0; i < state.coverCount; i++) {
        const DayNight::LightCover& cover = state.covers[i];
        mix.Add(find(cover.before), cover.share * (1.0f - cover.t));
        mix.Add(find(cover.after), cover.share * cover.t);
        left -= cover.share;
    }

    mix.Add(nullptr, std::max(left, 0.0f));
    return mix.Result();
}

} // namespace

void SunRayDraw::Register() {
    s_sunShafts = CVar::Register("sunShafts", "Where the programs of the newer client draw the map, the rays of the sun between what hides it (0-2). 0 for the glare alone, 1 for rays with hard edges", CVAR_FLAGS::CVAR_ARCHIVE, "2", nullptr, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Whole(0, 2));
    s_sunShaftsDownscale = CVar::Register("sunShaftsDownscale", "The size of the pictures the rays of the sun are made in: 0 that of the screen, 1 half of it each way, 2 a quarter. At once", CVAR_FLAGS::CVAR_ARCHIVE, "2", nullptr, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Whole(0, 2));
    s_sunShaftsPasses = CVar::Register("sunShaftsPasses", "How many times the rays of the sun are spread (1-4): with fewer they are shorter and show their steps. At once", CVAR_FLAGS::CVAR_ARCHIVE, "3", nullptr, CATEGORY_GRAPHICS, false, nullptr, false,
        CVarLimits::Whole(static_cast<int32_t>(ModernPrograms::SUN_RAY_SPREADS_BOUNDS.least), static_cast<int32_t>(ModernPrograms::SUN_RAY_SPREADS_BOUNDS.most)));
}

std::optional<SunRayDraw::Rays> SunRayDraw::Choose() {
    SunRaysRenderer* const renderer = g_theGxDevicePtr->SunRays();

    // Where no sky is seen no ray is either, and the plain glare is lowered by what hides the sun.
    if (!renderer || !s_sunShafts || s_sunShafts->m_intValue <= 0 || !CMap::DrawsNewer() || !CWorldScene::ShowsSky()) {
        return std::nullopt;
    }

    Rays rays;
    rays.settings.sunShafts = static_cast<uint32_t>(s_sunShafts->m_intValue);
    const SunRaysRenderer::Found found = renderer->Find(rays.settings, s_skyMinZ + BEHIND_HORIZON);

    if (found.state != SunRaysRenderer::State::Ready) {
        return std::nullopt;
    }

    rays.values = found.values;
    rays.values.scale = std::array{ ModernPrograms::PictureScale::Screen, ModernPrograms::PictureScale::Half, ModernPrograms::PictureScale::Quarter }[s_sunShaftsDownscale->m_intValue];
    rays.values.spreads = static_cast<uint32_t>(s_sunShaftsPasses->m_intValue);
    ModernPrograms::Frame frame;
    const CGxMatrixStack& toView = g_theGxDevicePtr->m_xforms[GxXform_View];
    frame.groundToView = Values(toView.m_mtx[toView.m_level]);
    frame.viewToClip = Values(g_theGxDevicePtr->m_projNative);
    // The sun that is seen, not where the light of the world comes from.
    const C3Vector way = DayNight::g_planets.m_sun.m_pos - DayNight::g_dnInfo.cameraPos;
    rays.choice = ModernPrograms::ChooseSunRays(rays.settings, {}, frame, { way.x, way.y, way.z }, LightOfPlace(), rays.values);

    if (rays.choice.glareDraw == ModernPrograms::SunGlareDraw::Plain) {
        return std::nullopt;
    }

    return rays;
}

bool SunRayDraw::Draw(const Rays& rays, const Glare& glare) {
    constexpr std::array<uint32_t, 6> ORDER = { 0, 2, 1, 1, 2, 3 };
    const CGxMatrixStack& toView = g_theGxDevicePtr->m_xforms[GxXform_View];
    SunRaysView view;
    view.settings = rays.settings;
    view.values = rays.values;
    view.choice = rays.choice;
    view.toClip = Values(glare.world * toView.m_mtx[toView.m_level] * g_theGxDevicePtr->m_projNative);
    view.texture = glare.texture;
    const std::array<float, 4> plain = { glare.colour.r / 255.0f, glare.colour.g / 255.0f, glare.colour.b / 255.0f, glare.alpha };
    const std::array<float, 4> colour = ModernPrograms::SunGlareColour(rays.choice, plain);

    for (size_t i = 0; i < ORDER.size(); i++) {
        view.corners[i] = { glare.corners[ORDER[i]], colour, glare.texels[ORDER[i]] };
    }

    return g_theGxDevicePtr->SunRays()->Draw(view);
}
