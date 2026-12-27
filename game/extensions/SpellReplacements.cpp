#include "game/extensions/SpellReplacements.h"
#include <algorithm>
#include <array>
#include <vector>
#include "engine/ui/frames/CSimpleTop.h"
#include "engine/ui/script/FrameScript.h"
#include "game/data/dbc/DBClient.h"
#include "game/entities/manager/ObjectMgrClient.h"
#include "game/entities/players/Player.h"
#include "game/entities/units/UnitAuras.h"
#include "game/extensions/Common.h"
#include "game/spells/Spell_C.h"
#include "game/ui/abilities/SpellBookFrame.h"
#include "game/ui/action-bars/ActionBarFrame.h"

// The spells that auras of the player put in the place of others: the server's rule, applied to the auras it sent. An
// extension switches it on, and gives nothing to it.

namespace ExtensionTables {
    // ---- The rule

    bool SpellReplacement::Replaces(const SpellRec& spell) const {
        if (this->replaced) {
            return spell.m_ID == this->replaced;
        }

        if (!this->family || spell.m_spellClassSet != this->family) {
            return false;
        }

        for (uint32_t i = 0; i < NUM_SPELL_CLASSES_MASK; i++) {
            if (spell.m_spellClassMask[i] & this->mask[i]) {
                return true;
            }
        }

        return false;
    }

    static bool IsPassive(const SpellRec& spell) {
        return spell.m_attributes & SPELL_ATTR0::SPELL_ATTR0_PASSIVE;
    }

    std::optional<SpellReplacement> ReplacementOf(const SpellRec& aura, int32_t effect) {
        const int32_t kind = aura.m_effectAura[effect];
        const int32_t points = aura.m_effectBasePoints[effect];
        const int32_t sides = aura.m_effectDieSides[effect];

        // A number drawn at random names no spell.
        if ((kind != AURA_REPLACE_ACTION_SPELLS && kind != AURA_REPLACE_ACTION_SPELLS_INSTANT) || points < 0 || sides < 0 || sides > 1) {
            return std::nullopt;
        }

        const SpellRec* spell = g_spellDB.GetRecord(static_cast<int32_t>(static_cast<uint32_t>(points) + static_cast<uint32_t>(sides)));

        if (!spell || IsPassive(*spell)) {
            return std::nullopt;
        }

        SpellReplacement replacement = { spell->m_ID, aura.m_effectMiscValue[effect], aura.m_spellClassSet, {} };
        std::copy_n(SpellRec::GetClassMask(&aura, effect), NUM_SPELL_CLASSES_MASK, replacement.mask);
        return replacement;
    }

    int32_t FollowReplacements(std::span<const SpellReplacement> replacements, int32_t spell) {
        const SpellRec* now = g_spellDB.GetRecord(spell);

        if (!now || IsPassive(*now)) {
            return spell;
        }

        std::vector<int32_t> passed;

        while (true) {
            passed.push_back(now->m_ID);
            const auto next = std::ranges::find_if(replacements, [&](const SpellReplacement& replacement) {
                return std::ranges::find(passed, replacement.newSpell) == passed.end() && replacement.Replaces(*now);
            });

            if (next == replacements.end()) {
                return now->m_ID;
            }

            now = g_spellDB.GetRecord(next->newSpell);
        }
    }

    // ---- Those of the player

    uint32_t g_replacements;
    bool g_readReplacements;
    static void (*s_changed)();
    static std::vector<SpellReplacement> s_replacements;

    // The last press while a spell was replaced: the spell it asked for, and the one it cast.
    static int32_t s_asked;
    static int32_t s_cast;

    static void Keep(std::vector<SpellReplacement> replacements) {
        s_replacements = std::move(replacements);
        g_replacements = static_cast<uint32_t>(s_replacements.size());

        if (!g_replacements) {
            s_asked = 0;
            s_cast = 0;
        }
    }

    static std::vector<SpellReplacement> OfAuras() {
        std::vector<SpellReplacement> found;
        const Player player = ClntObjMgrGetActivePlayerObj();

        if (!g_readReplacements || !player) {
            return found;
        }

        for (const int32_t kind : { AURA_REPLACE_ACTION_SPELLS, AURA_REPLACE_ACTION_SPELLS_INSTANT }) {
            if (!Units::HasAuraEffect(player, static_cast<SPELL_AURA>(kind))) {
                continue;
            }

            for (uint32_t i = 0; i < Units::GetAuraCount(player); i++) {
                const AuraData& aura = Units::AuraAt(player, i);
                const SpellRec* spell = g_spellDB.GetRecord(aura.m_spellId);

                for (int32_t effect = 0; spell && effect < NUM_SPELL_EFFECTS; effect++) {
                    if (!(aura.m_flags & (1 << effect)) || spell->m_effectAura[effect] != kind) {
                        continue;
                    }

                    if (const auto replacement = ReplacementOf(*spell, effect)) {
                        found.push_back(*replacement);
                    }
                }
            }
        }

        return found;
    }

