// The table "characters" over the connection and the login screens of the client. The connection has no server: what the
// client sends is held, and the answers are messages made here. The characters have no model.
#include <windows.h>
#include <algorithm>
#include <array>
#include <bit>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>
// The test plays the server and the screens by hand, which only their own code does otherwise.
#define private public
#define protected public
#include "game/data/dbc/RecordTable.h"
#include "game/network/client-services/ClientServices.h"
#include "game/network/connection/NetClient.h"
#include "game/ui/login/CGlueMgr.h"
#undef private
#undef protected
#include "engine/base/CDataStore.h"
#include "engine/base/Prop.h"
#include "engine/console/ConsoleVar.h"
#include "engine/console/Types.h"
#include "engine/ui/script/FrameScript.h"
#include "engine/ui/script/FrameScript_Object.h"
#include "game/app/Client.h"
#include "game/app/LoadingScreen.h"
#include "game/data/dbc/DBClient.h"
#include "game/data/names/ValidateName.h"
#include "game/data/db2/CreatureRows.h"
#include "game/data/records/ChrClassesRec.h"
#include "game/data/records/ChrRacesRec.h"
#include "game/data/records/CreatureFamilyRec.h"
#include "game/entities/objects/WGUID.h"
#include "game/extensions/Common.h"
#include "game/extensions/Tables.h"
#include "game/network/connection/RealmConnection.h"
#include "game/ui/character-select/CharacterCreation.h"
#include "game/ui/character-select/CharacterOrder.h"
#include "game/ui/character-select/CharacterSelection.h"
#include "game/ui/character-select/CharacterSelectionDisplay.h"
#include "game/ui/login/GlueMgr.h"
#include "tools/ext-tables-test/Checks.h"
#include "tools/ext-tables-test/Scripts.h"
#include "tools/ext-tables-test/SilentDevice.h"

static const ext_characters_api& s_api = ExtensionTables::g_characters;

using Guids = std::vector<uint64_t>;
using Bytes = std::vector<uint8_t>;

// ---- What happens, in order: the states told and the events of the scripts.

static std::string s_trace;
static std::function<void(const ext_character_list&)> s_inside;

static void Told(const ext_character_list* list) {
    s_trace += std::to_string(list->state);

    if (list->state == EXT_CHARACTERS_FAILED) {
        s_trace += ":" + std::to_string(list->code);
    } else {
        CHECK(!list->code);
    }

    s_trace += " ";
    CHECK(list->struct_size == 48 && list->character_size == 56 && !list->characters == !list->count);

    if (s_inside) {
        s_inside(*list);
    }
}

static int ScriptTrace(lua_State* L) {
    s_trace += lua_tolstring(L, 1, nullptr);
    s_trace += " ";
    return 0;
}

static std::string Trace() {
    return std::exchange(s_trace, {});
}

static bool Is(const std::string& found, const std::string& expected) {
    if (found != expected) {
        printf("    found    %s\n    expected %s\n", found.c_str(), expected.c_str());
    }

    return found == expected;
}

struct EventFrame : FrameScript_Object {
    int32_t m_meta = 0;

    const char* GetName() override {
        return "CharactersFrame";
    }

    int32_t GetScriptMetaTable() override {
        return this->m_meta;
    }

    bool IsA(int32_t) override {
        return false;
    }
};

// ---- The server

struct Sheet {
    uint64_t guid = 0;
    std::string name;
    uint32_t flags = 0;
    uint32_t customize = 0;
};

template <class T>
static void Put(Bytes& bytes, T value) {
    const auto raw = std::bit_cast<std::array<uint8_t, sizeof(T)>>(value);
    bytes.insert(bytes.end(), raw.begin(), raw.end());
}

static void PutSheet(Bytes& bytes, const Sheet& sheet) {
    Put(bytes, sheet.guid);
    bytes.insert(bytes.end(), sheet.name.begin(), sheet.name.end());
    bytes.push_back(0);

    // Race, class, sex, skin, face, hair style, hair colour, facial hair, level.
    for (const uint8_t value : { 1, 2, 1, 3, 4, 5, 6, 7, 80 }) {
        bytes.push_back(value);
    }

    Put<uint32_t>(bytes, 12);
    Put<uint32_t>(bytes, 571);

    for (const float place : { 1.0f, 2.0f, 3.0f }) {
        Put(bytes, place);
    }

    Put<uint32_t>(bytes, 99);
    Put(bytes, sheet.flags);
    Put(bytes, sheet.customize);
    bytes.push_back(1);

    for (int i = 0; i < 3; i++) {
        Put<uint32_t>(bytes, 0);
    }

    for (int i = 0; i < CHARACTER_INFO::INVENTORY_DISPLAY_SLOT_COUNT; i++) {
        Put<uint32_t>(bytes, 0);
        bytes.push_back(0);
        Put<uint32_t>(bytes, 0);
    }
}

static Bytes List(const std::vector<Sheet>& sheets) {
    Bytes bytes;
    Put<uint16_t>(bytes, SMSG_CHAR_ENUM);
    bytes.push_back(static_cast<uint8_t>(sheets.size()));

    for (const Sheet& sheet : sheets) {
        PutSheet(bytes, sheet);
    }

    return bytes;
}

static std::vector<Sheet> Sheets(const Guids& guids) {
    std::vector<Sheet> sheets;

    for (const uint64_t guid : guids) {
        sheets.push_back({ guid, "Name" + std::to_string(guid) });
    }

    return sheets;
}

/// Characters 1 to `count`.
static Guids Many(uint32_t count) {
    Guids guids;

    for (uint32_t i = 1; i <= count; i++) {
        guids.push_back(i);
    }

    return guids;
}

static void Receive(Bytes bytes) {
    g_clientConnection->HandleData(0, bytes.data(), static_cast<int32_t>(bytes.size()));
}

static void Idle() {
    CGlueMgr::Idle(nullptr, nullptr);
}

static void Ask() {
    Run("GetCharacterListUpdate()");
}

/// A whole request: asked by the scripts, answered, shown.
static void Give(const Guids& guids) {
    Ask();
    Receive(List(Sheets(guids)));
    Idle();
}

struct Sent {
    uint32_t message;
    uint64_t guid;
};

/// What the client sent since the last call.
static std::vector<Sent> TakeSent() {
    std::vector<Sent> sent;

    for (auto* held = g_clientConnection->m_heldMessages.Head(); held; held = g_clientConnection->m_heldMessages.Next(held)) {
        Sent one = {};
        held->m_msg.Get(one.message);

        if (held->m_msg.m_read < held->m_msg.m_size) {
            held->m_msg.Get(one.guid);
        }

        sent.push_back(one);
    }

    g_clientConnection->m_heldMessages.Clear();
    return sent;
}

// ---- The screens

static Guids Shown() {
    Guids guids;

    for (uint32_t i = 0; i < CCharacterSelection::s_characterList.Count(); i++) {
        guids.push_back(CCharacterSelection::s_characterList[i].m_characterInfo.guid.m_guid);
    }

    return guids;
}

/// The character selected, 0 without one.
static uint64_t Selected() {
    const CharacterSelectionDisplay* display = CCharacterSelection::GetCharacterDisplay(CCharacterSelection::s_selectionIndex);
    return display ? display->m_characterInfo.guid.m_guid : 0;
}

static int32_t Saved() {
    return g_lastCharacterIndexVar->m_intValue;
}

static void Save(int32_t index) {
    g_lastCharacterIndexVar->Set(index, true, false, false, true);
}

static int Order(const Guids& guids) {
    return s_api.set_order(guids.data(), static_cast<uint32_t>(guids.size()));
}

/// What the scripts read of the list.
static std::string Read() {
    Run("T_READ = GetNumCharacters() .. ' ' .. tostring((GetCharacterInfo(1)))");
    return String("T_READ");
}

/// Nothing was ever asked by an extension, no list, no character played.
static void Afresh() {
    ExtensionTables::CharactersForget();
    ExtensionTables::Publish();
    s_inside = nullptr;
    CGlueMgr::m_idleState = IDLE_NONE;
    g_clientConnection->m_characterListAsked = false;
    g_clientConnection->m_characterList.Clear();
    CCharacterSelection::s_characterList.SetCount(0);
    CCharacterSelection::s_selectionIndex = 0;
    CCharacterCreation::m_existingCharacterIndex = -1;
    Save(0);
    TakeSent();
    ClearLog();
    Trace();
}

struct Entered {};

static std::string s_savedAtEntry;

/// Entering the world goes on to load it: the test stops it at the position it keeps.
static bool StopEntry(CVar*, const char*, const char* value, void*) {
    s_savedAtEntry = value;
    throw Entered();
}

/// The character that enters the world, 0 when none does; the position kept for it is in s_savedAtEntry, and is kept.
static uint64_t Enter() {
    uint64_t guid = 0;
    s_savedAtEntry.clear();
    g_lastCharacterIndexVar->m_callback = StopEntry;

    try {
        CGlueMgr::EnterWorld();
    } catch (const Entered&) {
        guid = CGlueMgr::m_characterInfo->guid.m_guid;
    }

    g_lastCharacterIndexVar->m_callback = nullptr;

    if (guid) {
        Save(atoi(s_savedAtEntry.c_str()));
    }

    return guid;
}

template <class T>
static void FillOne(RecordTable<T>& table, T row, uint32_t id) {
    row.m_ID = static_cast<int32_t>(id);
    row.m_nameMale = "";
    row.m_nameFemale = "";
    table.m_read.rows.assign(1, row);
    table.m_index.Build(std::span(&id, 1));
}

/// The connection is lost, and there again for what follows.
static void Lose() {
    CGlueMgr::m_disconnectPending = 1;
    g_clientConnection->HandleDisconnect();
    CGlueMgr::m_disconnectPending = 0;
    g_clientConnection->m_netState = NS_CONNECTED;
    g_clientConnection->m_connected = 1;
}

static const char* const SHOWN_NOTHING_ASKED = "open close selected:1/1 list:0 ";

