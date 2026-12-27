// The table "characters" over the connection and the login screens of the client. The connection has no server: what the
// client sends is held, and the answers are messages made here. The characters have no model.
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
#include "game/data/dbc/DBClient.h"
#include "game/data/records/ChrClassesRec.h"
#include "game/data/records/ChrRacesRec.h"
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

static void Left() {
    Case("characters: from another thread nothing, and all is put back when the DLL goes");
    Afresh();
    s_api.set_list(Told);
    int answers = 0;
    std::thread([&] {
        const uint64_t guid = 2;
        answers += s_api.set_list(nullptr) + s_api.set_order(&guid, 1) + s_api.set_limit(20);
    }).join();
    CHECK(!answers && ExtensionTables::g_characterList && !CharacterOrder::g_used && RealmConnection::s_characterLimit == 10);

    Give({ 1, 2 });
    Order({ 2, 1 });
    s_api.set_limit(255);
    Give(Many(20));
    CHECK(Shown().size() == 20 && Shown()[0] == 2);
    Trace();
    ExtensionTables::CharactersForget();
    CHECK(!ExtensionTables::g_characterList && !CharacterOrder::g_used && RealmConnection::s_characterLimit == 10);
    const uint64_t guid = 2;
    CHECK(!s_api.set_list(Told) && !s_api.set_order(&guid, 1) && !s_api.set_limit(20));
    CHECK(!ExtensionTables::g_characterList && !CharacterOrder::g_used && RealmConnection::s_characterLimit == 10);
    Give({ 1, 2, 3 });
    CHECK(Is(Trace(), "open close selected:1/2 list:0 ") && Shown() == Guids({ 1, 2, 3 }));
    Give(Many(11));
    CHECK(Shown().empty());
}

void CharactersCases() {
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
            "  local text = names[event]\n"
            "  if text == 'selected' or text == 'list' then text = text .. ':' .. select('#', ...) end\n"
            "  if (text == 'selected:1' or text == 'list:1') then text = text .. '/' .. tostring((...)) end\n"
            "  Trace(text)\n"
            "  if T_AGAIN and names[event] == 'list' then T_AGAIN = nil GetCharacterListUpdate() end\n"
            "end");
        lua_getglobal(L, "T_ONEVENT");
        frame.m_onEvent.m_luaRef = luaL_ref(L, LUA_REGISTRYINDEX);

        for (const char* name : { "OPEN_STATUS_DIALOG", "CLOSE_STATUS_DIALOG", "UPDATE_SELECTED_CHARACTER", "CHARACTER_LIST_UPDATE" }) {
            CHECK(frame.RegisterScriptEvent(name) == 1);
        }

        Untouched();
        States();
        Contents();
        Limit();
        Orders();
        Chosen();
        Inside();
        Left();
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
