#include "game/extensions/Common.h"
#include <algorithm>
#include <array>
#include <string>
#include <vector>
#include "game/ecs/Ecs.h"
#include "game/network/client-services/ClientServices.h"
#include "game/network/connection/RealmConnection.h"
#include "game/ui/character-select/CharacterOrder.h"
#include "game/ui/character-select/CharacterSelection.h"
#include "game/ui/login/CGlueMgr.h"

// The table "characters": the list of the selection screen told as it changes, its order and its limit.

namespace ExtensionTables {
    static_assert(EXT_CHARACTERS_MOST == CharacterOrder::MOST && EXT_CHARACTERS_MOST == CCharacterSelection::MAX_CHARACTERS_PER_REALM);

    bool g_characterList;

    static void (*s_list)(const ext_character_list* list);
    static bool s_emptyTold; // the last list told was none at all
    static int s_depth;      // the calls of the DLL that run, each inside the one before

    // A function that asks for the list again each time it is told of a failure would go on without end.
    static const int DEEPEST = 8;

    using Name = std::array<char, CHARACTER_INFO::NAME_BYTE_CAPACITY>;

    static ext_character ForTheDll(const CHARACTER_INFO& info, const Name& name) {
        ext_character character = {};
        character.struct_size = sizeof(character);
        character.map = info.mapID;
        character.guid = info.guid.m_guid;
        character.name = name.data();
        character.zone = info.zoneID;
        character.guild = info.guildID;
        character.flags = info.flags;
        character.customize = info.customizeFlags;
        character.race = info.raceID;
        character.class_id = info.classID;
        character.sex = info.sexID;
        character.level = info.experienceLevel;
        character.first_login = info.firstLogin;
        character.look[0] = info.skinColorID;
        character.look[1] = info.faceID;
        character.look[2] = info.hairStyleID;
        character.look[3] = info.hairColorID;
        character.look[4] = info.facialHairStyleID;
        return character;
    }

    static void ListCall(void* user) {
        s_list(static_cast<const ext_character_list*>(user));
    }

    // A script error would jump over the change that is being told: it ends here.
    static void ListAside(void* user) {
        std::string text;

        if (!CatchEverywhere(ListCall, user, text)) {
            Ecs::ExtensionHostLog(EXT_LOG_ERROR, ("characters: a script error left the function of set_list: " + text).c_str());
        }
    }

    void CharacterListWork(uint32_t state, int32_t code) {
        if (!s_list || !OnMainThread()) {
            return;
        }

        const bool hasList = state == EXT_CHARACTERS_ARRIVED || state == EXT_CHARACTERS_CHANGED || state == EXT_CHARACTERS_SHOWN;

        // The client empties a list that is empty already when it connects and when the player cancels. What was told before
        // a request does not count for the end of that request.
        if (state == EXT_CHARACTERS_EMPTIED) {
            if (s_emptyTold) {
                return;
            }

            s_emptyTold = true;
        } else if (hasList || state == EXT_CHARACTERS_ASKED) {
            s_emptyTold = false;
        }

        if (s_depth >= DEEPEST) {
            Ecs::ExtensionHostLog(EXT_LOG_ERROR, "characters: the function of set_list asks for the list again and again from inside itself: it is not called this time");
            return;
        }

        // Copies: the function may ask for the list again, which empties the one of the client.
        std::vector<Name> names;
        std::vector<ext_character> characters;

        if (hasList) {
            const uint32_t count = CCharacterSelection::s_characterList.Count();
            names.resize(count);

            for (uint32_t i = 0; i < count; i++) {
                const CHARACTER_INFO& info = CCharacterSelection::s_characterList[i].m_characterInfo;
                std::copy(std::begin(info.name), std::end(info.name), names[i].begin());
                characters.push_back(ForTheDll(info, names[i]));
            }
        }

        ext_character_list list = {};
        list.struct_size = sizeof(list);
        list.state = state;
        list.characters = characters.empty() ? nullptr : characters.data();
        list.count = static_cast<uint32_t>(characters.size());
        list.character_size = sizeof(ext_character);
        list.code = code;
        list.account = CGlueMgr::m_accountName;

        if (g_clientConnection) {
            list.region = g_clientConnection->m_regionId;
            list.battlegroup = g_clientConnection->m_battlegroupId;
            list.realm = g_clientConnection->m_realmId;
        }

        s_depth++;
        RunAside(ListAside, &list);
        s_depth--;
    }

    static int ApiSetList(void (*fn)(const ext_character_list* list)) {
        if (!OnMainThread()) {
            return 0;
        }

        s_list = fn;
        s_emptyTold = false;
        g_characterList = fn != nullptr;
        return 1;
    }

    static int ApiSetOrder(const uint64_t* guids, uint32_t count) {
        if (!OnMainThread() || (!guids && count) || count > EXT_CHARACTERS_MOST) {
            return 0;
        }

        CharacterOrder::Set({ guids, count });
        return 1;
    }

    static int ApiSetLimit(uint32_t most) {
        if (!OnMainThread() || most < RealmConnection::CHARACTER_ENUM_COUNT_LIMIT || most > EXT_CHARACTERS_MOST) {
            return 0;
        }

        RealmConnection::s_characterLimit = most;
        return 1;
    }

    void CharactersForget() {
        StopServing();
        s_list = nullptr;
        g_characterList = false;
        CharacterOrder::Forget();
        RealmConnection::s_characterLimit = RealmConnection::CHARACTER_ENUM_COUNT_LIMIT;
    }

    const ext_characters_api g_characters = {
        sizeof(ext_characters_api),
        EXT_CHARACTERS_VERSION,
        ApiSetList,
        ApiSetOrder,
        ApiSetLimit,
    };
}
