#include "tools/scripted-world/ScriptedWorld.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>
#include "engine/models/M2Model.h"
#include "game/data/Tables.h"
#include "game/data/cache/DBCacheInstances.h"
#include "game/data/cache/VolatileItems.h"
#include "game/data/dbc/DBClient.h"
#include "game/data/records/CurrencyTypesRec.h"
#include "game/data/records/ItemDisplayInfoRec.h"
#include "game/data/records/ItemRec.h"
#include "game/data/records/SpellItemEnchantmentRec.h"
#include "game/entities/appearance/CharacterComponent.h"
#include "game/entities/items/Items.h"
#include "game/entities/units/Unit.h"
#include "game/entities/units/UnitAppearance.h"
#include "game/entities/units/UnitState.h"
#include "game/extensions/Common.h"
#include "game/extensions/Tables.h"
#include "game/network/Types.h"
#include "game/ui/character/CurrencyTypes.h"
#include "game/ui/inventory/ItemSocketInfo.h"
#include "tools/scripted-world/Fields.h"
#include "tools/scripted-world/HeldLooks.h"

// Scene "item-answers": the table "items" of the extensions with a character in the world. What is told of each answer, with
// the bytes the client does not read; which records go to the cache file and come from it; the records a refusal takes away,
// when, and what still uses them or shows their texts; and the line under the name in the tooltips.

static const float PLACE[4] = { -8833.38f, 628.63f, 94.01f, 0.6f };

// None of them is in Item.dbc. Those from FIRST_VOLATILE on are the ones the server makes and takes back.
enum : uint32_t {
    MARKED_SWORD = 920001,
    MEMORY_SWORD,
    PLAIN_SWORD,
    CUT_SWORD,
    UNKNOWN_ITEM,
    FIRST_VOLATILE = 920100,
    MADE_SWORD = FIRST_VOLATILE,
    MADE_CHEST,
    MADE_GIFT,
    WORN_SWORD,
    WORN_SHIELD,
    LAST_VOLATILE = 920199,
};

// The places of the character, as its fields count them from the head. The backpack begins at 23.
enum : uint16_t { SLOT_CHEST = 4, SLOT_PACK_10 = 32, SLOT_PACK_11 = 33, SLOT_PACK_12 = 34 };
enum : uint32_t { LOW_GIFT = 600, LOW_CHEST = 601, LOW_TWIN = 602 };

// Longer than any record waits once nothing keeps it.
static const uint32_t LONG_ENOUGH = 700;

static const ext_items_api& s_api = ExtensionTables::g_items;

static Thing s_wearer;

// ---- What the extension is told

struct Told {
    uint32_t id;
    uint32_t what;
    uint32_t flags;
    std::vector<uint8_t> tail;
    bool hasTail;
    std::string name;
    uint32_t waitersTold;
};

static std::vector<Told> s_told;
static uint32_t s_waitersTold;
static uint32_t s_cancelledTold;
static uint32_t s_othersTold;

static void OnCancelled(int32_t, const WOWGUID&, void*, bool) {
    s_cancelledTold++;
}

static void OnOther(int32_t, const WOWGUID&, void*, bool) {
    s_othersTold++;
}

static const ItemStats_C* Record(uint32_t entry) {
    return g_itemDBCache.GetRecord(static_cast<int32_t>(entry), WOWGUID(), nullptr, nullptr, false);
}

static int OnAnswer(uint32_t id, uint32_t what, uint32_t flags, const uint8_t* tail, uint32_t size) {
    const ItemStats_C* record = Record(id);
    s_told.push_back({ id, what, flags, tail ? std::vector<uint8_t>(tail, tail + size) : std::vector<uint8_t>(), tail != nullptr, record && record->m_name[0] ? record->m_name[0] : "", s_waitersTold });
    g_itemDBCache.CancelCallback(static_cast<int32_t>(id), OnCancelled, nullptr);
    return id == MEMORY_SWORD;
}

static void OnRecord(int32_t, const WOWGUID&, void*, bool) {
    s_waitersTold++;
}

static void CheckTold(size_t index, uint32_t id, uint32_t what, const std::vector<uint8_t>& tail) {
    if (index >= s_told.size()) {
        Check(false, "%u answers were told, one more is wanted", static_cast<uint32_t>(s_told.size()));
        return;
    }

    const Told& told = s_told[index];
    const uint32_t flags = what == EXT_ITEM_ANSWERED ? g_server.items[id].flags : 0;
    Check(told.id == id && told.what == what && told.flags == flags, "told: item %u, %u, flags %X", told.id, told.what, told.flags);
    Check(told.tail == tail && told.hasTail == !tail.empty(), "item %u: %u bytes the client did not read, %u wanted", id, static_cast<uint32_t>(told.tail.size()), static_cast<uint32_t>(tail.size()));
}