static void Untouched() {
    Case("characters: nothing asked, the client as it was");
    Afresh();

    for (const uint32_t count : { 1u, 10u }) {
        Give(Many(count));
        CHECK(Is(Trace(), SHOWN_NOTHING_ASKED) && Shown() == Many(count) && Selected() == 1);
    }

    Give({});
    CHECK(Is(Trace(), SHOWN_NOTHING_ASKED) && Shown().empty());

    // The position is a number and nothing more.
    Save(2);
    Give({ 30, 10, 20 });
    CHECK(Is(Trace(), "open close selected:1/3 list:0 ") && Selected() == 20 && Saved() == 2);
    Give({ 20, 30, 10 });
    CHECK(Selected() == 10 && Saved() == 2);
    Give({ 5 });
    CHECK(Selected() == 5 && Saved() == 2);
    Trace();

    Give(Many(11));
    CHECK(Is(Trace(), "open open ") && Shown().empty() && !g_clientConnection->m_statusResult && g_clientConnection->m_errorCode == 45);
    CHECK(!CharacterOrder::g_used && !ExtensionTables::g_characterList && RealmConnection::s_characterLimit == 10);
    CCharacterSelection::ClearCharacterList();
    CHECK(Is(Trace(), "selected:1/1 list:0 "));
}

static void States() {
    Case("characters: every state, once and in order, and what the scripts read in it");
    Afresh();
    CHECK(s_api.set_list(Told) == 1);
    std::string read;
    s_inside = [&](const ext_character_list& list) {
        read += std::to_string(list.state) + "=" + Read() + " " + std::to_string(list.count) + "/" + std::to_string(Selected()) + "; ";
    };

    Ask();
    CHECK(Is(Trace(), "open 1 ") && TakeSent().size() == 1);
    Receive(List(Sheets({ 7, 8, 9 })));
    CHECK(Is(Trace(), ""));
    Idle();
    CHECK(Is(Trace(), "close 2 selected:1/1 list:1/3 6 "));
    Idle();
    CHECK(Is(Trace(), ""));
    CHECK(Is(read, "1=0 nil 0/0; 2=3 Name7 3/0; 6=3 Name7 3/7; "));

    // The screen that opens asks without emptying the list first: the one in place is still read.
    read.clear();
    CGlueMgr::GetCharacterList();
    CHECK(Is(Trace(), "open 1 ") && Is(read, "1=3 Name7 0/7; "));
    read.clear();
    Receive(List(Sheets(Many(11))));
    CHECK(Is(Trace(), "3:45 ") && Is(read, "3=3 Name7 0/7; "));
    Idle();
    CHECK(Is(Trace(), "open ") && Shown() == Guids({ 7, 8, 9 }));

    read.clear();
    Give({});
    CHECK(Is(Trace(), "open 1 close 2 selected:1/1 list:1/0 6 ") && Is(read, "1=0 nil 0/0; 2=0 nil 0/0; 6=0 nil 0/0; "));

    Case("characters: a change of one character");
    Give({ 7, 8, 9 });
    Trace();
    read.clear();
    CCharacterSelection::UpdateCharacterName(WOWGUID{ 8 }, "Other");
    CHECK(Is(Trace(), "4 list:1/3 ") && !strcmp(CCharacterSelection::s_characterList[1].m_characterInfo.name, "Other"));
    std::string name;
    uint32_t flags = 0;
    uint8_t race = 0;
    s_inside = [&](const ext_character_list& list) {
        name = list.characters[1].name;
        flags = list.characters[1].flags;
        race = list.characters[1].race;
    };
    CCharacterSelection::UpdateCharacterInfo(WOWGUID{ 8 }, "Third", 0, 1, 2, 3, 4, 5, 6);
    CHECK(Is(Trace(), "4 list:1/3 ") && name == "Third" && race == 6);
    CCharacterSelection::UpdateCharacterNameDeclension(WOWGUID{ 8 });
    CHECK(Is(Trace(), "4 ") && (flags & CharEnumFlags::CHARACTER_FLAG_DECLINED));
    // A character that is not in the list changes nothing.
    CCharacterSelection::UpdateCharacterName(WOWGUID{ 1000 }, "None");
    CCharacterSelection::UpdateCharacterInfo(WOWGUID{ 1000 }, "None", 0, 0, 0, 0, 0, 0, 0);
    CCharacterSelection::UpdateCharacterNameDeclension(WOWGUID{ 1000 });
    CHECK(Is(Trace(), ""));

    Case("characters: the ends without a list");
    s_inside = nullptr;
    // The player cancels: the client empties the list at once, and again as it goes back to the realms.
    Ask();
    CGlueMgr::StatusDialogClick();
    CHECK(Is(Trace(), "open 1 3:2 5 selected:1/1 list:1/0 "));
    CCharacterSelection::ClearCharacterList();
    CHECK(Is(Trace(), "selected:1/1 list:1/0 "));
    CGlueMgr::m_idleState = IDLE_NONE;
    Give({ 7 });
    Trace();
    CCharacterSelection::ClearCharacterList();
    CHECK(Is(Trace(), "5 selected:1/1 list:1/0 "));

    TakeSent();
    g_clientConnection->m_connected = 0;
    Ask();
    CHECK(Is(Trace(), "open 1 3:4 ") && TakeSent().empty());
    g_clientConnection->m_connected = 1;
    CGlueMgr::m_idleState = IDLE_NONE;

    Ask();
    Trace();
    Lose();
    CHECK(Is(Trace(), "3:3 "));
    // Nothing is asked any more: the end of the connection is no news of the list.
    Lose();
    g_clientConnection->Cancel(2);
    CHECK(Is(Trace(), ""));

    // The end of another request is not told.
    g_clientConnection->RequestCharacterDelete(WOWGUID{ 7 });
    g_clientConnection->Cancel(2);
    CHECK(Is(Trace(), ""));

    Case("characters: the end between the answer and the list shown");
    // Empty since before the request: the cancel tells it again.
    CCharacterSelection::ClearCharacterList();
    CCharacterSelection::ClearCharacterList();
    Trace();
    Ask();
    Receive(List(Sheets({ 7, 8 })));
    CGlueMgr::StatusDialogClick();
    CHECK(Is(Trace(), "open 1 3:2 5 selected:1/1 list:1/0 "));
    CGlueMgr::StatusDialogClick();
    CHECK(Is(Trace(), "selected:1/1 list:1/0 "));
    CGlueMgr::m_idleState = IDLE_NONE;
    Ask();
    Receive(List(Sheets({ 7, 8 })));
    Lose();
    CHECK(Is(Trace(), "open 1 3:3 "));
    Idle();
    CHECK(Is(Trace(), "") && Shown().empty());
    // A refused list has ended already.
    Ask();
    Receive(List(Sheets(Many(11))));
    CGlueMgr::StatusDialogClick();
    Lose();
    CHECK(Is(Trace(), "open 1 3:45 5 selected:1/1 list:1/0 "));

    Case("characters: a cancel and a lost connection long after the list was shown");
    Give({ 7, 8 });
    CHECK(Is(Trace(), "open 1 close 2 selected:1/1 list:1/2 6 "));
    g_clientConnection->Cancel(2);
    CGlueMgr::StatusDialogClick();
    Lose();
    CHECK(Is(Trace(), "") && Shown() == Guids({ 7, 8 }));

    Case("characters: a request whose place another took");
    Ask();
    Trace();
    g_clientConnection->RequestCharacterDelete(WOWGUID{ 7 });
    Lose();
    CHECK(Is(Trace(), ""));
    CHARACTER_CREATE_INFO look = {};
    strcpy(look.name, "Other");

    for (const auto change : { CGlueMgr::CustomizeCharacter, CGlueMgr::FactionChange, CGlueMgr::RaceChange }) {
        Ask();
        Trace();
        change(WOWGUID{ 7 }, &look);
        Lose();
        CHECK(Is(Trace(), "open "));
    }
}

static void Contents() {
    Case("characters: what a character says");
    Afresh();
    s_api.set_list(Told);
    strcpy(CGlueMgr::m_accountName, "ACCOUNT");
    g_clientConnection->m_regionId = 1;
    g_clientConnection->m_battlegroupId = 2;
    g_clientConnection->m_realmId = 3;
    int seen = 0;
    s_inside = [&](const ext_character_list& list) {
        CHECK(!strcmp(list.account, "ACCOUNT") && list.region == 1 && list.battlegroup == 2 && list.realm == 3);

        if (list.state == EXT_CHARACTERS_ARRIVED) {
            seen++;
            const ext_character& one = list.characters[1];
            const uint8_t look[5] = { 3, 4, 5, 6, 7 };
            const uint8_t zero[6] = {};
            CHECK(list.count == 2 && one.struct_size == 56 && one.guid == 0xF000000000000002 && !strcmp(one.name, "Second"));
            CHECK(one.map == 571 && one.zone == 12 && one.guild == 99 && one.flags == 0x2000 && one.customize == 1);
            CHECK(one.race == 1 && one.class_id == 2 && one.sex == 1 && one.level == 80 && one.first_login == 1);
            CHECK(!memcmp(one.look, look, sizeof(look)) && !memcmp(one.reserved, zero, sizeof(zero)));
        }
    };
    Ask();
    Receive(List({ { 1, "First" }, { 0xF000000000000002, "Second", 0x2000, 1 } }));
    Idle();
    CHECK(seen == 1);
    CGlueMgr::m_accountName[0] = 0;
    g_clientConnection->m_regionId = g_clientConnection->m_battlegroupId = g_clientConnection->m_realmId = 0;
}

