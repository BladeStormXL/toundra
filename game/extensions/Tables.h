#pragma once

#include <cstdint>
#include "game/extensions/ext_tables.h"

class CGBag_C;
class CGTooltip;
class TotemCategoryRec;

/**
 * The tables of ext_tables.h, and the few places of the client that tell them something. Each place is one test of a
 * global that stays zero as long as the extension host DLL asked for nothing.
 */
namespace ExtensionTables {
    /** Gives the tables to the extension host; before the DLL is loaded, on the main thread. */
    void Publish();

    /**
     * The start of a frame, told to the entities and to the extension host. The taint of a script that runs, when a
     * frame starts inside one, is set aside for the call and put back after.
     */
    void BeginFrame();

    // ---- "interface"

    extern bool g_eventNames;
    void EventNamesWork(uint32_t where, const char**& names, uint32_t& count);
    /** Before the event table of the glue or of the game interface is created: the DLL may add names at its end. */
    inline void EventNames(uint32_t where, const char**& names, uint32_t& count) {
        if (g_eventNames) {
            EventNamesWork(where, names, count);
        }
    }

    extern bool g_loadWork;
    void InterfaceLoadWork(uint32_t where, bool after, const char* toc, const char* addon);
    /** Around the files of one table of contents: before the first (`after` false) and after the last. */
    inline void InterfaceLoad(uint32_t where, bool after, const char* toc, const char* addon) {
        if (g_loadWork) {
            InterfaceLoadWork(where, after, toc, addon);
        }
    }

    /** The login screens have a context, and are about to load their files: an extension may load files from here on. */
    void LoginOpened();
    /** First thing when the login screens end, their frames and scripts still there; nothing when they are not open. */
    void LoginClosing();

    extern bool g_loginTooltip;
    extern bool g_loginTooltipOpen;
    void LoginTooltipOpenWork();
    void LoginTooltipCloseWork();
    /** With the script methods of the login screens: the type GameTooltip too, when it was asked for. */
    inline void LoginTooltipOpen() {
        if (g_loginTooltip) {
            LoginTooltipOpenWork();
        }
    }
    /** With the end of these methods. */
    inline void LoginTooltipClose() {
        if (g_loginTooltipOpen) {
            LoginTooltipCloseWork();
        }
    }

    // ---- "widgets"

    extern void (*g_tooltipSized)(uint64_t tooltip);
    bool TooltipSizedWork(CGTooltip* tooltip);
    /** A tooltip has just computed its size, and has not laid itself out. False when it is destroyed. */
    inline bool TooltipSized(CGTooltip* tooltip) {
        return !g_tooltipSized || TooltipSizedWork(tooltip);
    }

    // ---- "spells"

    extern uint32_t g_heldTools;
    bool HoldsToolWork(const CGBag_C* bag, const TotemCategoryRec& category, int32_t& mask);
    /**
     * Takes what an extension said is held out of `mask`, what a spell still needs of a category of tools, as an item of
     * the bag would. For the bags of the player of this client alone. True when nothing is left to find.
     */
    inline bool HoldsTool(const CGBag_C* bag, const TotemCategoryRec& category, int32_t& mask) {
        return g_heldTools && HoldsToolWork(bag, category, mask);
    }

    extern bool g_readReplacements;
    void ReplacementsReadWork();
    /** The auras of the player may not be those of before: the spells they put in the place of others are read again. */
    inline void ReplacementsRead() {
        if (g_readReplacements) {
            ReplacementsReadWork();
        }
    }

    extern uint32_t g_replacements;
    int32_t ReplacementWork(int32_t spell);
    /** The spell an aura of the player puts in the place of `spell`, or `spell`. Never asked for the answer itself. */
    inline int32_t Replacement(int32_t spell) {
        return g_replacements ? ReplacementWork(spell) : spell;
    }

    extern int32_t g_pressAsked;
    extern int32_t g_pressCast;
    /** One press of the player, for as long as the client answers it: the spell asked for, and the one cast for it. */
    class SpellPress {
        public:
        explicit SpellPress(int32_t asked) : m_cast(Replacement(asked)), m_outerAsked(g_pressAsked), m_outerCast(g_pressCast) {
            g_pressAsked = asked;
            g_pressCast = this->m_cast;
        }

        ~SpellPress() {
            g_pressAsked = this->m_outerAsked;
            g_pressCast = this->m_outerCast;
        }

        SpellPress(const SpellPress&) = delete;
        SpellPress& operator=(const SpellPress&) = delete;

        const int32_t m_cast;

        private:
        // A script that a press calls can press in its turn.
        const int32_t m_outerAsked;
        const int32_t m_outerCast;
    };

    /** The spell asked for by the press that casts `spell` now, or `spell` when no press does. */
    inline int32_t AskedSpell(int32_t spell) {
        return g_pressCast == spell ? g_pressAsked : spell;
    }

    void ReplacementKnownWork(int32_t spell);
    /** The player knows this spell from now on, or no more. */
    inline void ReplacementKnown(int32_t spell) {
        if (g_replacements) {
            ReplacementKnownWork(spell);
        }
    }

    /** The character leaves: none of its auras counts. */
    void ReplacementsDrop();

    // ---- "net"

    extern void (*g_characterCreate)();
    /** The client is about to build its request for a new character. */
    inline void CharacterCreate() {
        if (g_characterCreate) {
            g_characterCreate();
        }
    }

    // ---- "characters"

    extern bool g_characterList;
    void CharacterListWork(uint32_t state, int32_t code);
    /** A moment of the list of characters, EXT_CHARACTERS_; `code` with EXT_CHARACTERS_FAILED only. The function may ask for the list again: nothing read of it before holds after. */
    inline void CharacterList(uint32_t state, int32_t code = 0) {
        if (g_characterList) {
            CharacterListWork(state, code);
        }
    }
}