// ---- What the server says

static const std::vector<uint8_t> MARKS = { 7, 0, 0, 0 };

static void Tell(uint32_t entry, const std::vector<uint8_t>& tail = {}) {
    Out out;
    PutItemAnswer(out, entry);
    out.Raw(tail.data(), tail.size());
    out.Send(SMSG_ITEM_QUERY_SINGLE_RESPONSE);
}

static void Refuse(uint32_t entry) {
    Out().U32(entry | 0x80000000).Send(SMSG_ITEM_QUERY_SINGLE_RESPONSE);
}

/// An item of its own with the looks of the nth of the list that has this inventory type.
static ItemTemplate& Describe(uint32_t entry, uint32_t inventoryType, uint32_t nth, const char* name) {
    const uint32_t stock = ItemEntryFor(inventoryType, nth, name);
    Check(stock != 0 && !g_itemDB.GetRecord(entry), "%s has looks, and no row in the list", name);
    ItemTemplate& item = g_server.items[entry];
    item = g_server.items[stock];
    item.requiredLevel = 0;
    return item;
}

static void MakeRecords() {
    Describe(MARKED_SWORD, INVTYPE_WEAPON, 41, "Marked Sword").flags = ITEM_STATIC_FLAGS::ITEM_FLAG_HEROIC_TOOLTIP;
    g_server.items[MARKED_SWORD].bonding = ITEM_BINDING_ON_EQUIP;
    g_server.items[MARKED_SWORD].description = "It was marked.";
    Describe(MEMORY_SWORD, INVTYPE_WEAPON, 42, "Memory Sword");
    Describe(PLAIN_SWORD, INVTYPE_WEAPON, 43, "Plain Sword");
    Describe(CUT_SWORD, INVTYPE_WEAPON, 44, "Cut Sword");
    Describe(MADE_SWORD, INVTYPE_WEAPON, 45, "Made Sword");
    Describe(MADE_CHEST, INVTYPE_CHEST, 60, "Made Chestpiece").socketColor[0] = 2;
    Describe(MADE_GIFT, INVTYPE_CHEST, 61, "Made Gift");
    Describe(WORN_SWORD, INVTYPE_WEAPON, 46, "Worn Sword").sheathe = SHEATHE_MAINHAND;
    Describe(WORN_SHIELD, INVTYPE_SHIELD, 40, "Worn Shield").sheathe = SHEATHE_SHIELD;

    // On data with the newer files: a sword that these alone have, on a player of the world.
    if (const uint32_t display = NewerDisplay("sword_", false)) {
        g_server.items[WORN_SWORD].displayId = display;
        Trace("the sword of the other player is %s", NewerHeldFile(display).c_str());
    }
}

static uint16_t SlotField(uint16_t slot) {
    return static_cast<uint16_t>(F_PLAYER_INV_SLOT_HEAD + 2 * slot);
}

static void SetSlot(uint16_t slot, uint64_t guid, Update& update) {
    const uint16_t field = SlotField(slot);
    g_server.player.SetGuid(field, guid);
    update.Values(g_server.player, { field, static_cast<uint16_t>(field + 1) });
}

static void Give(uint32_t entry, uint32_t low, uint16_t slot) {
    Tell(entry);
    g_server.carried.push_back(MakeItem(entry, low, g_server.player.guid, g_server.player.guid));
    Update update;
    update.Create(g_server.carried.back(), true);
    SetSlot(slot, GuidItem(low), update);
    update.Send();
}

static void Destroy(uint32_t low, uint16_t slot) {
    SendDestroy(GuidItem(low), false);
    Update update;
    SetSlot(slot, 0, update);
    update.Send();
    std::erase_if(g_server.carried, [low](const Thing& item) { return item.guid == GuidItem(low); });
}

// ---- The steps

