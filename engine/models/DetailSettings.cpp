#include <vector>
#include "engine/base/Jobs.h"
#include "engine/console/ConsoleVar.h"
#include "engine/console/GraphicsQuality.h"
#include "engine/console/Types.h"
#include "engine/models/DetailLevels.h"

// The settings of DetailLevels.h in the console and in the file of the settings.

namespace DetailLevels {

namespace {

/// In the order of Settings; empty before Register.
std::vector<CVar*> s_cvars;

/// The distances the levels are counted in.
constexpr float Values::*DISTANCES[] = { &Values::entityLodDist, &Values::entityLodOffset, &Values::wmoLodDist, &Values::terrainLodDist, &Values::terrainLodDiv };

float s_enlargement = 1.0f;

} // namespace

void Register() {
    s_cvars.clear();

    for (const Setting& setting : Settings()) {
        s_cvars.push_back(CVar::Register(setting.name, setting.help, CVAR_FLAGS::CVAR_ARCHIVE, GraphicsQuality::Text(Defaults().*setting.place).c_str(), nullptr, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Between(setting.least, setting.most)));
    }
}

const Values& Read() {
    JOBS_ASSERT_SERIAL();
    static Values s_values = Defaults();

    for (size_t i = 0; i < s_cvars.size(); i++) {
        s_values.*Settings()[i].place = s_cvars[i]->m_floatValue;
    }

    if (!s_cvars.empty()) {
        for (float Values::*const distance : DISTANCES) {
            s_values.*distance *= s_enlargement;
        }
    }

    return s_values;
}

void SetEnlargement(float times) {
    s_enlargement = times;
}

} // namespace DetailLevels
