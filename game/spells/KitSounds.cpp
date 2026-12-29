#include "game/spells/KitSounds.h"
#include <optional>
#include "engine/math/C3Vector.h"
#include "engine/math/crandom.h"
#include "game/data/Tables.h"
#include "game/data/db2/SoundDelayRows.h"
#include "game/data/db2/SpellVisualRows.h"
#include "game/data/records/CreatureSoundDataRec.h"
#include "game/entities/objects/Object_C.h"
#include "game/entities/units/Types.h"
#include "game/entities/units/Unit.h"
#include "game/entities/units/UnitLook.h"
#include "game/entities/units/UnitSound.h"
#include "game/sound/SoundInterface2.h"

namespace {

/// The first of the attacks of its own.
constexpr uint32_t FIRST_CUSTOM_ATTACK = 24;

/// No sound waits longer: ten minutes.
constexpr uint32_t LONGEST_DELAY = 600000;

/// The kinds the client has under numbers of its own.
std::optional<UNITSOUNDTYPE> OwnKind(uint32_t kind) {
    switch (kind) {
        case 1:
            return UNITSOUNDTYPE_EXERTION;
        case 2:
            return UNITSOUNDTYPE_EXERTIONCRITICAL;
        case 3:
            return UNITSOUNDTYPE_INJURY;
        case 4:
            return UNITSOUNDTYPE_INJURYCRITICAL;
        case 5:
            return UNITSOUNDTYPE_STUN;
        case 6:
            return UNITSOUNDTYPE_STAND;
        case 7:
            return UNITSOUNDTYPE_WINGFLAP;
        case 8:
            return UNITSOUNDTYPE_ALERT;
        case 9:
            return UNITSOUNDTYPE_INJURYCRUSHINGBLOW;
        case 10:
            return UNITSOUNDTYPE_WINGGLIDE;
        case 11:
            return UNITSOUNDTYPE_JUMPSTART;
        case 12:
            return UNITSOUNDTYPE_JUMPEND;
        case 13:
            return UNITSOUNDTYPE_INJURY_FALL;
        default:
            return std::nullopt;
    }
}

bool IsCustomAttack(uint32_t kind) {
    return kind >= FIRST_CUSTOM_ATTACK && kind < FIRST_CUSTOM_ATTACK + NUM_CREATURE_SOUND_CUSTOM_ATTACKS;
}

} // namespace

uint32_t KitSounds::DrawDelay(uint32_t sound) {
    const SoundKitRow* const kit = g_table<SoundKitRow>.Find(sound);
    const SoundKitAdvancedRow* const more = kit && kit->soundKitAdvancedId ? g_table<SoundKitAdvancedRow>.Find(kit->soundKitAdvancedId) : nullptr;

    if (!more) {
        return 0;
    }

    const uint32_t least = more->delayMin < LONGEST_DELAY ? more->delayMin : LONGEST_DELAY;
    const uint32_t most = more->delayMax < LONGEST_DELAY ? more->delayMax : LONGEST_DELAY;
    return most > least ? least + CRandom::dice_(most - least + 1, g_rndSeed) : least;
}

bool KitSounds::Plays(uint32_t kind) {
    return OwnKind(kind) || IsCustomAttack(kind);
}

bool KitSounds::Play(Unit unit, uint32_t kind) {
    if (!unit || !Plays(kind)) {
        return false;
    }

    if (const std::optional<UNITSOUNDTYPE> own = OwnKind(kind)) {
        // The kit asks for it: the share of the blows that are heard is not for it.
        Units::PlayUnitSound(unit, *own, 1);
        return true;
    }

    const CreatureSoundDataRec* const sounds = Units::GetSoundData(unit);

    if (const int32_t sound = sounds ? sounds->m_customAttack[kind - FIRST_CUSTOM_ATTACK] : 0) {
        const C3Vector position = unit->GetPosition();
        SE2SoundKitProperties properties;
        properties.ResetToDefaults();
        properties.m_group = SI2_SOUND_GROUP_IMPACT;
        SI2::PlaySoundKit(sound, &position, nullptr, &properties, 0, nullptr, 1, 0);
    }

    return true;
}