static void StepsTold(Script& script) {
    script.After(1000, "the server describes items, with and without bytes of its own at the end", [] {
        Check(s_api.set_answer(OnAnswer) == 1, "the function is taken");
        g_server.itemsKeptBack = { MARKED_SWORD, PLAIN_SWORD, UNKNOWN_ITEM };
        g_itemDBCache.GetRecord(MARKED_SWORD, WOWGUID(), OnRecord, nullptr, false);

        for (const uint32_t entry : { +PLAIN_SWORD, +UNKNOWN_ITEM }) {
            g_itemDBCache.GetRecord(static_cast<int32_t>(entry), WOWGUID(), OnCancelled, nullptr, false);
            g_itemDBCache.GetRecord(static_cast<int32_t>(entry), WOWGUID(), OnOther, nullptr, false);
        }

        Tell(MARKED_SWORD, MARKS);
        Tell(MEMORY_SWORD, std::vector<uint8_t>(3000, 0x5A));
        Tell(PLAIN_SWORD);
        Refuse(UNKNOWN_ITEM);
        // Two in one message, the second refused.
        Out several;
        several.U8(2);
        PutItemAnswer(several, PLAIN_SWORD);
        PutItemAnswer(several, UNKNOWN_ITEM);
        several.Send(SMSG_ITEM_QUERY_MULTIPLE_RESPONSE);
    });
    script.After(200, "the server sends half of an answer", [] {
        g_server.unreadAllowed = true;
        Out half;
        PutItemAnswer(half, CUT_SWORD);
        half.bytes.resize(half.bytes.size() / 2);
        half.Send(SMSG_ITEM_QUERY_SINGLE_RESPONSE);
    });
    script.After(300, "each is told once, whole", [] {
        g_server.unreadAllowed = false;
        Check(s_told.size() == 7, "%u answers were told", static_cast<uint32_t>(s_told.size()));
        CheckTold(0, MARKED_SWORD, EXT_ITEM_ANSWERED, MARKS);
        CheckTold(1, MEMORY_SWORD, EXT_ITEM_ANSWERED, std::vector<uint8_t>(3000, 0x5A));
        CheckTold(2, PLAIN_SWORD, EXT_ITEM_ANSWERED, {});
        CheckTold(3, UNKNOWN_ITEM, EXT_ITEM_REFUSED, {});
        CheckTold(4, PLAIN_SWORD, EXT_ITEM_ANSWERED, {});
        CheckTold(5, UNKNOWN_ITEM, EXT_ITEM_REFUSED, {});
        Check(s_told.size() == 7 && s_told[6].id == CUT_SWORD && s_told[6].tail.empty() && !s_told[6].hasTail, "a message cut short leaves nothing");
        Check(!s_told.empty() && s_told[0].name == "Marked Sword" && s_told[0].waitersTold == 0 && s_waitersTold == 1, "the record is there before those who wait are told");
        Check(s_cancelledTold == 0 && s_othersTold == 2, "%u were told who no longer wait, and %u others", s_cancelledTold, s_othersTold);
        s_told.clear();
        // The item is changed: the server says so unasked.
        g_server.items[MARKED_SWORD].description.clear();
        g_server.items[MARKED_SWORD].name = "Marked Sword of Change";
        Tell(MARKED_SWORD, { 9, 9 });
    });
    script.After(300, "the changed item is told like the first", [] {
        CheckTold(0, MARKED_SWORD, EXT_ITEM_ANSWERED, { 9, 9 });
        const ItemStats_C* record = Record(MARKED_SWORD);
        Check(record && record->m_name[0] && !strcmp(record->m_name[0], "Marked Sword of Change"), "it has its new name");
        Check(record && !record->m_description, "its description is gone");
    });
}

/// Whether the cache file has the record, as a client that starts would find it with the range in place now.
static bool FileGives(uint32_t entry) {
    DBCache<ItemStats_C, int32_t, HASHKEY_INT> other('WIDB', "itemcache.wdb", 0, 0, false, true, 0);
    other.Load();
    return other.GetRecord(static_cast<int32_t>(entry), WOWGUID(), nullptr, nullptr, false) != nullptr;
}

static bool HasName(uint32_t entry) {
    return g_itemNameDBCache.GetRecord(static_cast<int32_t>(entry), WOWGUID(), nullptr, nullptr, false) != nullptr;
}

static bool NameFileGives(uint32_t entry) {
    DBCache<ItemNameCache_C, int32_t, HASHKEY_INT> other('WNDB', "itemnamecache.wdb", 0, 0, true, true, 0);
    other.Load();
    return other.GetRecord(static_cast<int32_t>(entry), WOWGUID(), nullptr, nullptr, false) != nullptr;
}

static void TellName(uint32_t entry) {
    const ItemTemplate& item = g_server.items[entry];
    Out().U32(entry).Str(item.name.c_str()).U32(item.inventoryType).Send(SMSG_ITEM_NAME_QUERY_RESPONSE);
}

