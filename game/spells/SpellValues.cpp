#include "game/spells/SpellValues.h"
#include <cmath>
#include "game/data/Tables.h"
#include "game/data/records/SpellDescriptionVariablesRec.h"
#include "game/data/records/SpellIconRec.h"
#include "game/data/records/SpellRec.h"

template <class Row>
static const Row* ValueOrRow(const std::optional<Row>* value, int32_t id) {
    if (value) {
        return *value ? &**value : nullptr;
    }

    return g_table<Row>.Find(id);
}

const SpellCastTimesRec* SpellRec::CastTimeRow() const {
    return ValueOrRow(this->m_given ? &this->m_given->castTime : nullptr, this->m_castingTimeIndex);
}

const SpellDurationRec* SpellRec::DurationRow() const {
    return ValueOrRow(this->m_given ? &this->m_given->duration : nullptr, this->m_durationIndex);
}

const SpellRangeRec* SpellRec::RangeRow() const {
    return ValueOrRow(this->m_given ? &this->m_given->range : nullptr, this->m_rangeIndex);
}

std::span<const SpellEffect> SpellRec::Effects() const {
    return this->m_given ? std::span<const SpellEffect>(this->m_given->effects) : this->m_fileEffects;
}

const SpellEffect& SpellRec::Effect(uint32_t place) const {
    static const SpellEffect s_nothing = {};
    const std::span<const SpellEffect> effects = this->Effects();
    return place < effects.size() ? effects[place] : s_nothing;
}

const SpellRadiusRec* SpellRec::RadiusRow(uint32_t effect) const {
    if (effect >= this->Effects().size()) {
        return nullptr;
    }

    return ValueOrRow(this->m_given ? &this->m_given->radii[effect] : nullptr, this->m_given ? 0 : this->m_fileEffects[effect].radiusIndex);
}

uint32_t SpellRec::CostCount() const {
    return this->m_given ? static_cast<uint32_t>(this->m_given->costs.size()) : 1;
}

SpellCost SpellRec::Cost(uint32_t place) const {
    if (this->m_given) {
        return this->m_given->costs[place];
    }

    return {
        .powerType = this->m_powerType,
        .cost = this->m_manaCost,
        .costPerLevel = this->m_manaCostPerLevel,
        .costPercent = static_cast<float>(this->m_manaCostPct),
        .perSecond = this->m_manaPerSecond,
        .perSecondPerLevel = this->m_manaPerSecondPerLevel,
    };
}

int32_t SpellCost::OfBase(int32_t base) const {
    // Counted in whole numbers: 0.7 is a little less as a float, and 0.7 percent of 1000 would be 6. No percentage of the newer
    // spells has more than four places after the point.
    constexpr int64_t PARTS = 10000;
    constexpr int64_t WHOLE = PARTS * SPELL_PERCENT_BASE;
    const int64_t parts = std::llround(static_cast<double>(this->costPercent) * PARTS);
    return static_cast<int32_t>(base / WHOLE * parts + base % WHOLE * parts / WHOLE);
}

const char* SpellRec::DescriptionVariables() const {
    if (this->m_given && *this->m_given->descriptionVariables) {
        return this->m_given->descriptionVariables;
    }

    const SpellDescriptionVariablesRec* const row = g_table<SpellDescriptionVariablesRec>.Find(this->m_descriptionVariablesID);
    return row ? row->m_variables : nullptr;
}

std::span<const SpellVisualChoice> SpellRec::VisualChoices() const {
    return this->m_given ? std::span<const SpellVisualChoice>(this->m_given->visuals) : std::span<const SpellVisualChoice>();
}

const char* SpellRec::Icon(bool isActive) const {
    const bool showsActive = isActive && this->HasActiveIcon();

    if (this->m_given) {
        const std::string& file = showsActive ? this->m_given->activeIcon : this->m_given->icon;

        if (!file.empty()) {
            return file.c_str();
        }
    }

    const SpellIconRec* icon = g_table<SpellIconRec>.Find(showsActive ? this->m_activeIconID : this->m_spellIconID);
    return icon ? icon->m_textureFilename : nullptr;
}

bool SpellRec::HasActiveIcon() const {
    return this->m_activeIconID || (this->m_given && !this->m_given->activeIcon.empty());
}
