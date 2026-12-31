#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include "game/entities/objects/WGUID.h"
#include "game/extensions/ext_tables.h"

class CDataStore;
class CGBag_C;
class CGCharacterModelBase;
class CGTooltip;
class CM2Model;
class TotemCategoryRec;
class Unit;
struct lua_State;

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

    // ---- "hooks"

    /** Writes the hook of an extension this address of code is in, for the report of a crash; false when it is in none. */
    bool HookAt(const void* address, char* out, size_t size);
    /** Writes the hook `which` of all those that are on, from 0, for the same report; false after the last. */
    bool HookOn(size_t which, char* out, size_t size);

    // ---- "rows"

    /** The client has just read its tables, and nothing has asked for a spell: the extension gives its own. Once. */
    void GiveSpells();
    /**
     * Whether the extension was asked for a spell and is not ready to say if it exists: it is asked again, and ArrivedSpells::Show
     * is called once the spell is there. Main thread.
     */
    bool IsSpellAwaited(int32_t spell);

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

    /** The files of the game interface are loaded, none of the addons: an extension may load files from here on. */
    void GameOpened();
    /** First thing when the game interface goes, for a reload, a logout or the end of the client. */
    void GameClosing();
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

    extern void (*g_modelReady)(uint64_t widget);
    void ModelPutWork(CGCharacterModelBase* frame);
    /** A model frame has just got another model, read or not: the extension is told once it can be drawn. */
    inline void ModelPut(CGCharacterModelBase* frame) {
        if (g_modelReady) {
            ModelPutWork(frame);
        }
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

    /** The flags EXT_ATTACK_ an extension asked for; 0, as the client is by itself. */
    extern uint32_t g_attackPolicy;

    /**
     * Whether a condition of a visual (ext_spell_visual) holds, as the extension says: `kind` is one of EXT_CONDITION_. False without
     * an answer.
     */
    bool VisualConditionHolds(uint32_t kind, uint32_t condition, WOWGUID caster);

    /** The character leaves: none of its auras counts. */
    void ReplacementsDrop();

    /**
     * What a spell without a charge left waits for: the end of a recovery, or, without `hasEnd`, the next word of the extension.
     * A recovery that starts later than now, or before the clock did, is given from now, or from 1, to its own end.
     */
    struct ChargeWait {
        uint32_t start = 0;
        uint32_t length = 0;
        bool hasEnd = true;
    };

    extern bool g_charges;
    std::optional<ChargeWait> ChargeWaitWork(int32_t spell);
    /** Nothing while the charges of this spell of the player do not stop it, or when it has none. */
    inline std::optional<ChargeWait> ChargeWaitOf(int32_t spell) {
        return g_charges ? ChargeWaitWork(spell) : std::nullopt;
    }

    /** The character leaves, and its charges with it. */
    void ChargesDrop();

    // ---- "items"

    extern int (*g_itemAnswer)(uint32_t id, uint32_t what, uint32_t flags, const uint8_t* tail, uint32_t size);
    bool ItemAnsweredWork(int32_t itemId, uint32_t flags, CDataStore* tail);
    /**
     * An answer of the server is in the record of this item, and nobody who waits for it was told. `tail`: what is left of the
     * message, null when others follow. True when the item is not to be kept on disk.
     */
    inline bool ItemAnswered(int32_t itemId, uint32_t flags, CDataStore* tail) {
        return g_itemAnswer && ItemAnsweredWork(itemId, flags, tail);
    }

    void ItemRefusedWork(int32_t itemId);
    /** The server refused this item, and nobody who waits for it was told. */
    inline void ItemRefused(int32_t itemId) {
        if (g_itemAnswer) {
            ItemRefusedWork(itemId);
        }
    }

    extern int (*g_itemNameLine)(uint32_t id, char* text, uint32_t size, uint32_t* argb);
    void ItemNameLineWork(CGTooltip* tooltip, int32_t itemId);
    /** The tooltip of this item has its name, and nothing after yet. */
    inline void ItemNameLine(CGTooltip* tooltip, int32_t itemId) {
        if (g_itemNameLine) {
            ItemNameLineWork(tooltip, itemId);
        }
    }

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

    /** A request of the character screens the extension is told of: EXT_ANSWER_CREATION to EXT_ANSWER_FACTION, 0 for none. */
    struct CharacterRequest {
        uint32_t what = 0;
        uint64_t guid = 0;
    };

    extern bool g_characterAnswer;
    bool CharacterRequestAllowedWork();
    /** Whether a request of the character screens may be made: false, with a line in the log, inside the function of set_answer. */
    inline bool CharacterRequestAllowed() {
        return !g_characterAnswer || CharacterRequestAllowedWork();
    }

    void CharacterRequestStartedWork(uint32_t what, uint64_t guid);
    /** This request runs from here on. */
    inline void CharacterRequestStarted(uint32_t what, uint64_t guid) {
        if (g_characterAnswer) {
            CharacterRequestStartedWork(what, guid);
        }
    }

    extern bool g_isEndAsked;
    void EndAskedConnectionWork();
    /** Once a frame: the end of the connection an extension asked for in the middle of the work of the client. */
    inline void EndAskedConnection() {
        if (g_isEndAsked) {
            EndAskedConnectionWork();
        }
    }

    void CharacterRequestEndedWork(bool all);
    /** The request that runs, if any, is over and its answer will not be shown. `all`: the client takes the answers of those before it no more either. */
    inline void CharacterRequestEnded(bool all = false) {
        if (g_characterAnswer) {
            CharacterRequestEndedWork(all);
        }
    }

    /** Before a request takes the place of the one that runs, which then ends without an answer. False when it is not to be made. */
    inline bool CharacterRequestStarts() {
        if (!CharacterRequestAllowed()) {
            return false;
        }

        CharacterRequestEnded();
        return true;
    }

    void CharacterAnsweredWork(uint32_t what, int32_t code);
    /** The server has answered a creation or a deletion; the login screens show it at their next update. */
    inline void CharacterAnswered(uint32_t what, int32_t code) {
        if (g_characterAnswer) {
            CharacterAnsweredWork(what, code);
        }
    }

    /** The creation or the deletion that runs, its end being shown now. None when that is no answer of the server to it: its end is told here. */
    CharacterRequest TakeCharacterRequest(uint32_t what);
    /** The oldest customization, or change of race or faction, the server has not answered: its answer has come. `guid`: 0 when the answer has none. */
    CharacterRequest TakeCustomizationRequest(bool change, uint64_t guid);
    /** The server refused; `token` may be null. Whether the extension shows it. */
    bool CharacterRefused(const CharacterRequest& request, int32_t code, const char* token);
    /** The server accepted, and the client has done nothing of it yet. */
    void CharacterDone(const CharacterRequest& request, int32_t code);

    // Which bytes of the look of a new character are replaced, a bit each.
    extern uint32_t g_creationLook;
    void CreationLookWork(std::span<uint8_t, 5> look);
    /** The look of a new character as it is about to be sent: skin, face, hair style, hair colour, facial hair. */
    inline void CreationLook(std::span<uint8_t, 5> look) {
        if (g_creationLook) {
            CreationLookWork(look);
        }
    }

    // ---- "amounts"

    extern int (*g_enchantmentText)(uint32_t enchantment, const char* name, int32_t value, char* out, uint32_t size);
    bool EnchantmentTextWork(uint32_t enchantment, const char* name, int32_t value, std::span<char> out);
    /** The name of an enchantment as an extension writes it. `value`: the number that stands for its "$i". False: as the client does. */
    inline bool EnchantmentText(uint32_t enchantment, const char* name, int32_t value, std::span<char> out) {
        return g_enchantmentText && EnchantmentTextWork(enchantment, name, value, out);
    }

    /** The aura whose tooltip is written. */
    struct AuraPlace {
        uint64_t unit = 0;
        uint32_t slot = EXT_NO_SLOT;
    };

    /** The texts of spells written while it lives are the one of this aura. */
    class WritesAura {
        AuraPlace m_outer;

        public:
        explicit WritesAura(const AuraPlace& aura);
        ~WritesAura();
        WritesAura(const WritesAura&) = delete;
        WritesAura& operator=(const WritesAura&) = delete;
    };

    extern int (*g_effectPoints)(ext_effect_points* points);
    /** Asks the extension about points: struct_size, unit and slot are filled here. Its answer, 0 when it is of no use, `points` then as given. */
    int EffectPoints(ext_effect_points& points);

    // ---- "addons"

    /** An extension answers for addons that are not in the list of the client. For a name the list holds it is never asked. */
    extern bool g_addonSource;
    bool OwnsAddonWork(const char* name);
    /** The list of the client is made: whether it leaves this folder to the extension. */
    inline bool OwnsAddon(const char* name) {
        return g_addonSource && OwnsAddonWork(name);
    }

    uint32_t AddonStateWork(const char* name);
    /** EXT_ADDON_UNKNOWN to EXT_ADDON_LOADED. */
    inline uint32_t AddonState(const char* name) {
        return g_addonSource ? AddonStateWork(name) : EXT_ADDON_UNKNOWN;
    }

    /** Whether an addon can be loaded, with the reasons EXT_ADDON_ of the list of the client; as it is, the one of a name nobody knows. */
    struct AddonAnswer {
        bool isLoadable = false;
        uint32_t reason = EXT_ADDON_MISSING;
        uint32_t dependencyReason = EXT_ADDON_LOADABLE;
    };

    AddonAnswer AddonLoadableWork(const char* name, bool demandLoad);
    inline AddonAnswer AddonLoadable(const char* name, bool demandLoad) {
        return g_addonSource ? AddonLoadableWork(name, demandLoad) : AddonAnswer();
    }

    bool LoadAddonWork(const char* name);
    /** Has the extension load this addon, whoever asks. */
    inline bool LoadAddon(const char* name) {
        return g_addonSource && LoadAddonWork(name);
    }

    void PushAddonMetadataWork(lua_State* L, const char* name, const char* key);
    /** Pushes the text, or nil when there is none. False, with nothing pushed, when no extension answers. */
    inline bool PushAddonMetadata(lua_State* L, const char* name, const char* key) {
        if (!g_addonSource) {
            return false;
        }

        PushAddonMetadataWork(L, name, key);
        return true;
    }

    // ---- "sound"

    extern bool g_heldSounds;
    void HeldSoundsWork();
    /** Once a frame: the loops follow the settings of the player, and the sounds that ended are told. */
    inline void HeldSounds() {
        if (g_heldSounds) {
            HeldSoundsWork();
        }
    }

    /** An extension holds a music, heard or not: the zone has none. */
    extern bool g_heldMusic;
    void ScriptMusicWork();
    /** The music of a script begins, and takes the place of the one an extension holds. */
    inline void ScriptMusic() {
        if (g_heldMusic) {
            ScriptMusicWork();
        }
    }

    // ---- "stages"

    extern bool g_stagesHaveModels;
    void StagesWork();
    /** Between two frames: tells of the models of the stages that can be drawn now, or whose animation ended. */
    inline void Stages() {
        if (g_stagesHaveModels) {
            StagesWork();
        }
    }

    // ---- "speaker"

    /** An extension has a unit play something, now or since a while. */
    extern bool g_speaks;
    bool SpeaksWork(const Unit& unit);
    /** What the unit plays was asked for by an extension: it is shown to this player alone, and nothing of it is for the server. */
    inline bool Speaks(const Unit& unit) {
        return g_speaks && SpeaksWork(unit);
    }

    bool IsSpeakerCallWork(const Unit& unit);
    /** The same for what the unit is made to show at this very moment only. */
    inline bool IsSpeakerCall(const Unit& unit) {
        return g_speaks && IsSpeakerCallWork(unit);
    }

    /** Units::OnBaseAnimEnd for a unit that Speaks: what the client then goes on with by itself is still of what the extension asked for. */
    void SpeakerBaseEnd(const Unit& unit, CM2Model* model, uint32_t bone, uint32_t sequence);

    void SpeakerGiveBackWork();
    /** The interface goes: who still plays an animation an extension asked for does again what it would do. */
    inline void SpeakerGiveBack() {
        if (g_speaks) {
            SpeakerGiveBackWork();
        }
    }
}