static void StepsFile(Script& script) {
    script.After(100, "the items of the server come", [] {
        Check(s_api.set_volatile(2, 1) == 0, "a range from its end to its start is refused");
        Check(s_api.set_volatile(FIRST_VOLATILE, LAST_VOLATILE) == 1, "a range is taken");
        Tell(MADE_SWORD);
        TellName(MADE_SWORD);
        TellName(PLAIN_SWORD);
    });
    script.After(300, "the file is written", [] {
        Check(Record(MADE_SWORD) != nullptr && HasName(MADE_SWORD), "the made sword is there");
        g_itemDBCache.Save();
        g_itemNameDBCache.Save();
        s_api.set_volatile(0, 0);
        Check(NameFileGives(PLAIN_SWORD) && !NameFileGives(MADE_SWORD), "the file of the names has the plain sword alone");
        Check(FileGives(MARKED_SWORD) && FileGives(PLAIN_SWORD), "the file has the items of every day");
        Check(!FileGives(MEMORY_SWORD), "it has not the one the extension keeps off the disk");
        Check(!FileGives(MADE_SWORD), "nor the one of the range");
        g_itemDBCache.Save();
        Check(!FileGives(MADE_SWORD), "nor once the range is gone");
        s_api.set_volatile(PLAIN_SWORD, PLAIN_SWORD);
        Check(!FileGives(PLAIN_SWORD) && FileGives(MARKED_SWORD), "an item of the range is not taken from the file");
        Check(!NameFileGives(PLAIN_SWORD), "nor is its name");
        // The client reads its file, and only then learns the range.
        s_api.set_volatile(0, 0);
        g_itemDBCache.Load();
        g_itemNameDBCache.Load();
        s_api.set_volatile(PLAIN_SWORD, PLAIN_SWORD);
        Check(Record(PLAIN_SWORD) != nullptr, "the record is not taken away at once");
    });
    script.After(LONG_ENOUGH, "what came from the file went", [] {
        Check(!Record(PLAIN_SWORD) && !HasName(PLAIN_SWORD), "the plain sword is gone, and its name");
        Check(Record(MARKED_SWORD) && Record(MADE_SWORD), "the others are there");
        g_itemDBCache.Save();
        s_api.set_volatile(FIRST_VOLATILE, LAST_VOLATILE);
        Check(!FileGives(PLAIN_SWORD), "it is no longer in the file");
    });
}

static uint32_t HeldAt(const Thing& person, MODEL_ATTACHMENT_ID point) {
    Unit unit = Unit::Find(WOWGUID{ person.guid });
    uint32_t count = 0;

    for (const CM2Model* model = unit && unit->m_worldModel ? unit->m_worldModel->m_attachList : nullptr; model; model = model->m_attachNext) {
        count += model->m_attachmentId == static_cast<uint32_t>(point);
    }

    return count;
}

static void CheckHeld(uint32_t onBack, uint32_t atHip, uint32_t shields) {
    Check(HeldAt(s_wearer, ATTACH_SHEATH_MAINHAND) == onBack && HeldAt(s_wearer, ATTACH_HIPWEAPONLEFT) == atHip, "%u swords on the back, %u at the hip", HeldAt(s_wearer, ATTACH_SHEATH_MAINHAND), HeldAt(s_wearer, ATTACH_HIPWEAPONLEFT));
    Check(HeldAt(s_wearer, ATTACH_SHEATH_SHIELD) == shields, "%u shields on the back", HeldAt(s_wearer, ATTACH_SHEATH_SHIELD));
}

/// The first enchantment that has a weapon glow.
static uint32_t GlowingEnchantment() {
    for (int32_t i = 0; i < g_spellItemEnchantmentDB.GetNumRecords(); i++) {
        const SpellItemEnchantmentRec* const enchantment = g_spellItemEnchantmentDB.GetRecordByIndex(i);

        if (g_itemVisualsDB.GetRecord(enchantment->m_itemVisual)) {
            return static_cast<uint32_t>(enchantment->m_ID);
        }
    }

    return 0;
}

static bool Glows(const Thing& person, MODEL_ATTACHMENT_ID point) {
    Unit unit = Unit::Find(WOWGUID{ person.guid });

    for (const CM2Model* model = unit && unit->m_worldModel ? unit->m_worldModel->m_attachList : nullptr; model; model = model->m_attachNext) {
        if (model->m_attachmentId == static_cast<uint32_t>(point) && model->m_attachList) {
            return true;
        }
    }

    return false;
}