    int32_t ReplacementWork(int32_t spell) {
        // The server replaces only what the player can cast.
        return spell > 0 && HasSpell(static_cast<uint32_t>(spell)) ? FollowReplacements(s_replacements, spell) : spell;
    }

    int32_t PressedSpellWork(int32_t spell) {
        s_asked = spell;
        s_cast = ReplacementWork(spell);
        return s_cast;
    }

    // The spell the press asked for whose target the player is choosing; 0 without one, or for one of an item or a pet.
    static int32_t AskedWithTarget() {
        const PendingSpellCast* cast = Spell_C_GetTargetingSpellCast();
        const WOWGUID player = ClntObjMgrGetActivePlayer();

        if (!cast || cast->m_data.m_castItem != player || cast->m_petGuid != player) {
            return 0;
        }

        const int32_t spell = static_cast<int32_t>(cast->m_data.m_spellId);
        return spell == s_cast ? s_asked : spell;
    }

    static std::array<int32_t, CGActionBar::NUM_ACTION_SLOTS> ShownSpells() {
        std::array<int32_t, CGActionBar::NUM_ACTION_SLOTS> spells;

        for (uint32_t slot = 0; slot < spells.size(); slot++) {
            int32_t petSpell;
            spells[slot] = CGActionBar::GetSpell(slot, petSpell);
        }

        return spells;
    }

    static void Tell() {
        if (s_changed && OnMainThread()) {
            RunFunction("spells", "set_replacements_changed", [](void*) { s_changed(); }, nullptr);
        }
    }

    // The auras are read again. True when they do not say the same: the client is then told, scripts included.
    static bool ReadAgain() {
        std::vector<SpellReplacement> now = OfAuras();

        if (now == s_replacements) {
            return false;
        }

        if (!FrameScript_GetContext() || !ClntObjMgrGetActivePlayerObj()) {
            Keep(std::move(now));
            return true;
        }

        const auto before = ShownSpells();
        const int32_t asked = AskedWithTarget();
        const int32_t aimed = asked ? Spell_C_GetTargetingSpell() : 0;
        const bool wasRight = asked && Replacement(asked) == aimed;
        Keep(std::move(now));
        const auto after = ShownSpells();
        const Taint found = TaintSetAside();

        if (wasRight && Replacement(asked) != aimed) {
            Spell_C_StopTargeting();
        }

        for (uint32_t slot = 0; slot < after.size(); slot++) {
            if (after[slot] != before[slot]) {
                CGActionBar::SpellReplaced(slot);
            }
        }

        TaintSet(found);
        AsideKeep();
        return true;
    }

    void ReplacementsReadWork() {
        if (ReadAgain()) {
            Tell();
        }
    }

    void ReplacementKnownWork(int32_t spell) {
        // Only what is asked for must be known, so that no other spell is concerned.
        if (!FrameScript_GetContext() || FollowReplacements(s_replacements, spell) == spell) {
            return;
        }

        const Taint found = TaintSetAside();

        if (AskedWithTarget() == spell && Replacement(spell) != Spell_C_GetTargetingSpell()) {
            Spell_C_StopTargeting();
        }

        for (uint32_t slot = 0; slot < CGActionBar::NUM_ACTION_SLOTS; slot++) {
            int32_t petSpell;

            if (CGActionBar::GetSlotSpell(slot, petSpell) == spell && !petSpell) {
                CGActionBar::SpellReplaced(slot);
            }
        }

        TaintSet(found);
        AsideKeep();
        Tell();
    }

    void ReplacementsDrop() {
        Keep({});
    }

    // ---- The table

    int ApiSetReplacements(int on) {
        if (!OnMainThread()) {
            return 0;
        }

        if (g_readReplacements == (on != 0)) {
            return 1;
        }

        // On and off between two presses would choose the spell of a button, which nothing may do in a fight.
        const CSimpleTop* top = CSimpleTop::s_instance;

        if (top && !top->m_allowProtectedActions && ClntObjMgrGetActivePlayerObj()) {
            return 0;
        }

        g_readReplacements = on != 0;
        ReadAgain();
        return 1;
    }

    uint32_t ApiReplacement(uint32_t spell) {
        return OnMainThread() ? static_cast<uint32_t>(Replacement(static_cast<int32_t>(spell))) : 0;
    }

    int ApiSetReplacementsChanged(void (*fn)(void)) {
        if (!OnMainThread()) {
            return 0;
        }

        s_changed = fn;
        return 1;
    }

    void ReplacementsForget() {
        s_changed = nullptr;
        g_readReplacements = false;
        ReadAgain();
    }
}
