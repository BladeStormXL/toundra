#include "game/extensions/Common.h"
#include <algorithm>
#include <array>
#include <bit>
#include <span>
#include <string>
#include <utility>
#include <vector>
#include "engine/ui/script/FrameScript.h"
#include "game/data/names/ValidateName.h"
#include "game/ecs/Ecs.h"
#include "game/network/client-services/ClientServices.h"
#include "game/network/connection/RealmConnection.h"
#include "game/ui/character-select/CharacterOrder.h"
#include "game/ui/character-select/CharacterSelection.h"
#include "game/ui/login/CGlueMgr.h"

// The table "characters": the list of the selection screen told as it changes, its order and its limit, the answers of the
// server to the requests of the character screens, the look and the name of a new character.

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

    // ---- The answers

    bool g_characterAnswer;

    static int (*s_answer)(const ext_character_answer* answer);
    static bool s_answerRuns; // inside that function

    struct SentRequest : CharacterRequest {
        uint32_t serial = 0;
    };

    static uint32_t s_serial;
    // The request that runs: one whose end was not told. One at a time, as there is one waiting box.
    static SentRequest s_running;
    static bool s_answered; // the server has answered it, and that is not shown yet
    static int32_t s_answerCode;
    // The customizations and changes of race or faction the server has not answered, in the order they were sent: it answers
    // one after the other, a refusal without a GUID. A cancelled one stays, since the client applies its answer all the same.
    static std::vector<SentRequest> s_unanswered;

    struct AnswerCall {
        ext_character_answer answer;
        bool shown;
    };

    static void AnswerInside(void* user) {
        AnswerCall* call = static_cast<AnswerCall*>(user);
        call->shown = s_answer(&call->answer) != 0;
    }

    static void AnswerAside(void* user) {
        std::string text;

        if (!CatchEverywhere(AnswerInside, user, text)) {
            Ecs::ExtensionHostLog(EXT_LOG_ERROR, ("characters: a script error left the function of set_answer: " + text).c_str());
        }
    }

    static bool TellAnswer(const CharacterRequest& request, uint32_t result, int32_t code, const char* token) {
        if (!s_answer || !OnMainThread()) {
            return false;
        }

        AnswerCall call = {};
        call.answer.struct_size = sizeof(call.answer);
        call.answer.what = request.what;
        call.answer.guid = request.guid;
        call.answer.token = token;
        call.answer.code = code;
        call.answer.result = result;

        // The end of another request may be told inside this call, when the function asks for the list.
        const bool outer = std::exchange(s_answerRuns, true);
        RunAside(AnswerAside, &call);
        s_answerRuns = outer;
        // The function may have taken itself away.
        g_characterAnswer = s_answer || outer;
        return call.shown;
    }

    void CharacterRequestEndedWork(bool all) {
        if (all) {
            s_unanswered.clear();
        }

        if (s_running.what) {
            const CharacterRequest request = std::exchange(s_running, {});
            TellAnswer(request, EXT_ANSWER_ENDED, s_answered ? s_answerCode : -1, nullptr);
        }
    }

    bool CharacterRequestAllowedWork() {
        if (s_answerRuns) {
            Ecs::ExtensionHostLog(EXT_LOG_ERROR, "characters: a request started inside the function of set_answer is not made");
        }

        return !s_answerRuns;
    }

    void CharacterRequestStartedWork(uint32_t what, uint64_t guid) {
        s_running = { { what, guid }, ++s_serial };
        s_answered = false;

        // Nothing is sent without a connection, and nothing answered.
        if (what >= EXT_ANSWER_CUSTOMIZATION && g_clientConnection && g_clientConnection->m_connected) {
            s_unanswered.push_back(s_running);
        }
    }

    void CharacterAnsweredWork(uint32_t what, int32_t code) {
        // The answer of a cancelled creation may come while a deletion runs.
        if (s_running.what == what) {
            s_answered = true;
            s_answerCode = code;
        }
    }

    CharacterRequest TakeCharacterRequest(uint32_t what) {
        if (s_running.what != what) {
            return {};
        }

        if (!s_answered) {
            CharacterRequestEndedWork(false);
            return {};
        }

        return std::exchange(s_running, {});
    }

    CharacterRequest TakeCustomizationRequest(bool change, uint64_t guid) {
        const auto found = std::ranges::find_if(s_unanswered, [&](const SentRequest& sent) { return (sent.what != EXT_ANSWER_CUSTOMIZATION) == change && (!guid || sent.guid == guid); });

        if (found == s_unanswered.end()) {
            return {};
        }

        const SentRequest request = *found;
        s_unanswered.erase(found);

        if (s_running.serial == request.serial) {
            s_running = {};
        }

        return request;
    }

    bool CharacterRefused(const CharacterRequest& request, int32_t code, const char* token) {
        return TellAnswer(request, EXT_ANSWER_REFUSED, code, token);
    }

    void CharacterDone(const CharacterRequest& request, int32_t code) {
        if (request.what) {
            TellAnswer(request, EXT_ANSWER_DONE, code, nullptr);
        }
    }

    static void ForgetRequests() {
        s_running = {};
        s_unanswered.clear();
    }

    static int ApiSetAnswer(int (*fn)(const ext_character_answer* answer)) {
        if (!OnMainThread()) {
            return 0;
        }

        s_answer = fn;
        // Until it returns nothing starts, even when it takes itself away.
        g_characterAnswer = fn || s_answerRuns;

        if (!fn) {
            ForgetRequests();
        }

        return 1;
    }

    // ---- The look and the name of a new character

    uint32_t g_creationLook;

    static std::array<uint8_t, 5> s_creationLook;

    void CreationLookWork(std::span<uint8_t, 5> look) {
        for (size_t i = 0; i < look.size(); i++) {
            if (g_creationLook & (1u << i)) {
                look[i] = s_creationLook[i];
            }
        }
    }

    static int ApiSetCreationLook(const uint8_t* look, uint32_t mask) {
        if (!OnMainThread() || (!look && mask) || mask >> s_creationLook.size()) {
            return 0;
        }

        if (mask) {
            std::copy_n(look, s_creationLook.size(), s_creationLook.begin());
        }

        g_creationLook = mask;
        return 1;
    }

    /// Whether the end of the text comes inside a letter. The check of the client counts the bytes of a letter by the first
    /// one alone, and would read on past the end.
    static bool EndsInsideLetter(const char* text) {
        while (*text) {
            const int more = std::clamp(std::countl_one(static_cast<uint8_t>(*text++)) - 1, 0, 5);

            for (int i = 0; i < more; i++) {
                if (!*text++) {
                    return true;
                }
            }
        }

        return false;
    }

    static int ApiCheckName(const char* name, uint32_t* code, const char** token) {
        if (!OnMainThread() || !name || !ValidateNameIsReady()) {
            return 0;
        }

        const int32_t result = EndsInsideLetter(name) ? CHAR_NAME_INVALID_CHARACTER : ClientServices::CharacterValidateName(name);

        if (code) {
            *code = static_cast<uint32_t>(result);
        }

        if (token) {
            *token = ClientServices::GetErrorToken(result);
        }

        return 1;
    }

    // ---- The end of the connection

    bool g_isEndAsked;

    /// The client told something to the DLL or to a script, reads its messages or builds the login screens, and goes on with
    /// the connection or the screens after that.
    static bool IsInsideWork() {
        return s_depth || s_answerRuns || CGlueMgr::IsBuilding() || FrameScript_IsSignalling() || NETEVENTQUEUE::IsPolling();
    }

    void EndAskedConnectionWork() {
        g_isEndAsked = false;

        if (CGlueMgr::HasConnection()) {
            CGlueMgr::EndConnection();
        }
    }

    static int ApiEndConnection() {
        if (!OnMainThread() || !CGlueMgr::HasConnection()) {
            return 0;
        }

        if (IsInsideWork()) {
            g_isEndAsked = true;
        } else {
            CGlueMgr::EndConnection();
        }

        return 1;
    }

    void CharactersForget() {
        StopServing();
        g_isEndAsked = false;
        s_list = nullptr;
        g_characterList = false;
        s_answer = nullptr;
        g_characterAnswer = false;
        ForgetRequests();
        g_creationLook = 0;
        CharacterOrder::Forget();
        RealmConnection::s_characterLimit = RealmConnection::CHARACTER_ENUM_COUNT_LIMIT;
    }

    const ext_characters_api g_characters = {
        sizeof(ext_characters_api),
        EXT_CHARACTERS_VERSION,
        ApiSetList,
        ApiSetOrder,
        ApiSetLimit,
        ApiSetAnswer,
        ApiSetCreationLook,
        ApiCheckName,
        ApiEndConnection,
    };
}