static void StepsRefused(Script& script) {
    script.After(300, "the character is given two made items, and a player comes who wears two", [] {
        Give(MADE_GIFT, LOW_GIFT, SLOT_PACK_10);
        Give(MADE_CHEST, LOW_CHEST, SLOT_PACK_11);
        Give(MADE_CHEST, LOW_TWIN, SLOT_PACK_12);
        TellName(MADE_GIFT);
        Tell(WORN_SWORD);
        Tell(WORN_SHIELD);
        s_wearer = MakePlayer(6500, "Wearer", PLACE[0] + 4.0f, PLACE[1], PLACE[2], PLACE[3]);
        s_wearer.Set(static_cast<uint16_t>(F_PLAYER_VISIBLE_ITEM_1 + 2 * INVSLOT_MAINHAND), WORN_SWORD);
        s_wearer.Set(static_cast<uint16_t>(F_PLAYER_VISIBLE_ITEM_1 + 2 * INVSLOT_OFFHAND), WORN_SHIELD);
        s_wearer.Set(static_cast<uint16_t>(F_PLAYER_VISIBLE_ITEM_1 + 2 * INVSLOT_MAINHAND + 1), GlowingEnchantment());
        Update().Create(s_wearer).Send();
    });
    script.When("the player is drawn", [] { return ClientModelLoaded(s_wearer.guid); }, 60000);
    script.After(500, "the server takes items back, and describes one again at once", [] {
        CheckHeld(1, 0, 1);
        Check(Glows(s_wearer, ATTACH_SHEATH_MAINHAND), "the sword glows by its enchantment %u", GlowingEnchantment());
        Check(HasName(MADE_GIFT), "the name of the gift is there");
        RunLua("SocketContainerItem(0, 11)");
        Check(CGItemSocketInfo::SocketItemStats() && CGItemSocketInfo::SocketItemStats() == Record(MADE_CHEST), "the window of the gems is open");
        s_told.clear();
        Refuse(MADE_SWORD);
        Tell(MADE_SWORD, MARKS);

        for (const uint32_t entry : { +MADE_GIFT, +MADE_CHEST, +WORN_SWORD, +WORN_SHIELD, +MARKED_SWORD }) {
            Refuse(entry);
        }
    });
    script.After(LONG_ENOUGH, "what nothing keeps went", [] {
        CheckTold(0, MADE_SWORD, EXT_ITEM_REFUSED, {});
        CheckTold(1, MADE_SWORD, EXT_ITEM_ANSWERED, MARKS);
        Check(s_told.size() == 7, "%u answers were told", static_cast<uint32_t>(s_told.size()));
        Check(Record(MADE_SWORD) != nullptr, "the item answered again is there");
        Check(Record(MARKED_SWORD) != nullptr, "an item out of the range is there");
        Check(Record(MADE_GIFT) && Record(MADE_CHEST), "the items in the backpack are there");
        Check(!HasName(MADE_GIFT), "the name of the gift, which no object needs, is gone");
        Check(!Record(WORN_SWORD) && !Record(WORN_SHIELD), "what another player wears is no longer known");
        CheckHeld(1, 0, 1);
        RunLua("AnswerSocket = GetSocketItemInfo() AnswerColor = GetSocketTypes(1)");
        std::string name;
        Check(LuaGlobal("AnswerSocket", name) && name == "Made Chestpiece", "the window of the gems shows %s", name.c_str());
        g_server.items[WORN_SWORD].sheathe = SHEATHE_HIP;
        Tell(WORN_SWORD);
        Tell(WORN_SHIELD);
        Destroy(LOW_GIFT, SLOT_PACK_10);
        // The chestpiece in the window becomes another item. The backpack holds one more of its former number.
        Thing& chest = *std::ranges::find(g_server.carried, GuidItem(LOW_CHEST), &Thing::guid);
        Update().Values(chest.Set(F_ENTRY, MADE_SWORD), { F_ENTRY }).Send();
    });
    script.After(LONG_ENOUGH, "the last item of a number went, and its record with it", [] {
        Check(!Record(MADE_GIFT), "the gift is gone");
        CheckHeld(0, 1, 1);
        Check(Record(MADE_CHEST) != nullptr, "the record of the chestpiece is there for the other one");
        Destroy(LOW_TWIN, SLOT_PACK_12);
    });
    script.After(LONG_ENOUGH, "the other chestpiece went too", [] {
        Check(!Record(MADE_CHEST) && !CGItemSocketInfo::SocketItemStats(), "the window of the gems has a number without a record");
        RunLua("AnswerSocket = tostring(GetSocketItemInfo()) AnswerColor = tostring(GetSocketTypes(1)) AcceptSockets() CloseSocketInfo()");
        std::string name;
        Check(LuaGlobal("AnswerSocket", name) && name == "nil", "the window of the gems shows %s", name.c_str());
        Tell(MADE_CHEST);
    });
}

