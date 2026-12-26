#include <algorithm>
#include <cmath>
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

} // namespace

void Register() {
    s_cvars.clear();

    for (const Setting& setting : Settings()) {
        s_cvars.push_back(CVar::Register(setting.name, setting.help, CVAR_FLAGS::CVAR_ARCHIVE, GraphicsQuality::Text(Defaults().*setting.place).c_str(), nullptr, CATEGORY_GRAPHICS, false, nullptr, false));
    }
}

const Values& Read() {
    JOBS_ASSERT_SERIAL();
    static Values s_values = Defaults();

    for (size_t i = 0; i < s_cvars.size(); i++) {
        if (const float value = s_cvars[i]->m_floatValue; std::isfinite(value)) {
            s_values.*Settings()[i].place = std::max(value, 0.0f);
        }
    }

    return s_values;
}

} // namespace DetailLevels
