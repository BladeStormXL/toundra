#include "game/spells/SpellValues.h"
#include "game/data/Tables.h"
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

const SpellRadiusRec* SpellRec::RadiusRow(uint32_t effect) const {
    return ValueOrRow(this->m_given ? &this->m_given->radii[effect] : nullptr, this->m_effectRadiusIndex[effect]);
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