// ---- What hangs where a sword may hang

static const uint16_t MAIN_HAND = static_cast<uint16_t>(F_PLAYER_VISIBLE_ITEM_1 + 2 * INVSLOT_MAINHAND);

static void Wield(uint32_t entry) {
    Update().Values(s_wearer.Set(MAIN_HAND, entry), { MAIN_HAND }).Send();
}

static CCharacterComponent* WearerComponent() {
    return Unit::Find(WOWGUID{ s_wearer.guid }).State().m_appearance->m_characterComponent;
}

static uint32_t QuiverDisplay() {
    for (int32_t i = 0; i < g_itemDB.GetNumRecords(); i++) {
        const ItemRec* item = g_itemDB.GetRecordByIndex(i);
        ItemDisplayInfoRec display;

        if (item->m_classID == ITEM_CLASS_QUIVER && g_itemDisplayInfoDB.GetRecord(item->m_displayInfoID, &display) && *display.m_modelName[0]) {
            return static_cast<uint32_t>(item->m_displayInfoID);
        }
    }

    return 0;
}

static void CheckCarried(uint32_t atHip, uint32_t large, const char* when) {
    Check(WearerComponent()->HasQuiver() && HeldAt(s_wearer, ATTACH_SHEATH_MAINHAND) == 1, "%s: the quiver hangs at its place", when);
    Check(HeldAt(s_wearer, ATTACH_HIPWEAPONLEFT) == atHip && HeldAt(s_wearer, ATTACH_LARGEWEAPONLEFT) == large, "%s: %u swords at the hip, %u across the back", when, HeldAt(s_wearer, ATTACH_HIPWEAPONLEFT), HeldAt(s_wearer, ATTACH_LARGEWEAPONLEFT));
}

static void StepsQuiver(Script& script) {
    script.After(100, "the player puts the sword away", [] { Wield(0); });
    script.After(300, "it has a quiver, and takes the sword again", [] {
        const uint32_t display = QuiverDisplay();
        Check(display != 0, "a quiver has a model");
        WearerComponent()->AddItem(ITEMSLOT_11, static_cast<int32_t>(display), 0);
        CheckCarried(0, 0, "with empty hands");
        Wield(WORN_SWORD);
    });
    script.After(300, "the sword is taken back", [] {
        CheckCarried(1, 0, "with the sword");
        Refuse(WORN_SWORD);
    });
    script.After(LONG_ENOUGH, "it is described again, carried elsewhere", [] {
        Check(!Record(WORN_SWORD), "nothing is known of the sword");
        CheckCarried(1, 0, "with a sword nothing is known of");
        g_server.items[WORN_SWORD].sheathe = SHEATHE_BACK;
        Tell(WORN_SWORD);
    });
    script.After(300, "it is taken back once more", [] {
        CheckCarried(0, 1, "with the sword described again");
        Refuse(WORN_SWORD);
    });
    script.After(LONG_ENOUGH, "the player puts it away", [] {
        Check(!Record(WORN_SWORD), "nothing is known of the sword");
        Wield(0);
    });
    script.After(300, "it hangs nowhere", [] { CheckCarried(0, 0, "without the sword"); });
}

// ---- What shows the name of an item for long

static uint32_t s_token;

/// Writes over the memory that texts of this length left.
static void FillFreed(size_t length) {
    const std::string text(length, '#');
    std::vector<char*> blocks(50000);
    std::ranges::generate(blocks, [&text] { return SStrDupA(text.c_str(), __FILE__, __LINE__); });

    for (char* block : blocks) {
        SMemFree(block, __FILE__, __LINE__, 0);
    }
}

static uint32_t LoggedEnchantment() {
    for (int32_t i = 0; i < g_spellItemEnchantmentDB.GetNumRecords(); i++) {
        const SpellItemEnchantmentRec* enchant = g_spellItemEnchantmentDB.GetRecordByIndex(i);

        if (!(enchant->m_flags & ENCHANTMENT_FLAG_SUPPRESS_COMBAT_LOG) && *enchant->m_name_lang) {
            return static_cast<uint32_t>(enchant->m_ID);
        }
    }

    return 0;
}