static void Limit() {
    Case("characters: the limit");
    Afresh();
    CHECK(!s_api.set_limit(0) && !s_api.set_limit(9) && !s_api.set_limit(256) && !s_api.set_limit(UINT32_MAX) && RealmConnection::s_characterLimit == 10);
    CHECK(s_api.set_limit(11) == 1);
    Give(Many(11));
    CHECK(Shown() == Many(11));
    Give(Many(12));
    CHECK(Shown().empty() && g_clientConnection->m_errorCode == 45);
    CHECK(s_api.set_limit(255) == 1 && !s_api.set_limit(256) && RealmConnection::s_characterLimit == 255);
    s_api.set_list(Told);
    Save(254);
    uint32_t count = 0;
    s_inside = [&](const ext_character_list& list) {
        count = list.count;
        CHECK(list.state != EXT_CHARACTERS_SHOWN || (list.characters[254].guid == 255 && !strcmp(list.characters[254].name, "Name255")));
    };
    Trace();
    Give(Many(255));
    CHECK(Is(Trace(), "open 1 close 2 selected:1/255 list:1/255 6 ") && Shown() == Many(255) && Selected() == 255 && count == 255);
    CHECK(s_api.set_limit(10) == 1);
    CHECK(Shown().size() == 255);
    s_inside = nullptr;
    Give(Many(11));
    CHECK(Shown().empty());

    Case("characters: a message cut at each byte, too long, or with the wrong number");
    CHECK(s_api.set_limit(255) == 1 && Order({ 3, 1 }) == 1);

    for (const uint32_t characters : { 0u, 1u, 3u }) {
        const Bytes whole = List(Sheets(Many(characters)));
        uint32_t refused = 0;

        for (size_t size = 2; size < whole.size(); size++) {
            Ask();
            Trace();
            // Its own block, as long as the cut message: a read past the end is outside of it.
            Receive(Bytes(whole.begin(), whole.begin() + static_cast<ptrdiff_t>(size)));
            refused += Trace() == "3:45 " && g_clientConnection->m_characterList.Count() == 0;
            Idle();
            CHECK(Shown().empty());
        }

        CHECK(refused == whole.size() - 2);
        Bytes longer = whole;
        longer.push_back(0);
        Ask();
        Trace();
        Receive(longer);
        CHECK(Is(Trace(), "3:45 "));
        Idle();

        // The forty bytes that may follow the characters.
        longer = whole;

        for (uint32_t i = 0; i < 10; i++) {
            Put<uint32_t>(longer, i);
        }

        Ask();
        Receive(longer);
        Idle();
        CHECK(Shown().size() == characters && g_clientConnection->m_restrictBloodElf == 9);
        longer.push_back(0);
        Ask();
        Trace();
        Receive(longer);
        CHECK(Is(Trace(), "3:45 "));
        Idle();
    }

    for (const uint8_t number : { 0, 2, 4, 255 }) {
        Bytes wrong = List(Sheets(Many(3)));
        wrong[2] = number;
        Ask();
        Trace();
        Receive(wrong);
        CHECK(Is(Trace(), "3:45 "));
        Idle();
        CHECK(Shown().empty());
    }

    // A name without an end, and one longer than the client keeps.
    std::vector<Sheet> sheets = Sheets({ 1 });
    sheets[0].name = std::string(400, 'a');
    Bytes endless = List(sheets);
    endless.resize(300);
    Ask();
    Trace();
    Receive(endless);
    CHECK(Is(Trace(), "3:45 "));
    Idle();
    g_clientConnection->m_restrictBloodElf = 0;
}

static void Orders() {
    Case("characters: an order");
    Afresh();
    Give({ 1, 2, 3, 4, 5 });
    // An empty order before any other is none.
    CHECK(s_api.set_order(nullptr, 0) == 1 && !CharacterOrder::g_used);
    CHECK(!s_api.set_order(nullptr, 1) && !CharacterOrder::g_used);
    const Guids many = Many(256);
    CHECK(!s_api.set_order(many.data(), 256) && !CharacterOrder::g_used);

    // Unknown ones and doubles.
    CHECK(Order({ 4, 900, 2, 4, 2, 901 }) == 1);
    CHECK(Shown() == Guids({ 1, 2, 3, 4, 5 }));
    Give({ 1, 2, 3, 4, 5 });
    CHECK(Shown() == Guids({ 4, 2, 1, 3, 5 }));
    // A new one is last, one that is gone leaves no hole.
    Give({ 6, 1, 3, 4, 5 });
    CHECK(Shown() == Guids({ 4, 6, 1, 3, 5 }));
    // A refusal changes nothing.
    CHECK(!s_api.set_order(many.data(), 256) && !s_api.set_order(nullptr, 3));
    Give({ 1, 2, 3, 4, 5 });
    CHECK(Shown() == Guids({ 4, 2, 1, 3, 5 }));
    // The array is copied.
    Guids order = { 5, 4 };
    CHECK(Order(order) == 1);
    order = { 1, 2 };
    Give({ 1, 2, 3, 4, 5 });
    CHECK(Shown() == Guids({ 5, 4, 1, 2, 3 }));
    CHECK(s_api.set_order(nullptr, 0) == 1);
    Give({ 1, 2, 3, 4, 5 });
    CHECK(Shown() == Guids({ 1, 2, 3, 4, 5 }));
    s_api.set_limit(255);
    Guids backwards = Many(255);
    std::ranges::reverse(backwards);
    CHECK(Order(backwards) == 1);
    Give(Many(255));
    CHECK(Shown() == backwards);

    Case("characters: the character last played stays the one selected");
    Afresh();
    Save(1);
    Give({ 1, 2, 3, 4 });
    CHECK(Selected() == 2);
    // The list in place is that of the server: position 1 is the character 2, last in the new order.
    CHECK(Order({ 4, 3, 1, 2 }) == 1 && Saved() == 3 && Selected() == 2);
    Give({ 1, 2, 3, 4 });
    CHECK(Shown() == Guids({ 4, 3, 1, 2 }) && Selected() == 2 && Saved() == 3);
    CHECK(Order({ 2 }) == 1 && Saved() == 0 && Selected() == 2);
    // The place of each while the list in place still has the order before.
    CHECK(CCharacterSelection::s_selectionIndex == 3);
    Give({ 1, 2, 3, 4 });
    CHECK(Selected() == 2 && Saved() == 0);
    // Another is selected: the one played last is still the one kept.
    Run("SelectCharacter(3)");
    CHECK(Selected() == 3 && Saved() == 0);
    CHECK(s_api.set_order(nullptr, 0) == 1 && Saved() == 1);
    Give({ 1, 2, 3, 4 });
    CHECK(Selected() == 2);
    // The server sends another order, and one more before it.
    Give({ 9, 4, 3, 2, 1 });
    CHECK(Selected() == 2 && Saved() == 3);
    // It is gone, and no character has its number: the first is selected, and its number kept.
    Give({ 9, 4 });
    CHECK(Selected() == 9 && Saved() == 0);
    Give({ 9, 4, 3, 2, 1 });
    CHECK(Selected() == 2 && Saved() == 3);

    Case("characters: another is followed in the lists without the one last played");
    Afresh();
    Save(1);
    Give({ 1, 2, 3 });
    Order({ 3, 1, 2 });
    Give({ 1, 2, 3 });
    CHECK(Selected() == 2 && Saved() == 2);
    // Another realm: the one at the number kept.
    CCharacterSelection::ClearCharacterList();
    Give({ 11, 12, 13, 14 });
    CHECK(Selected() == 13 && Saved() == 2);
    CHECK(Order({ 13, 3, 1, 2 }) == 1 && Saved() == 0 && Selected() == 13);
    Give({ 11, 12, 13, 14 });
    CHECK(Shown() == Guids({ 13, 11, 12, 14 }) && Selected() == 13 && Saved() == 0);
    CHECK(Order({ 14, 12, 3, 1, 2 }) == 1 && Saved() == 3);
    Give({ 11, 12, 13, 14 });
    CHECK(Shown() == Guids({ 14, 12, 11, 13 }) && Selected() == 13 && Saved() == 3);
    // Back and forth, each keeps its own.
    CCharacterSelection::ClearCharacterList();
    Give({ 1, 2, 3 });
    CHECK(Shown() == Guids({ 3, 1, 2 }) && Selected() == 2 && Saved() == 2);
    CCharacterSelection::ClearCharacterList();
    Give({});
    CHECK(Saved() == 2);
    Give({ 11, 12, 13, 14 });
    CHECK(Selected() == 13 && Saved() == 3);
    // Who enters the world there is the one last played.
    Run("SelectCharacter(1)");
    CHECK(Enter() == 14 && Saved() == 0);
    Order({ 11 });
    CHECK(Saved() == 3);
    Give({ 11, 12, 13, 14 });
    CHECK(Shown() == Guids({ 11, 12, 13, 14 }) && Selected() == 14);

    // The one last played is deleted: the one that has its number, wherever the next orders put it.
    Order({ 14 });
    Give({ 11, 12, 13, 14 });
    CHECK(Selected() == 14 && Saved() == 0);
    Give({ 11, 12, 13 });
    CHECK(Selected() == 11 && Saved() == 0);
    Order({ 13, 12 });
    CHECK(Saved() == 2);
    Give({ 11, 12, 13 });
    CHECK(Shown() == Guids({ 13, 12, 11 }) && Selected() == 11 && Saved() == 2);

    Case("characters: the order at the start, the position in the settings being one of that order");
    // At the start of the DLL, before the settings and the connection.
    Afresh();
    {
        ClientConnection* connection = std::exchange(g_clientConnection, nullptr);
        CVar* saved = std::exchange(g_lastCharacterIndexVar, nullptr);
        CHECK(Order({ 3, 1, 2 }) == 1);
        g_clientConnection = connection;
        g_lastCharacterIndexVar = saved;
    }
    Save(0);
    Give({ 1, 2, 3 });
    CHECK(Shown() == Guids({ 3, 1, 2 }) && Selected() == 3 && Saved() == 0);

    // At the first request.
    Afresh();
    Save(1);
    s_api.set_list(Told);
    s_inside = [](const ext_character_list& list) {
        if (list.state == EXT_CHARACTERS_ASKED) {
            CHECK(Order({ 3, 1, 2 }) == 1);
        }
    };
    Give({ 1, 2, 3 });
    CHECK(Shown() == Guids({ 3, 1, 2 }) && Selected() == 1 && Saved() == 1);

    // Another order at each request.
    int request = 0;
    s_inside = [&](const ext_character_list& list) {
        if (list.state == EXT_CHARACTERS_ASKED) {
            Order(++request & 1 ? Guids{ 2 } : Guids{ 1, 3 });
        }
    };

    for (int i = 0; i < 4; i++) {
        Give({ 1, 2, 3 });
        CHECK(Shown() == (request & 1 ? Guids{ 2, 1, 3 } : Guids{ 1, 3, 2 }) && Selected() == 1);
    }

    Case("characters: the customization screen keeps its character");
    Afresh();
    Give({ 1, 2, 3 });
    CCharacterCreation::m_existingCharacterIndex = 1;
    CCharacterCreation::m_existingCharacterGuid = 2;
    Order({ 3, 1 });
    Give({ 1, 2, 3 });
    CHECK(CCharacterCreation::m_existingCharacterIndex == 2);
    // Gone: no other character, nor the screen of a new one.
    Give({ 1, 3 });
    CHECK(CCharacterCreation::m_existingCharacterIndex == INT32_MAX && !CCharacterSelection::GetCharacterDisplay(INT32_MAX));
    CCharacterCreation::m_existingCharacterIndex = -1;
    Give({ 1, 2, 3 });
    CHECK(CCharacterCreation::m_existingCharacterIndex == -1);
}

