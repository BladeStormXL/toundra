#include <algorithm>
#include <optional>
#include <unordered_set>
#include <vector>
#include "engine/platform/TimeManager.h"
#include "engine/ui/script/FrameScript.h"
#include "game/entities/manager/ObjectMgrClient.h"
#include "game/entities/players/Player.h"
#include "game/extensions/Common.h"
#include "game/extensions/Elements.h"
#include "game/ui/abilities/SpellBookFrame.h"
#include "game/ui/framework/ScriptEvents.h"

// The charges of the spells of the player, as an extension states them. Nothing here counts: the server does.

namespace ExtensionTables {
    // What is stated for one spell, with the values that say nothing at 0: two statements that mean the same are equal.
    struct StatedCharges {
        uint32_t spell;
        uint32_t category;
        uint32_t left;
        uint32_t most;
        uint32_t start;
        uint32_t length;

        bool operator==(const StatedCharges&) const = default;
    };

    bool g_charges;
    // By the number of the spell.
    static std::vector<StatedCharges> s_charges;

    static const StatedCharges* ChargesOf(uint32_t spell) {
        const auto found = std::ranges::lower_bound(s_charges, spell, {}, &StatedCharges::spell);
        return found != s_charges.end() && found->spell == spell ? &*found : nullptr;
    }

    std::optional<ChargeWait> ChargeWaitWork(int32_t spell) {
        const StatedCharges* const charges = ChargesOf(static_cast<uint32_t>(spell));

        if (!charges || charges->left) {
            return std::nullopt;
        }

        if (!charges->length) {
            return ChargeWait{ .hasEnd = false };
        }

        const uint32_t now = OsGetAsyncTimeMs();
        const uint32_t end = charges->start + charges->length;

        // The charge that comes back is the server's to give: once its time has come, the spell may be asked for.
        if (static_cast<int32_t>(end - now) <= 0) {
            return std::nullopt;
        }

        // The frames that draw a cooldown count from a start between 1 and now, and take any other for one that is over.
        uint32_t start = charges->start;

        if (static_cast<int32_t>(start - now) > 0) {
            start = now;
        } else if (!start || start > now) {
            start = 1;
        }

        return ChargeWait{ .start = start, .length = end - start };
    }

    // ---- The table

    // The list an extension gives, by the number of the spell; nothing when something in it is wrong.
    static std::optional<std::vector<StatedCharges>> ReadCharges(const ext_spell_charges* categories, uint32_t count) {
        constexpr uint32_t LENGTH_MOST = 0x7FFFFFFF;
        std::vector<StatedCharges> stated;
        std::unordered_set<uint32_t> seenCategories;
        std::unordered_set<uint32_t> seenSpells;

        if (count > EXT_CHARGE_CATEGORIES_MOST || (count && (!categories || categories->struct_size < sizeof(ext_spell_charges)))) {
            return std::nullopt;
        }

        for (uint32_t i = 0; i < count; i++) {
            const ext_spell_charges given = ElementAt(categories, categories->struct_size, i);

            if (given.struct_size != categories->struct_size || !given.category || !seenCategories.insert(given.category).second) {
                return std::nullopt;
            }

            const bool recovers = given.left < given.most && given.length;

            if (!given.most || given.left > given.most || (recovers && given.length > LENGTH_MOST)) {
                return std::nullopt;
            }

            if (given.spell_count > EXT_CHARGE_SPELLS_MOST - stated.size() || (given.spell_count && !given.spells)) {
                return std::nullopt;
            }

            for (const uint32_t spell : std::span(given.spells, given.spell_count)) {
                if (!spell || !seenSpells.insert(spell).second) {
                    return std::nullopt;
                }

                stated.push_back({ spell, given.category, given.left, given.most, recovers ? given.start : 0, recovers ? given.length : 0 });
            }
        }

        std::ranges::sort(stated, {}, &StatedCharges::spell);
        return stated;
    }

    // Those without a charge left, the only ones the scripts hear of as a cooldown.
    static std::vector<StatedCharges> Spent(std::vector<StatedCharges> charges) {
        std::erase_if(charges, [](const StatedCharges& one) { return one.left != 0; });
        return charges;
    }

    static void TellBody(void* user) {
        if (*static_cast<const bool*>(user)) {
            CGSpellBook::UpdateCooldowns();
        }

        FrameScript_SignalEvent(SCRIPT_EVENT_SPELL_UPDATE_CHARGES, nullptr);
    }

    static void Take(std::vector<StatedCharges> charges) {
        if (charges == s_charges) {
            return;
        }

        bool cooldowns = Spent(charges) != Spent(s_charges);
        s_charges = std::move(charges);
        g_charges = !s_charges.empty();

        if (FrameScript_GetContext() && ClntObjMgrGetActivePlayerObj()) {
            GuardScripts(TellBody, &cooldowns);
        }
    }

    int ApiSetCharges(const ext_spell_charges* categories, uint32_t count) {
        if (!OnMainThread()) {
            return 0;
        }

        auto stated = ReadCharges(categories, count);

        if (!stated) {
            return 0;
        }

        Take(std::move(*stated));
        return 1;
    }

    int ApiCharges(uint32_t spell, ext_spell_charges* out) {
        const StatedCharges* const charges = OnMainThread() && out && out->struct_size >= sizeof(ext_spell_charges) ? ChargesOf(spell) : nullptr;

        if (!charges) {
            return 0;
        }

        out->category = charges->category;
        out->left = charges->left;
        out->most = charges->most;
        out->start = charges->start;
        out->length = charges->length;
        out->spells = nullptr;
        out->spell_count = 0;
        return 1;
    }

    void ChargesDrop() {
        s_charges.clear();
        g_charges = false;
    }

    void ChargesForget() {
        Take({});
    }
}