static void CheckNames(const char* listed, const char* logged) {
    FillFreed(strlen("Old Token"));
    RunLua("AnswerListed = tostring((GetCurrencyListInfo(2))) AnswerHeader = tostring((GetCurrencyListInfo(1)))");
    RunLua("CombatLogSetCurrentEntry(0, true) AnswerLogged = tostring((select(11, CombatLogGetCurrentEntry())))");
    std::string list;
    std::string header;
    std::string log;
    LuaGlobal("AnswerListed", list);
    LuaGlobal("AnswerHeader", header);
    LuaGlobal("AnswerLogged", log);
    Check(list == listed && !header.empty() && header != "nil", "the list of the currencies has %s under %s, %s is wanted", list.c_str(), header.c_str(), listed);
    Check(log == logged, "the combat log has %s, %s is wanted", log.c_str(), logged);
}

static void StepsNames(Script& script) {
    script.After(100, "the character has a currency, and the combat log names it", [] {
        const CurrencyTypesRec* currency = nullptr;

        for (int32_t i = 0; i < g_table<CurrencyTypesRec>.Size() && !currency; i++) {
            const CurrencyTypesRec* rec = g_table<CurrencyTypesRec>.At(i);
            currency = rec->m_bitIndex > 0 && rec->m_bitIndex <= 32 ? rec : nullptr;
        }

        Check(currency != nullptr, "there is a currency");
        s_token = static_cast<uint32_t>(currency->m_itemID);
        Check(s_api.set_volatile(s_token, s_token) == 1, "its item is one the server takes back");
        Describe(MADE_GIFT, INVTYPE_CHEST, 61, "Old Token");
        g_server.items[s_token] = g_server.items[MADE_GIFT];
        Tell(s_token);
        const uint16_t known = F_PLAYER + CGPlayerLocalData::PLAYER_FIELD_KNOWN_CURRENCIES;
        Update().Values(g_server.player.Set(known, 1u << (currency->m_bitIndex - 1)), { known }).Send();
        Out log;
        log.Packed(g_server.player.guid).Packed(g_server.player.guid).U32(s_token).U32(LoggedEnchantment());
        log.Send(SMSG_ENCHANTMENT_LOG);
    });
    script.After(300, "the item gets another name", [] {
        CGCurrencyTypes::BuildDisplayList();
        CheckNames("Old Token", "Old Token");
        g_server.items[s_token].name = "New Token";
        Tell(s_token);
    });
    script.After(300, "the item is taken back", [] {
        CheckNames("New Token", "Old Token");
        Refuse(s_token);
    });
    script.After(LONG_ENOUGH, "it has no name any more", [] {
        Check(!Record(s_token), "nothing is known of the item");
        CheckNames("nil", "Old Token");
        s_api.set_volatile(FIRST_VOLATILE, LAST_VOLATILE);
    });
}

// ---- The line under the name

static std::string s_line;
static uint32_t s_lineColor;
static int s_lineAnswer;
static std::vector<uint32_t> s_linesAsked;
static uint32_t s_linesWrong;

static int OnNameLine(uint32_t id, char* text, uint32_t size, uint32_t* argb) {
    s_linesAsked.push_back(id);
    const bool isEmpty = std::all_of(text, text + size, [](char letter) { return !letter; });
    const bool isRefused = !s_api.set_volatile(0, 0) && !s_api.set_answer(nullptr) && !ExtensionTables::g_spells.description(133, text, size);

    if (size != EXT_ITEM_NAME_LINE_SIZE || *argb != 0xFFFFFFFF || !isEmpty || !isRefused || !ExtensionTables::g_rows.find("Spell", nullptr)) {
        s_linesWrong++;
    }

    memcpy(text, s_line.data(), std::min<size_t>(s_line.size(), size));
    *argb = s_lineColor;
    return s_lineAnswer;
}

static std::string Global(const char* name) {
    std::string value;
    return LuaGlobal(name, value) ? value : "(nil)";
}

/// The lines of a tooltip the script `fill` writes, one after the other.
static std::string TooltipLines(const char* tooltip, const std::string& fill) {
    const std::string name = tooltip;
    s_linesAsked.clear();
    RunLua((name + ":SetOwner(UIParent, 'ANCHOR_NONE') " + fill + " AnswerLines = '' for i = 1, math.min(4, " + name + ":NumLines()) do AnswerLines = AnswerLines .. (_G['" + name + "TextLeft' .. i]:GetText() or '') .. '/' end").c_str());
    return Global("AnswerLines");
}

static const std::string SWORD_LINK = "GameTooltip:SetHyperlink('item:920001')";