static void Chosen() {
    Case("characters: the one shown is the one deleted, and the one that enters the world");
    Afresh();
    Give({ 1, 2, 3 });
    Order({ 3, 1, 2 });
    TakeSent();
    // Before the list arrives the places are those shown.
    Run("DeleteCharacter(1)");
    std::vector<Sent> sent = TakeSent();
    CHECK(sent.size() == 1 && sent[0].message == CMSG_CHAR_DELETE && sent[0].guid == 1);
    CGlueMgr::StatusDialogClick();
    Give({ 1, 2, 3 });
    TakeSent();

    for (const auto& [index, guid] : { std::pair(1, 3u), std::pair(2, 1u), std::pair(3, 2u) }) {
        Run("DeleteCharacter(" + std::to_string(index) + ")");
        sent = TakeSent();
        CHECK(sent.size() == 1 && sent[0].message == CMSG_CHAR_DELETE && sent[0].guid == guid);
        CGlueMgr::StatusDialogClick();
        Run("SelectCharacter(" + std::to_string(index) + ")");
        CHECK(Enter() == guid && s_savedAtEntry == std::to_string(index - 1));
    }

    // Back from the world: the same one is selected, in another order too.
    Give({ 1, 2, 3 });
    CHECK(Selected() == 2);
    // A new order that no list has shown yet: the position kept is of that order.
    Order({ 2, 3, 1 });
    Run("SelectCharacter(2)");
    CHECK(Selected() == 1 && Enter() == 1 && s_savedAtEntry == "2");
    Give({ 1, 2, 3 });
    CHECK(Shown() == Guids({ 2, 3, 1 }) && Selected() == 1 && Saved() == 2);

    Case("characters: nobody enters the world while a new list is told");
    uint64_t entered = 0;
    s_api.set_list(Told);
    s_inside = [&](const ext_character_list& list) {
        if (list.state == EXT_CHARACTERS_ARRIVED) {
            entered = Enter();
            Run("SetCharacterSelectFacing(10)");
        }
    };
    Give({ 1, 2, 3 });
    CHECK(!entered && Selected() == 1 && Enter() == 1);

    // Without an order the number is the place shown.
    Afresh();
    Give({ 1, 2, 3 });
    Run("SelectCharacter(3)");
    CHECK(Enter() == 3 && s_savedAtEntry == "2");
}

static void Inside() {
    Case("characters: a function that asks again, inside each state");
    Afresh();
    s_api.set_list(Told);
    bool again = false;
    const auto askAt = [&](uint32_t state) {
        again = true;
        s_inside = [&, state](const ext_character_list& list) {
            if (list.state == state && std::exchange(again, false)) {
                // What it was given holds until it returns.
                const std::string name = list.count ? list.characters[0].name : "";
                Run("GetCharacterListUpdate()");
                CHECK(Shown().empty() && (!list.count || name == list.characters[0].name));
            }
        };
    };

    askAt(EXT_CHARACTERS_ARRIVED);
    Give({ 1, 2 });
    CHECK(Is(Trace(), "open 1 close 2 open 1 selected:1/1 list:1/0 6 ") && Shown().empty());
    Receive(List(Sheets({ 1, 2 })));
    Idle();
    CHECK(Is(Trace(), "close 2 selected:1/1 list:1/2 6 ") && Shown().size() == 2);

    askAt(EXT_CHARACTERS_SHOWN);
    Give({ 1, 2 });
    CHECK(Is(Trace(), "open 1 close 2 selected:1/1 list:1/2 6 open 1 "));
    Receive(List(Sheets({ 1, 2 })));
    Idle();
    CHECK(Is(Trace(), "close 2 selected:1/1 list:1/2 6 "));

    askAt(EXT_CHARACTERS_CHANGED);
    CCharacterSelection::UpdateCharacterName(WOWGUID{ 1 }, "Other");
    CHECK(Is(Trace(), "4 open 1 list:1/0 "));
    Receive(List(Sheets({ 1, 2 })));
    Idle();
    CHECK(Is(Trace(), "close 2 selected:1/1 list:1/2 6 "));

    askAt(EXT_CHARACTERS_FAILED);
    Ask();
    Receive(List(Sheets(Many(11))));
    CHECK(Is(Trace(), "open 1 3:45 open 1 "));
    Receive(List(Sheets({ 1, 2 })));
    Idle();
    CHECK(Is(Trace(), "close 2 selected:1/1 list:1/2 6 "));

    askAt(EXT_CHARACTERS_EMPTIED);
    CCharacterSelection::ClearCharacterList();
    CHECK(Is(Trace(), "5 open 1 selected:1/1 list:1/0 "));
    Receive(List(Sheets({ 1, 2 })));
    Idle();
    CHECK(Is(Trace(), "close 2 selected:1/1 list:1/2 6 "));

    Case("characters: a script that asks again from an event of an arrival");
    s_inside = nullptr;
    Run("T_AGAIN = true");
    Give({ 1, 2 });
    CHECK(Is(Trace(), "open 1 close 2 selected:1/1 list:1/2 open 1 6 ") && Number("T_AGAIN") == -12345);
    Receive(List(Sheets({ 1, 2 })));
    Idle();
    CHECK(Is(Trace(), "close 2 selected:1/1 list:1/2 6 "));

    Case("characters: a function that always asks again");
    ClearLog();
    g_clientConnection->m_connected = 0;
    s_inside = [](const ext_character_list& list) {
        if (list.state == EXT_CHARACTERS_FAILED) {
            Run("GetCharacterListUpdate()");
        }
    };
    Ask();
    CHECK(Logged("asks for the list again and again") >= 1);
    g_clientConnection->m_connected = 1;
    CGlueMgr::m_idleState = IDLE_NONE;
    s_inside = nullptr;
    Trace();
    Give({ 1, 2 });
    CHECK(Is(Trace(), "open 1 close 2 selected:1/1 list:1/2 6 "));

    Case("characters: a function that takes itself away, sets an order, or raises");
    s_inside = [](const ext_character_list& list) {
        if (list.state == EXT_CHARACTERS_ARRIVED) {
            CHECK(s_api.set_list(nullptr) == 1 && list.count == 2 && !strcmp(list.characters[1].name, "Name2"));
        }
    };
    Give({ 1, 2 });
    CHECK(Is(Trace(), "open 1 close 2 selected:1/1 list:0 ") && Selected() == 1);

    s_api.set_list(Told);
    s_inside = [](const ext_character_list& list) {
        if (list.state == EXT_CHARACTERS_ARRIVED) {
            Order({ 2, 1 });
            CHECK(list.count == 2 && list.characters[0].guid == CCharacterSelection::s_characterList[0].m_characterInfo.guid.m_guid);
        }
    };
    Give({ 1, 2 });
    CHECK(Shown() == Guids({ 1, 2 }) && Selected() == 1);
    Give({ 1, 2 });
    CHECK(Shown() == Guids({ 2, 1 }));
    Trace();

    ClearLog();
    lua_State* L = FrameScript_GetContext();
    const int top = lua_gettop(L);
    s_inside = [L](const ext_character_list& list) {
        if (list.state != EXT_CHARACTERS_SHOWN) {
            luaL_error(L, "raised inside");
        }
    };
    Give({ 1, 2 });
    CHECK(Is(Trace(), "open 1 close 2 selected:1/2 list:1/2 6 ") && Shown() == Guids({ 2, 1 }));
    CHECK(Logged("a script error left the function of set_list") == 2 && Logged("raised inside") == 2 && lua_gettop(L) == top);

    // It runs as the code of the client, whoever asks.
    std::string secure;
    s_inside = [&](const ext_character_list&) {
        Run("T_SECURE = issecure() and 'secure' or 'tainted'");
        secure += String("T_SECURE") + " ";
    };
    Run("GetCharacterListUpdate()", "SomeAddon");
    CHECK(Is(secure, "secure "));
    s_inside = nullptr;
    Receive(List(Sheets({ 1, 2 })));
    Idle();
}

// ---- The answers. Here each event is traced with what it carries.

static const uint32_t ANSWERED[] = { EXT_ANSWER_CREATION, EXT_ANSWER_DELETION, EXT_ANSWER_CUSTOMIZATION, EXT_ANSWER_RACE, EXT_ANSWER_FACTION };

static std::function<int(const ext_character_answer&)> s_answering;

static int Answered(const ext_character_answer* answer) {
    CHECK(answer->struct_size == 32);
    s_trace += "<" + std::to_string(answer->what) + ":" + std::to_string(answer->result) + ":" + std::to_string(answer->guid) + ":" + std::to_string(answer->code) + ":" + (answer->token ? answer->token : "-") + "> ";
    return s_answering ? s_answering(*answer) : 0;
}

static std::string Told(uint32_t what, uint32_t result, int32_t code, const std::string& token = "-") {
    return "<" + std::to_string(what) + ":" + std::to_string(result) + ":" + (what == EXT_ANSWER_CREATION ? "0" : "7") + ":" + std::to_string(code) + ":" + token + "> ";
}

/// A request for the character 7, as the screens make it.
static void Request(uint32_t what) {
    CHARACTER_CREATE_INFO info = {};
    strcpy(info.name, "Other");

    switch (what) {
        case EXT_ANSWER_CREATION:
            return CGlueMgr::CreateCharacter(&info);

        case EXT_ANSWER_DELETION:
            return CGlueMgr::DeleteCharacter(WOWGUID{ 7 });

        case EXT_ANSWER_CUSTOMIZATION:
            return CGlueMgr::CustomizeCharacter(WOWGUID{ 7 }, &info);

        case EXT_ANSWER_RACE:
            return CGlueMgr::RaceChange(WOWGUID{ 7 }, &info);

        default:
            return CGlueMgr::FactionChange(WOWGUID{ 7 }, &info);
    }
}

static uint8_t Success(uint32_t what) {
    return what == EXT_ANSWER_CREATION ? 47 : what == EXT_ANSWER_DELETION ? 71 : 0;
}

