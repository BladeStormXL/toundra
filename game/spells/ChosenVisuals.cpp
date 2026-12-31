#include "game/spells/ChosenVisuals.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <unordered_map>
#include <vector>
#include "engine/math/crandom.h"
#include "game/data/records/SpellRec.h"
#include "game/extensions/Tables.h"
#include "game/spells/NewerVisuals.h"

// See ChosenVisuals.h.

namespace {

/// What a choice is of. The caster is empty for a cast, whose caster is the holder, and never for an aura. That of an area may be nobody.
struct Key {
    uint64_t holder = 0;
    uint64_t caster = 0;
    int32_t spellId = 0;

    bool operator==(const Key&) const = default;
};

struct KeyHash {
    size_t operator()(const Key& key) const {
        const std::hash<uint64_t> hash;
        return hash(key.holder ^ (key.caster << 1) ^ (static_cast<uint64_t>(key.spellId) << 32));
    }
};

struct Choice {
    const SpellVisualRow* visual = nullptr;
    bool goes = false; ///< of a cast that started and did not go yet
};

std::unordered_map<Key, Choice, KeyHash> s_choices;

bool Holds(const SpellVisualChoice& choice, WOWGUID caster) {
    for (uint32_t i = 0; i < SpellVisualChoice::CONDITIONS; i++) {
        if (choice.conditions[i] && !ExtensionTables::VisualConditionHolds(EXT_CONDITION_CASTER_PLAYER + i, choice.conditions[i], caster)) {
            return false;
        }
    }

    return true;
}

/// One of those left, by their weights; any of them when all weigh nothing.
const SpellVisualRow* Draw(std::span<const SpellVisualChoice* const> left) {
    double whole = 0.0; // The weights have no limit but that of a float.

    for (const SpellVisualChoice* choice : left) {
        whole += choice->weight;
    }

    if (!(whole > 0.0)) {
        return NewerVisuals::Find(left[left.size() == 1 ? 0 : CRandom::dice_(static_cast<uint32_t>(left.size()), g_rndSeed)]->visual);
    }

    double drawn = CRandom::ufloat_(g_rndSeed) * whole;
    const SpellVisualChoice* taken = nullptr;

    for (const SpellVisualChoice* choice : left) {
        if (choice->weight > 0.0f) {
            taken = choice;
            drawn -= choice->weight;

            if (drawn < 0.0) {
                break;
            }
        }
    }

    return NewerVisuals::Find(taken->visual);
}

const SpellVisualRow* Choose(const SpellRec& spell, WOWGUID caster) {
    std::vector<const SpellVisualChoice*> left;

    for (const SpellVisualChoice& choice : spell.VisualChoices()) {
        if (!left.empty() && left.front()->priority != choice.priority) {
            break;
        }

        if (NewerVisuals::Find(choice.visual) && Holds(choice, caster)) {
            left.push_back(&choice);
        }
    }

    return left.empty() ? NewerVisuals::Of(&spell) : Draw(left);
}

/// Whether there is nothing to choose: one visual, or the one of a player who wants less blood.
bool IsPlain(const SpellRec& spell) {
    return spell.VisualChoices().empty() || NewerVisuals::ShowsLessBlood(spell);
}

} // namespace

const SpellVisualRow* ChosenVisuals::StartCast(WOWGUID caster, const SpellRec& spell) {
    if (IsPlain(spell)) {
        return NewerVisuals::Of(&spell);
    }

    const Choice choice = { Choose(spell, caster), true };
    s_choices.insert_or_assign(Key{ caster.m_guid, 0, spell.m_ID }, choice);
    return choice.visual;
}

const SpellVisualRow* ChosenVisuals::Go(WOWGUID caster, const SpellRec& spell) {
    const auto found = s_choices.find(Key{ caster.m_guid, 0, spell.m_ID });
    const SpellVisualRow* const visual = found != s_choices.end() && found->second.goes && !IsPlain(spell) ? found->second.visual : StartCast(caster, spell);
    Failed(caster, spell);
    return visual;
}

void ChosenVisuals::Failed(WOWGUID caster, const SpellRec& spell) {
    if (const auto found = s_choices.find(Key{ caster.m_guid, 0, spell.m_ID }); found != s_choices.end()) {
        found->second.goes = false;
    }
}

const SpellVisualRow* ChosenVisuals::OfCast(WOWGUID caster, const SpellRec& spell) {
    if (IsPlain(spell)) {
        return NewerVisuals::Of(&spell);
    }

    if (const auto found = s_choices.find(Key{ caster.m_guid, 0, spell.m_ID }); found != s_choices.end()) {
        return found->second.visual;
    }

    const Choice choice = { Choose(spell, caster) };
    s_choices.emplace(Key{ caster.m_guid, 0, spell.m_ID }, choice);
    return choice.visual;
}

const SpellVisualRow* ChosenVisuals::OfAura(WOWGUID bearer, const SpellRec& spell, WOWGUID caster) {
    if (IsPlain(spell)) {
        return NewerVisuals::Of(&spell);
    }

    const Key key = { bearer.m_guid, caster.m_guid, spell.m_ID };

    if (const auto found = s_choices.find(key); found != s_choices.end()) {
        return found->second.visual;
    }

    const auto cast = s_choices.find(Key{ caster.m_guid, 0, spell.m_ID });
    const Choice choice = { cast != s_choices.end() ? cast->second.visual : Choose(spell, caster) };
    s_choices.emplace(key, choice);
    return choice.visual;
}

void ChosenVisuals::EndAura(WOWGUID bearer, const SpellRec& spell, WOWGUID caster) {
    s_choices.erase(Key{ bearer.m_guid, caster.m_guid, spell.m_ID });
}

void ChosenVisuals::Gone(WOWGUID object) {
    std::erase_if(s_choices, [object](const auto& choice) { return choice.first.holder == object.m_guid; });
}