static bool StartsWith(const std::string& lines, const std::string& wanted) {
    if (lines.compare(0, wanted.size(), wanted) == 0) {
        return true;
    }

    Trace("  the tooltip has %s, %s is wanted", lines.c_str(), wanted.c_str());
    return false;
}

static void StepsNameLine(Script& script) {
    script.After(300, "the tooltips are asked for a line", [] {
        const std::string named = "Marked Sword of Change/" + Global("ITEM_HEROIC") + "/";
        const std::string binds = Global("ITEM_BIND_ON_EQUIP") + "/";
        const std::string plain = TooltipLines("GameTooltip", SWORD_LINK);
        Check(StartsWith(plain, named + binds), "without a function");
        Check(s_api.set_name_line(OnNameLine) == 1, "the function is taken");

        s_line = "Forged by hand";
        s_lineColor = 0xFF20C060;
        s_lineAnswer = 1;
        Check(StartsWith(TooltipLines("GameTooltip", SWORD_LINK), named + "Forged by hand/" + binds), "with a line");
        Check(s_linesAsked == std::vector<uint32_t>{ MARKED_SWORD }, "it is asked once");
        RunLua("local r, g, b = GameTooltipTextLeft3:GetTextColor() AnswerColor = string.format('%.0f %.0f %.0f', r * 255, g * 255, b * 255)");
        Check(Global("AnswerColor") == "32 192 96", "the colour is %s", Global("AnswerColor").c_str());

        s_lineAnswer = 0;
        Check(TooltipLines("GameTooltip", SWORD_LINK) == plain, "with a line that is not wanted");
        s_lineAnswer = 1;
        s_line.clear();
        Check(TooltipLines("GameTooltip", SWORD_LINK) == plain, "with an empty line");
        s_line.assign(EXT_ITEM_NAME_LINE_SIZE, 'W');
        Check(StartsWith(TooltipLines("GameTooltip", SWORD_LINK), named + "WWWW") && Global("AnswerLines").find("W/" + binds) != std::string::npos, "with a line without an end");

        s_line = "Forged by hand";
        const uint32_t worn = g_server.player.Get(F_PLAYER_VISIBLE_ITEM_1 + 2 * SLOT_CHEST);
        const std::string wornName = g_server.items[worn].name;
        const std::string compared = TooltipLines("ShoppingTooltip1", "ShoppingTooltip1:SetHyperlinkCompareItem('item:920101')");
        Check(StartsWith(compared, Global("CURRENTLY_EQUIPPED") + "/" + wornName + "/Forged by hand/") && s_linesAsked == std::vector<uint32_t>{ worn }, "in a comparison");
        const std::string alone = TooltipLines("GameTooltip", "GameTooltip:SetInventoryItem('player', 5, true)");
        Check(StartsWith(alone, wornName + "/") && alone.find("Forged") == std::string::npos && s_linesAsked.empty(), "with the name alone");
        Check(s_linesWrong == 0, "%u calls came with something wrong", s_linesWrong);
        Check(VolatileItems::Holds(MADE_SWORD) && s_api.set_volatile(FIRST_VOLATILE, LAST_VOLATILE) == 1, "the table answers again after the call");
        RunLua("GameTooltip:Hide() ShoppingTooltip1:Hide()");
    });
    script.After(300, "the extension goes", [] {
        ExtensionTables::ItemsForget();
        Check(!ExtensionTables::g_itemAnswer && !ExtensionTables::g_itemNameLine && !VolatileItems::Holds(MADE_SWORD), "nothing of it stays");
        Check(!s_api.set_answer(OnAnswer) && !s_api.set_volatile(1, 2) && !s_api.set_name_line(OnNameLine), "the table refuses");
        s_told.clear();
        Tell(PLAIN_SWORD);
        g_itemDBCache.Save();
        Check(!FileGives(MADE_SWORD), "what it kept off the disk stays off it");
    });
    script.After(300, "nobody is told any more", [] { Check(s_told.empty() && Record(PLAIN_SWORD), "an answer is stored and not told"); });
}

static void SceneItemAnswers(Script& script) {
    BuildPlayer(0, 1519, PLACE[0], PLACE[1], PLACE[2], PLACE[3]);
    MakeRecords();
    StepsEnterWorld(script);
    StepsTold(script);
    StepsFile(script);
    StepsRefused(script);
    StepsQuiver(script);
    StepsNames(script);
    StepsNameLine(script);
    StepsLogout(script);
    StepsQuit(script);
}

static SceneEntry s_itemAnswers("item-answers", "the table \"items\": answers with their unread bytes, records that go, and a line under the name", SceneItemAnswers);