/// The answer of the server arrives. That of a creation or a deletion is shown at the next update.
static void Reply(uint32_t what, uint8_t code, uint64_t guid = 7) {
    if (what <= EXT_ANSWER_DELETION) {
        Bytes bytes;
        Put<uint16_t>(bytes, what == EXT_ANSWER_CREATION ? SMSG_CHAR_CREATE : SMSG_DELETE_CHAR);
        bytes.push_back(code);
        return Receive(bytes);
    }

    CDataStore msg;
    msg.Put(code);

    if (!code) {
        msg.Put(guid);
        msg.PutString("Changed");

        // Sex, skin, face, hair style, hair colour, facial hair, race.
        for (uint8_t i = 0; i < (what == EXT_ANSWER_CUSTOMIZATION ? 6 : 7); i++) {
            msg.Put(static_cast<uint8_t>(1));
        }
    }

    msg.Finalize();
    (what == EXT_ANSWER_CUSTOMIZATION ? CGlueMgr::OnCharCustomizeResult : CGlueMgr::OnCharFactionChangeResult)(nullptr, SMSG_CHAR_CUSTOMIZE, 0, &msg);
}

static const char* Waiting(uint32_t what) {
    static const char* const WAITING[] = { "CHAR_CREATE_IN_PROGRESS", "CHAR_DELETE_IN_PROGRESS", "CHAR_CUSTOMIZE_IN_PROGRESS", "RACE_CHANGE_IN_PROGRESS", "FACTION_CHANGE_IN_PROGRESS" };
    return WAITING[what - 1];
}

static std::string Box(const std::string& button, const std::string& text) {
    return "OPEN_STATUS_DIALOG(" + button + "," + text + ") ";
}

/// The name of the text a refusal is shown with, empty when it has none, and that text.
static std::pair<std::string, std::string> Refusal(uint32_t what, int code) {
    if (what <= EXT_ANSWER_DELETION) {
        const std::string token = code ? ClientServices::GetErrorToken(code) : "RESPONSE_SUCCESS";
        return { token, token.empty() ? "(" + std::to_string(code) + ")" : token };
    }

    std::string token = what == EXT_ANSWER_CUSTOMIZATION ? "CHAR_CUSTOMIZE_FAILED" : "CHAR_FACTION_CHANGE_FAILED";

    if (code == 50) {
        token = "CHAR_CREATE_NAME_IN_USE";
    } else if (what != EXT_ANSWER_CUSTOMIZATION && code >= 61 && code <= 69) {
        static const char* const ENDS[] = { "STILL_IN_GUILD", "RACECLASS_RESTRICTED", "CHOOSE_RACE", "ARENA_LEADER", "DELETE_MAIL", "SWAP_FACTION", "RACE_ONLY", "GOLD_LIMIT", "FORCE_LOGIN" };
        token = std::string("CHAR_FACTION_CHANGE_") + ENDS[code - 61];
    }

    return { token, token };
}

/// What the client does of a success, after the update of the waiting box.
static std::string Accepted(uint32_t what) {
    switch (what) {
        case EXT_ANSWER_CREATION:
            return "CLOSE_STATUS_DIALOG() SELECT_LAST_CHARACTER() SET_GLUE_SCREEN(charselect) ";

        case EXT_ANSWER_DELETION:
            return "SELECT_FIRST_CHARACTER() " + Box("CANCEL", "CHAR_LIST_RETRIEVING");

        default:
            return "CHARACTER_LIST_UPDATE() CLOSE_STATUS_DIALOG() SET_GLUE_SCREEN(charselect) ";
    }
}

static std::string Update(uint32_t what, const std::string& text) {
    return what <= EXT_ANSWER_DELETION ? "UPDATE_STATUS_DIALOG(" + text + ") " : "";
}

/// The characters 7 and 8 are shown, and nothing is asked but `fn`.
static void Ready(int (*fn)(const ext_character_answer* answer)) {
    Afresh();
    s_answering = nullptr;
    CHECK(s_api.set_answer(fn) == 1);
    Give({ 7, 8 });
    Trace();
    TakeSent();
}

static void EveryCode() {
    Case("characters: each code of each request, without a function, with one that shows nothing, and with one that shows it");
    CHECK(Is(ClientServices::GetErrorToken(103), "CHAR_NAME_DECLENSION_DOESNT_MATCH_BASE_NAME") && Is(ClientServices::GetErrorToken(104), ""));

    for (const uint32_t what : ANSWERED) {
        for (int shows = -1; shows < 2; shows++) {
            Ready(shows < 0 ? nullptr : Answered);
            s_answering = [&](const ext_character_answer& answer) {
                // The request is over, and nothing of a success is done.
                CHECK(what == EXT_ANSWER_DELETION || CGlueMgr::m_idleState == IDLE_NONE || answer.result);
                CHECK(Shown() == Guids({ 7, 8 }) && !strcmp(CCharacterSelection::s_characterList[0].m_characterInfo.name, "Name7"));
                // A success opens nothing, whatever is said here.
                return shows;
            };

            for (int code = 0; code < 256; code++) {
                Request(what);
                CHECK(Is(Trace(), Box("CANCEL", Waiting(what))) && TakeSent().size() == 1);
                Reply(what, static_cast<uint8_t>(code));

                if (what <= EXT_ANSWER_DELETION) {
                    CHECK(Is(Trace(), ""));
                    Idle();
                }

                if (code == Success(what)) {
                    const std::string told = shows < 0 ? "" : Told(what, EXT_ANSWER_DONE, code);
                    CHECK(Is(Trace(), Update(what, what <= EXT_ANSWER_DELETION ? ClientServices::GetErrorToken(code) : "") + told + Accepted(what)));
                    const auto answering = std::exchange(s_answering, nullptr);
                    Receive(List(Sheets({ 7, 8 })));
                    CGlueMgr::m_idleState = IDLE_NONE;
                    Give({ 7, 8 });
                    Trace();
                    TakeSent();
                    s_answering = answering;
                    continue;
                }

                const auto [token, text] = Refusal(what, code);
                const std::string told = shows < 0 ? "" : "CLOSE_STATUS_DIALOG() " + Told(what, EXT_ANSWER_REFUSED, code, token.empty() ? "-" : token);
                CHECK(Is(Trace(), Update(what, text) + told + (shows > 0 ? "" : Box("OKAY", text))));
                Idle();
                CHECK(Is(Trace(), "") && CGlueMgr::m_idleState == IDLE_NONE);
            }
        }
    }
}

static void Ends() {
    for (const uint32_t what : ANSWERED) {
        const bool polled = what <= EXT_ANSWER_DELETION;
        const uint8_t success = Success(what);

        Case("characters: a request cancelled, before its answer and after");
        Ready(Answered);
        // What is said of an end without an answer counts for nothing.
        s_answering = [](const ext_character_answer&) { return 1; };
        Request(what);
        Trace();
        CGlueMgr::StatusDialogClick();
        CHECK(Is(Trace(), Told(what, EXT_ANSWER_ENDED, -1)));
        CGlueMgr::StatusDialogClick();
        Idle();
        Lose();
        CHECK(Is(Trace(), ""));

        if (polled) {
            Request(what);
            Trace();
            Reply(what, success);
            CGlueMgr::StatusDialogClick();
            CHECK(Is(Trace(), Told(what, EXT_ANSWER_ENDED, success)));
            Idle();
            CHECK(Is(Trace(), ""));
        } else {
            // The client applies the answer all the same: it is told, refused or not.
            for (const uint8_t code : { success, static_cast<uint8_t>(50) }) {
                Request(what);
                CGlueMgr::StatusDialogClick();
                Trace();
                Reply(what, code);
                CHECK(Is(Trace(), code ? "CLOSE_STATUS_DIALOG() " + Told(what, EXT_ANSWER_REFUSED, 50, "CHAR_CREATE_NAME_IN_USE") : Told(what, EXT_ANSWER_DONE, 0) + Accepted(what)));
                // Once, and an answer to nothing is told to nobody.
                Reply(what, code);
                CHECK(Is(Trace(), code ? Box("OKAY", "CHAR_CREATE_NAME_IN_USE") : Accepted(what)));
            }
        }

        Case("characters: the connection lost, before the answer and after");
        Ready(Answered);
        Request(what);
        Trace();
        Lose();
        CHECK(Is(Trace(), Told(what, EXT_ANSWER_ENDED, -1)));
        Lose();
        CHECK(Is(Trace(), ""));
        CGlueMgr::m_idleState = IDLE_NONE;
        // The answers of the connection that is gone do not come any more: the next one is that of the new request.
        Request(what);
        Trace();
        Reply(what, success);

        if (polled) {
            Lose();
            CHECK(Is(Trace(), Told(what, EXT_ANSWER_ENDED, success)));
            // The client shows what it always shows of it, and that is told no second time.
            Idle();
            CHECK(Trace().find('<') == std::string::npos);
        } else {
            CHECK(Is(Trace(), Told(what, EXT_ANSWER_DONE, 0) + Accepted(what)));
            Lose();
            CHECK(Is(Trace(), ""));
        }

        Case("characters: a request without a connection");
        Ready(Answered);
        g_clientConnection->m_connected = 0;
        Request(what);

        if (polled) {
            CHECK(Is(Trace(), Box("CANCEL", Waiting(what))) && TakeSent().empty());
            Idle();
            // No answer of the server: the stock box, whatever the function would say.
            s_answering = [](const ext_character_answer&) { return 1; };
            CHECK(Is(Trace(), "UPDATE_STATUS_DIALOG(RESPONSE_FAILED_TO_CONNECT) " + Told(what, EXT_ANSWER_ENDED, -1) + Box("OKAY", "RESPONSE_FAILED_TO_CONNECT")));
        } else {
            Trace();
            CGlueMgr::StatusDialogClick();
            CHECK(Is(Trace(), Told(what, EXT_ANSWER_ENDED, -1)));
        }

        g_clientConnection->m_connected = 1;

        Case("characters: another request in the place of one that runs");

        for (const uint32_t next : ANSWERED) {
            Ready(Answered);
            Request(what);
            Trace();
            Request(next);
            CHECK(Is(Trace(), Told(what, EXT_ANSWER_ENDED, -1) + Box("CANCEL", Waiting(next))));
            Reply(next, Success(next));

            if (next <= EXT_ANSWER_DELETION) {
                Idle();
            }

            const std::string trace = Trace();
            // Two of one kind have the same character: the answer is that of the first, and the second still runs.
            CHECK(trace.find(Told(what > 3 && next > 3 ? what : next, EXT_ANSWER_DONE, Success(next))) != std::string::npos);
            CHECK(std::ranges::count(trace, '<') == 1);
        }

        Ready(Answered);
        Request(what);
        Trace();
        Ask();
        CHECK(Trace().starts_with(Told(what, EXT_ANSWER_ENDED, -1)));
    }

    Case("characters: late answers find their own request");
    Ready(Answered);
    // The first is cancelled, and the second, of another character, waits.
    Request(EXT_ANSWER_CUSTOMIZATION);
    CGlueMgr::StatusDialogClick();
    CHARACTER_CREATE_INFO info = {};
    strcpy(info.name, "Other");
    CGlueMgr::CustomizeCharacter(WOWGUID{ 8 }, &info);
    Trace();
    Reply(EXT_ANSWER_CUSTOMIZATION, 0);
    CHECK(Trace().starts_with("<3:1:7:0:-> "));
    Reply(EXT_ANSWER_CUSTOMIZATION, 50);
    CHECK(Is(Trace(), "CLOSE_STATUS_DIALOG() <3:0:8:50:CHAR_CREATE_NAME_IN_USE> " + Box("OKAY", "CHAR_CREATE_NAME_IN_USE")));
    // The answer of a cancelled creation is not that of the deletion that runs.
    Request(EXT_ANSWER_CREATION);
    CGlueMgr::StatusDialogClick();
    Request(EXT_ANSWER_DELETION);
    Trace();
    Reply(EXT_ANSWER_CREATION, 50);
    CGlueMgr::StatusDialogClick();
    CHECK(Is(Trace(), Told(EXT_ANSWER_DELETION, EXT_ANSWER_ENDED, -1)));

    Case("characters: a request that runs while the function comes or goes");
    Ready(nullptr);
    Request(EXT_ANSWER_CREATION);
    s_api.set_answer(Answered);
    Reply(EXT_ANSWER_CREATION, 50);
    Trace();
    Idle();
    CHECK(Is(Trace(), "UPDATE_STATUS_DIALOG(CHAR_CREATE_NAME_IN_USE) " + Box("OKAY", "CHAR_CREATE_NAME_IN_USE")));

    for (const uint32_t what : ANSWERED) {
        Ready(Answered);
        Request(what);
        s_api.set_answer(nullptr);
        s_api.set_answer(Answered);
        Trace();
        Reply(what, 50);
        Idle();
        CHECK(Is(Trace(), Update(what, "CHAR_CREATE_NAME_IN_USE") + Box("OKAY", "CHAR_CREATE_NAME_IN_USE")));
    }

    Case("characters: a new name is not told");
    Ready(Answered);
    CGlueMgr::m_idleState = IDLE_7;
    CGlueMgr::StatusDialogClick();
    CHECK(Is(Trace(), ""));
}

static void InsideAnAnswer() {
    Case("characters: nothing starts inside the function of set_answer");

    for (const uint32_t what : ANSWERED) {
        for (const uint8_t code : { Success(what), static_cast<uint8_t>(50) }) {
            Ready(Answered);
            ClearLog();
            size_t sent = 0;
            std::string events;
            s_answering = [&](const ext_character_answer&) {
                TakeSent();
                Trace();

                for (const uint32_t other : ANSWERED) {
                    Request(other);
                }

                const char* names[5] = { "One", "Two", "Three", "Four", "Five" };
                CGlueMgr::RenameCharacter(WOWGUID{ 7 }, "Renamed");
                CGlueMgr::DeclineCharacter(WOWGUID{ 8 }, names);
                CHECK(!Enter());
                sent = TakeSent().size();
                events = Trace();
                return 1;
            };
            Request(what);
            Reply(what, code);
            Idle();
            CHECK(!sent && Is(events, "") && Logged("a request started inside the function of set_answer is not made") == 8);
            // What the client does next is as ever, and the next request too.
            CHECK(Is(Trace(), code == Success(what) ? Accepted(what) : ""));
            s_answering = nullptr;
            Give({ 7, 8 });
            Trace();
            Request(what);
            Reply(what, 50);
            Idle();
            CHECK(Trace().find(Told(what, EXT_ANSWER_REFUSED, 50, "CHAR_CREATE_NAME_IN_USE")) != std::string::npos);
        }
    }

    Case("characters: a function that asks for the list, takes itself away, or raises");
    Ready(Answered);
    s_answering = [](const ext_character_answer&) {
        CGlueMgr::GetCharacterList();
        return 1;
    };
    Request(EXT_ANSWER_CREATION);
    Reply(EXT_ANSWER_CREATION, 50);
    Trace();
    Idle();
    CHECK(Trace().ends_with(Box("CANCEL", "CHAR_LIST_RETRIEVING")) && CGlueMgr::m_idleState == IDLE_CHARACTER_LIST);
    Receive(List(Sheets({ 7 })));
    Idle();
    CHECK(Shown() == Guids({ 7 }));

    Ready(Answered);
    ClearLog();
    s_answering = [](const ext_character_answer& answer) {
        CHECK(s_api.set_answer(nullptr) == 1);
        // Still inside.
        Request(EXT_ANSWER_CREATION);
        CHECK(!strcmp(answer.token, "CHAR_CREATE_NAME_IN_USE"));
        return 1;
    };
    Request(EXT_ANSWER_CREATION);
    Reply(EXT_ANSWER_CREATION, 50);
    Idle();
    CHECK(Logged("inside the function of set_answer") == 1 && !ExtensionTables::g_characterAnswer);
    Trace();
    Request(EXT_ANSWER_CREATION);
    Reply(EXT_ANSWER_CREATION, 50);
    Idle();
    CHECK(Is(Trace(), Box("CANCEL", Waiting(EXT_ANSWER_CREATION)) + Update(EXT_ANSWER_CREATION, "CHAR_CREATE_NAME_IN_USE") + Box("OKAY", "CHAR_CREATE_NAME_IN_USE")));

    ClearLog();
    lua_State* L = FrameScript_GetContext();
    const int top = lua_gettop(L);

    for (const uint32_t what : ANSWERED) {
        for (const uint8_t code : { Success(what), static_cast<uint8_t>(50) }) {
            Ready(Answered);
            s_answering = [L](const ext_character_answer&) { return luaL_error(L, "raised inside"); };
            Request(what);
            Trace();
            Reply(what, code);

            if (what <= EXT_ANSWER_DELETION) {
                Idle();
            }

            CHECK(Trace().ends_with(code == Success(what) ? Accepted(what) : Box("OKAY", "CHAR_CREATE_NAME_IN_USE")));
        }
    }

    CHECK(Logged("a script error left the function of set_answer") == 1 && lua_gettop(L) == top);

    Case("characters: the answer runs as the code of the client");
    Ready(Answered);
    std::string secure;
    s_answering = [&](const ext_character_answer&) {
        Run("T_SECURE = issecure() and 'secure' or 'tainted'");
        secure += String("T_SECURE") + " ";
        return 0;
    };
    Request(EXT_ANSWER_DELETION);
    Run("GetCharacterListUpdate()", "SomeAddon");
    CHECK(Is(secure, "secure "));
    s_answering = nullptr;
}

// ---- The look and the name of a new character

/// The creation message the client sent, whole.
static Bytes TakeCreation() {
    Bytes bytes;
    auto* held = g_clientConnection->m_heldMessages.Head();

    if (held) {
        CDataStore& msg = held->m_msg;
        bytes.resize(msg.m_size);

        for (uint8_t& byte : bytes) {
            msg.Get(byte);
        }
    }

    g_clientConnection->m_heldMessages.Clear();
    return bytes;
}

static Bytes Creation(const std::array<uint8_t, 5>& look) {
    Bytes bytes;
    Put<uint32_t>(bytes, CMSG_CHAR_CREATE);

    for (const char letter : { 'O', 't', 'h', 'e', 'r', '\0' }) {
        bytes.push_back(static_cast<uint8_t>(letter));
    }

    bytes.insert(bytes.end(), { 1, 2, 1 });
    bytes.insert(bytes.end(), look.begin(), look.end());
    bytes.push_back(9);
    return bytes;
}

static Bytes Create() {
    CHARACTER_CREATE_INFO info = { "Other", 1, 2, 1, 11, 12, 13, 14, 15, 9 };
    CGlueMgr::CreateCharacter(&info);
    return TakeCreation();
}

static void LookFromNet() {
    const uint8_t look[5] = { 31, 32, 33, 34, 35 };
    CHECK(s_api.set_creation_look(look, 0x1F) == 1);
}

static void Look() {
    Case("characters: the look of a new character");
    Ready(nullptr);
    const std::array<uint8_t, 5> stock = { 11, 12, 13, 14, 15 };
    const std::array<uint8_t, 5> own = { 21, 0, 255, 24, 25 };
    CHECK(Create() == Creation(stock) && Creation(stock).size() == 19);

    for (uint32_t mask = 0; mask < 32; mask++) {
        std::array<uint8_t, 5> look = own;
        CHECK(s_api.set_creation_look(look.data(), mask) == 1);
        // The bytes are copied.
        look.fill(99);
        std::array<uint8_t, 5> expected = stock;

        for (uint32_t i = 0; i < 5; i++) {
            if (mask >> i & 1) {
                expected[i] = own[i];
            }
        }

        CHECK(Create() == Creation(expected));
    }

    // It stays after a refusal, and after a success.
    for (const uint8_t code : { 50, 47 }) {
        Reply(EXT_ANSWER_CREATION, code);
        Idle();
        CHECK(Create() == Creation(own));
    }

    // A refused look changes nothing.
    CHECK(!s_api.set_creation_look(nullptr, 1) && !s_api.set_creation_look(stock.data(), 32) && !s_api.set_creation_look(stock.data(), UINT32_MAX));
    CHECK(Create() == Creation(own));
    // A customization keeps the look the player chose.
    TakeSent();
    CHARACTER_CREATE_INFO info = { "Other", 1, 2, 1, 11, 12, 13, 14, 15, 9 };
    CGlueMgr::CustomizeCharacter(WOWGUID{ 7 }, &info);
    const Bytes custom = TakeCreation();
    CHECK(custom.size() == 24 && Bytes(custom.end() - 5, custom.end()) == Bytes({ 11, 14, 13, 15, 12 }));
    CHECK(s_api.set_creation_look(nullptr, 0) == 1 && Create() == Creation(stock));

    ExtensionTables::g_net.set_character_create(LookFromNet);
    CHECK(Create() == Creation({ 31, 32, 33, 34, 35 }));
    ExtensionTables::g_net.set_character_create(nullptr);
    CHECK(Create() == Creation({ 31, 32, 33, 34, 35 }));
    ExtensionTables::CharactersForget();
    CHECK(Create() == Creation(stock));
    ExtensionTables::Publish();
    CGlueMgr::m_idleState = IDLE_NONE;
}

static void NameOf() {
    Case("characters: the check of a name");
    Ready(nullptr);
    ValidateNameDestroy();
    uint32_t code = 7;
    const char* token = "none";
    CHECK(!s_api.check_name("Thrall", &code, &token) && code == 7 && !strcmp(token, "none"));
    ValidateNameInitialize(1 << s_locale, 0);
    CHECK(!s_api.check_name(nullptr, &code, &token) && code == 7 && !strcmp(token, "none"));

    const std::pair<std::string, std::string> names[] = {
        { "Thrall", "CHAR_NAME_SUCCESS" },
        { "", "CHAR_NAME_NO_NAME" },
        { "A", "CHAR_NAME_TOO_SHORT" },
        { "Thrall12", "CHAR_NAME_INVALID_CHARACTER" },
        { "Thr all", "CHAR_NAME_INVALID_CHARACTER" },
        { "Thrrrall", "CHAR_NAME_THREE_CONSECUTIVE" },
        { "Abcdefghijklm", "CHAR_NAME_TOO_LONG" },
    };

    for (const auto& [name, expected] : names) {
        CHECK(s_api.check_name(name.c_str(), &code, &token) == 1);
        CHECK(Is(token, expected) && Is(ClientServices::GetErrorToken(static_cast<int32_t>(code)), expected));
        CHECK(static_cast<int32_t>(code) == ClientServices::CharacterValidateName(name.c_str()) && (code == 87) == (name == "Thrall"));
    }

    for (const size_t length : { 48u, 1023u, 1024u, 1025u, 5000u, 100000u }) {
        CHECK(s_api.check_name(std::string(length, 'a').c_str(), &code, &token) == 1 && code != 87 && *token);
        CHECK(s_api.check_name(std::string(length, '\xC3').c_str(), &code, &token) == 1 && code != 87 && *token);
    }

    Case("characters: a name that ends inside a letter, at the end of the memory");
    {
        SYSTEM_INFO system = {};
        GetSystemInfo(&system);
        const size_t page = system.dwPageSize;
        char* const memory = static_cast<char*>(VirtualAlloc(nullptr, page * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        DWORD before = 0;
        CHECK(memory && VirtualProtect(memory + page, page, PAGE_NOACCESS, &before));

        for (const char* end : { "\xC2", "\xD0", "\xE4", "\xE4\xB8", "\xF0", "\xF0\x9F", "\xF0\x9F\x98", "\xF8", "\xFC\x80", "\xFF" }) {
            for (const char* start : { "", "Thrall" }) {
                const std::string name = std::string(start) + end;
                char* const place = memory + page - name.size() - 1;
                memcpy(place, name.c_str(), name.size() + 1);
                CHECK(s_api.check_name(place, &code, &token) == 1 && code == 92 && Is(token, "CHAR_NAME_INVALID_CHARACTER"));
            }
        }

        // Whole letters, as the client says it.
        for (const char* name : { "Thr\xC3\xA5ll", "\xE4\xB8\xAD\xE6\x96\x87", "Thrall\xF0\x9F\x98\x80" }) {
            char* const place = memory + page - strlen(name) - 1;
            memcpy(place, name, strlen(name) + 1);
            CHECK(s_api.check_name(place, &code, &token) == 1 && static_cast<int32_t>(code) == ClientServices::CharacterValidateName(place));
        }

        VirtualFree(memory, 0, MEM_RELEASE);
    }

    CHECK(s_api.check_name("Thrall", nullptr, nullptr) == 1);
    CHECK(TakeSent().empty() && Is(Trace(), ""));
}

// ---- Entering the world and declined names, in the place of a request that runs

static void AskForList(uint32_t result) {
    s_answering = [result](const ext_character_answer& answer) {
        if (answer.result == result) {
            Run("GetCharacterListUpdate()");
        }

        return 0;
    };
}

static void PlaceTaken() {
    Case("characters: entering the world ends a request only when it goes on");
    const std::string ended = Told(EXT_ANSWER_CREATION, EXT_ANSWER_ENDED, -1);
    Ready(Answered);
    CHARACTER_INFO& info = CCharacterSelection::s_characterList[0].m_characterInfo;
    Request(EXT_ANSWER_CREATION);
    Trace();
    g_clientConnection->m_connected = 0;
    CHECK(!Enter());
    g_clientConnection->m_connected = 1;

    for (const uint32_t flags : { CharEnumFlags::CHARACTER_LOCKED_FOR_TRANSFER, CharEnumFlags::CHARACTER_FLAG_LOCKED_BY_BILLING, CharEnumFlags::CHARACTER_FLAG_RENAME }) {
        info.flags = flags;
        CHECK(!Enter());
    }

    info.flags = 0;
    info.raceID = 200;
    CHECK(!Enter());
    info.raceID = 1;
    CCharacterSelection::s_selectionIndex = 5;
    CHECK(!Enter());
    CCharacterSelection::s_selectionIndex = 0;
    CHECK(Trace().find('<') == std::string::npos);
    CHECK(Enter() == 7 && Is(Trace(), ended));

    // The function asks for the list: the entry is not made, and the list arrives.
    Request(EXT_ANSWER_CREATION);
    AskForList(EXT_ANSWER_ENDED);
    CHECK(!Enter() && CGlueMgr::m_idleState == IDLE_CHARACTER_LIST);
    Receive(List(Sheets({ 7, 8 })));
    Idle();
    CHECK(Shown() == Guids({ 7, 8 }));

    Case("characters: declined names end a request only when they go on");
    Ready(Answered);
    // The client declines names of the selected character only for another GUID.
    const WOW_LOCALE locale = std::exchange(s_locale, LOCALE_ru_RU);
    const char* const anna = "\xD0\x90\xD0\xBD\xD0\xBD\xD0\xB0";
    const char* names[5] = { anna, anna, anna, anna, anna };
    strcpy(CCharacterSelection::s_characterList[0].m_characterInfo.name, anna);
    Request(EXT_ANSWER_CREATION);
    Trace();
    TakeSent();
    CHECK(CGlueMgr::DeclineCharacter(WOWGUID{ 7 }, names));
    names[4] = "";
    CHECK(CGlueMgr::DeclineCharacter(WOWGUID{ 8 }, names));
    names[4] = "Other";
    CHECK(!CGlueMgr::DeclineCharacter(WOWGUID{ 8 }, names));
    CHECK(Is(Trace(), "") && TakeSent().empty());
    names[4] = anna;
    CHECK(CGlueMgr::DeclineCharacter(WOWGUID{ 8 }, names));
    CHECK(Trace().starts_with(ended) && TakeSent().size() == 1 && CGlueMgr::m_idleState == IDLE_8);

    Request(EXT_ANSWER_CREATION);
    TakeSent();
    AskForList(EXT_ANSWER_ENDED);
    CHECK(CGlueMgr::DeclineCharacter(WOWGUID{ 8 }, names));
    const std::vector<Sent> sent = TakeSent();
    CHECK(sent.size() == 1 && sent[0].message == CMSG_ENUM_CHARACTERS && CGlueMgr::m_idleState == IDLE_CHARACTER_LIST);
    s_locale = locale;

    Case("characters: the list asked for at an end is not forgotten");

    for (const uint32_t what : { EXT_ANSWER_CREATION, EXT_ANSWER_DELETION }) {
        Ready(Answered);
        g_clientConnection->m_connected = 0;
        Request(what);
        g_clientConnection->m_connected = 1;
        AskForList(EXT_ANSWER_ENDED);
        Idle();
        CHECK(CGlueMgr::m_idleState == IDLE_CHARACTER_LIST);
        Receive(List(Sheets({ 9 })));
        Idle();
        CHECK(Shown() == Guids({ 9 }) && CGlueMgr::m_idleState == IDLE_NONE);
    }

    Case("characters: nothing starts inside the function, after an end told inside it");
    Ready(Answered);
    ClearLog();
    Request(EXT_ANSWER_CUSTOMIZATION);
    CGlueMgr::StatusDialogClick();
    Request(EXT_ANSWER_CREATION);
    Trace();
    TakeSent();
    s_answering = [](const ext_character_answer& answer) {
        if (answer.result == EXT_ANSWER_REFUSED) {
            CGlueMgr::GetCharacterList();
            Request(EXT_ANSWER_DELETION);
            // Without a function either, until it returns.
            CHECK(s_api.set_answer(nullptr) == 1);
            Request(EXT_ANSWER_DELETION);
            CHECK(s_api.set_answer(Answered) == 1);
        }

        return 1;
    };
    Reply(EXT_ANSWER_CUSTOMIZATION, 50);
    CHECK(Is(Trace(), "CLOSE_STATUS_DIALOG() " + Told(EXT_ANSWER_CUSTOMIZATION, EXT_ANSWER_REFUSED, 50, "CHAR_CREATE_NAME_IN_USE") + ended + Box("CANCEL", "CHAR_LIST_RETRIEVING")));
    CHECK(TakeSent().size() == 1 && Logged("inside the function of set_answer is not made") == 2);
    s_answering = nullptr;
    Request(EXT_ANSWER_CREATION);
    CHECK(TakeSent().size() == 1);
}

/// The client gives its new world to the device first: the test stops it there.
struct StoppingDevice : SilentDevice {
    void MasterEnableSet(EGxMasterEnables, BOOL) override {
        throw Entered();
    }
};

static void LateInTheWorld() {
    Case("characters: the answers that come late in the world are not those of the next requests");
    Ready(Answered);
    CGxDevice* const found = g_theGxDevicePtr;
    StoppingDevice device;
    g_theGxDevicePtr = &device;
    LoadingScreenEnable(0, true);
    CHECK(LoadingScreenDrawing());
    Request(EXT_ANSWER_CUSTOMIZATION);
    CGlueMgr::StatusDialogClick();
    CGlueMgr::m_characterInfo = &CCharacterSelection::s_characterList[0].m_characterInfo;
    CGlueMgr::m_idleState = IDLE_ENTER_WORLD;
    bool entered = false;

    try {
        Idle();
    } catch (const Entered&) {
        entered = true;
    }

    CHECK(entered && CGlueMgr::m_suspended);
    LoadingScreenDisable();
    g_theGxDevicePtr = found;
    CGlueMgr::m_suspended = 0;
    CGlueMgr::m_idleState = IDLE_NONE;
    Trace();
    // Back from the world, for another character.
    CHARACTER_CREATE_INFO info = {};
    strcpy(info.name, "Other");
    CGlueMgr::CustomizeCharacter(WOWGUID{ 8 }, &info);
    Trace();
    Reply(EXT_ANSWER_CUSTOMIZATION, 50);
    // Suspend gives back references of its script context, which here is that of all the cases: whether the events of the scripts still
    // come depends on the cases before.
    const std::string trace = Trace();
    CHECK(trace.find("<3:0:8:50:CHAR_CREATE_NAME_IN_USE> ") != std::string::npos && std::ranges::count(trace, '<') == 1);
}

static void Answers() {
    // Every text is its own name.
    for (int32_t code = 1; code < 104; code++) {
        const std::string token = ClientServices::GetErrorToken(code);
        Run(token + " = '" + token + "'");
    }

    Run("for _, name in ipairs({ 'RESPONSE_SUCCESS', 'CHAR_LIST_RETRIEVING', 'CHAR_CUSTOMIZE_IN_PROGRESS', 'RACE_CHANGE_IN_PROGRESS', 'FACTION_CHANGE_IN_PROGRESS', 'CHAR_CUSTOMIZE_FAILED' }) do _G[name] = name end\n"
        "for _, name in ipairs({ 'FAILED', 'STILL_IN_GUILD', 'RACECLASS_RESTRICTED', 'CHOOSE_RACE', 'ARENA_LEADER', 'DELETE_MAIL', 'SWAP_FACTION', 'RACE_ONLY', 'GOLD_LIMIT', 'FORCE_LOGIN' }) do\n"
        "  _G['CHAR_FACTION_CHANGE_' .. name] = 'CHAR_FACTION_CHANGE_' .. name\n"
        "end\n"
        "T_FULL = true");
    EveryCode();
    Ends();
    InsideAnAnswer();
    Look();
    NameOf();
    PlaceTaken();
    s_answering = nullptr;
    Run("T_FULL = nil");
}

static void Left() {
    Case("characters: from another thread nothing, and all is put back when the DLL goes");
    Afresh();
    s_api.set_list(Told);
    int answers = 0;
    std::thread([&] {
        const uint64_t guid = 2;
        const uint8_t look[5] = {};
        answers += s_api.set_list(nullptr) + s_api.set_order(&guid, 1) + s_api.set_limit(20);
        answers += s_api.set_answer(Answered) + s_api.set_creation_look(look, 1) + s_api.check_name("Thrall", nullptr, nullptr);
    }).join();
    CHECK(!answers && ExtensionTables::g_characterList && !ExtensionTables::g_characterAnswer && !ExtensionTables::g_creationLook && !CharacterOrder::g_used && RealmConnection::s_characterLimit == 10);

    Give({ 1, 2 });
    Order({ 2, 1 });
    s_api.set_limit(255);
    Give(Many(20));
    CHECK(Shown().size() == 20 && Shown()[0] == 2);
    const uint8_t look[5] = {};
    CHECK(s_api.set_answer(Answered) == 1 && s_api.set_creation_look(look, 1) == 1 && s_api.check_name("Thrall", nullptr, nullptr) == 1);
    // One that runs, and one the server has not answered.
    Request(EXT_ANSWER_CUSTOMIZATION);
    CGlueMgr::StatusDialogClick();
    Request(EXT_ANSWER_CREATION);
    Trace();
    ExtensionTables::CharactersForget();
    CHECK(!ExtensionTables::g_characterAnswer && !ExtensionTables::g_creationLook);
    CHECK(!s_api.set_answer(Answered) && !s_api.set_creation_look(look, 1) && !s_api.check_name("Thrall", nullptr, nullptr));
    ExtensionTables::Publish();
    s_api.set_answer(Answered);
    Reply(EXT_ANSWER_CREATION, 50);
    Idle();
    CHECK(Is(Trace(), "open "));
    ExtensionTables::CharactersForget();
    CHECK(!ExtensionTables::g_characterAnswer);
    CHECK(!ExtensionTables::g_characterList && !CharacterOrder::g_used && RealmConnection::s_characterLimit == 10);
    const uint64_t guid = 2;
    CHECK(!s_api.set_list(Told) && !s_api.set_order(&guid, 1) && !s_api.set_limit(20));
    CHECK(!ExtensionTables::g_characterList && !CharacterOrder::g_used && RealmConnection::s_characterLimit == 10);
    Give({ 1, 2, 3 });
    CHECK(Is(Trace(), "open close selected:1/2 list:0 ") && Shown() == Guids({ 1, 2, 3 }));
    Give(Many(11));
    CHECK(Shown().empty());
}

static void PetSizes() {
    Case("characters: the size of the pet beside the selected one");
    const CreatureDisplayRow display = { .modelScale = 0.5f };
    CreatureModelRow model = { .modelScale = 3.0f };
    CreatureFamilyRec grows = {};
    grows.m_minScale = 0.5f;
    grows.m_minScaleLevel = 1;
    grows.m_maxScale = 1.0f;
    grows.m_maxScaleLevel = 61;
    const CreatureFamilyRec without = {};
    const auto is = [&](const CreatureFamilyRec* family, int32_t level, float wanted) {
        const float scale = CCharacterSelection::PetScale(display, model, family, level);
        return std::abs(scale - wanted) < 0.0001f;
    };
    // A row of a 3.3.5 file, whose column does not exist.
    CHECK(is(nullptr, 80, 1.5f) && is(&grows, 0, 0.5f) && is(&grows, 1, 0.5f) && is(&grows, 31, 0.75f) && is(&grows, 80, 1.0f));
    CHECK(is(&without, 0, 1.5f) && is(&without, 80, 1.5f));
    model.tamedPetScale = 0.25f;
    CHECK(is(nullptr, 80, 0.375f) && is(&grows, 31, 0.1875f) && is(&grows, 80, 0.25f) && is(&without, 80, 0.375f));

    // What a damaged or an empty row says is no size.
    for (const float wrong : { 0.0f, -1.0f, 100.5f, std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN() }) {
        model.tamedPetScale = wrong;
        CHECK(is(nullptr, 80, 1.5f) && is(&grows, 80, 1.0f));
    }
}

void CharactersCases() {
    PetSizes();
    ExtensionTables::Publish();
    PropInitialize();
    FrameScript_Flush();
    CharSelectRegisterScriptFunctions();
    FrameScript_RegisterFunction("Trace", ScriptTrace);
    GlueScriptEventsInitialize();
    FrameScript_CreateEvents(g_glueScriptEvents, NUM_GLUE_SCRIPT_EVENTS);

    FillOne(g_chrRacesDB, ChrRacesRec{}, 1);
    FillOne(g_chrClassesDB, ChrClassesRec{}, 2);
    CVar* const savedVar = g_lastCharacterIndexVar;
    g_lastCharacterIndexVar = CVar::Register("lastCharacterIndex", "", CVAR_FLAGS::CVAR_NONE, "0", nullptr, CATEGORY_GAME, false, nullptr, false);

    ClientServices::Initialize();
    ClientConnection& connection = *g_clientConnection;
    connection.m_netState = NS_CONNECTED;
    connection.m_connected = 1;
    connection.m_suspended = true;
    ClientServices::m_selectRealmInfoValid = true;

    {
        lua_State* L = FrameScript_GetContext();
        EventFrame frame;
        lua_newtable(L);
        frame.m_meta = luaL_ref(L, LUA_REGISTRYINDEX);
        Run("local names = { OPEN_STATUS_DIALOG = 'open', CLOSE_STATUS_DIALOG = 'close', UPDATE_SELECTED_CHARACTER = 'selected', CHARACTER_LIST_UPDATE = 'list' }\n"
            "function T_ONEVENT(self, event, ...)\n"
            "  if T_FULL then\n"
            "    local said = event .. '('\n"
            "    for i = 1, select('#', ...) do said = said .. (i > 1 and ',' or '') .. tostring((select(i, ...))) end\n"
            "    return Trace(said .. ')')\n"
            "  end\n"
            "  if not names[event] then return end\n"
            "  local text = names[event]\n"
            "  if text == 'selected' or text == 'list' then text = text .. ':' .. select('#', ...) end\n"
            "  if (text == 'selected:1' or text == 'list:1') then text = text .. '/' .. tostring((...)) end\n"
            "  Trace(text)\n"
            "  if T_AGAIN and names[event] == 'list' then T_AGAIN = nil GetCharacterListUpdate() end\n"
            "end");
        lua_getglobal(L, "T_ONEVENT");
        frame.m_onEvent.m_luaRef = luaL_ref(L, LUA_REGISTRYINDEX);

        for (const char* name : { "OPEN_STATUS_DIALOG", "CLOSE_STATUS_DIALOG", "UPDATE_SELECTED_CHARACTER", "CHARACTER_LIST_UPDATE", "UPDATE_STATUS_DIALOG", "SELECT_FIRST_CHARACTER", "SELECT_LAST_CHARACTER", "SET_GLUE_SCREEN" }) {
            CHECK(frame.RegisterScriptEvent(name) == 1);
        }

        Untouched();
        States();
        Contents();
        Limit();
        Orders();
        Chosen();
        Inside();
        Answers();
        Left();
        ExtensionTables::Publish();
        Run("T_FULL = true");
        LateInTheWorld();
        ValidateNameDestroy();
        Afresh();
        frame.UnregisterAllScriptEvents();
    }

    CHECK(Number("ERRS") == -12345);
    ExtensionTables::CharactersForget();
    connection.m_netState = NS_INITIALIZED;
    connection.m_connected = 0;
    ClientServices::Destroy();
    ClientServices::s_currentConnection = nullptr;
    CCharacterSelection::s_characterList.SetCount(0);
    CGlueMgr::m_characterInfo = nullptr;
    g_lastCharacterIndexVar = savedVar;
    g_chrRacesDB.m_read.rows.clear();
    g_chrRacesDB.m_index.Build({});
    g_chrClassesDB.m_read.rows.clear();
    g_chrClassesDB.m_index.Build({});
    FrameScript_Flush();
}
