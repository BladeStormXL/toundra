#include "tools/scripted-world/ScriptedWorld.h"

#include <algorithm>
#include <initializer_list>
#include <optional>
#include "engine/models/M2Model.h"
#include "game/data/dbc/DBClient.h"
#include "game/data/records/ItemDisplayInfoRec.h"
#include "game/data/records/ItemRec.h"
#include "game/entities/appearance/CharacterComponent.h"
#include "game/entities/items/Items.h"
#include "game/entities/units/Unit.h"
#include "game/entities/units/UnitAppearance.h"
#include "game/entities/units/UnitState.h"
#include "game/network/Types.h"
#include "tools/scripted-world/Fields.h"

// Scene "item-rows": items the list of the client lacks, which only the server describes. What the client takes them for
// before the answer, after it and after a damaged one; their icon in a bag, in the bank, in a guild bank and on a bar; and
// what players wear who were seen before the answers: one in plain sight, one who hides helm and cloak, one in the shape of
// a creature, one with the weapons drawn and damaged items, one with a drawn bow, and the character itself. Then the server
// describes the same items otherwise, also while the body of a player is still being loaded.

static const float PLACE[4] = { -8833.38f, 628.63f, 94.01f, 0.6f };

// None of them is in Item.dbc.
enum : uint32_t { NEW_HELM = 910001, NEW_CHEST, NEW_CLOAK, NEW_SWORD, NEW_SHIELD, NEW_TABARD, CARRIED_CHEST, DAMAGED_ITEM, REFUSED_ITEM, NEW_BOW, DAMAGED_SWORD };

static const std::initializer_list<uint32_t> WORN_ITEMS = { NEW_HELM, NEW_CHEST, NEW_CLOAK, NEW_SWORD, NEW_SHIELD, NEW_TABARD, NEW_BOW, DAMAGED_SWORD };

// The places of the character, as its fields count them from the head. The backpack begins at 23.
enum : uint16_t { SLOT_PACK_10 = 32, SLOT_PACK_11 = 33, SLOT_BANK = 39 };

static const uint32_t GUILD = 77;

static Thing s_banker;
static Thing s_plain, s_hidden, s_shaped, s_drawn, s_archer, s_loading;
static uint32_t s_stockShoulders;
static uint32_t s_stockDisplay;
static uint32_t s_otherHelm, s_otherSword, s_otherBow;
static uint32_t s_queries;
static uint32_t s_equips;

// ---- What the server holds

/// An item of its own with the looks of the nth of the list that has this inventory type.
static ItemTemplate& Describe(uint32_t entry, uint32_t inventoryType, uint32_t nth, const char* name) {
    const uint32_t stock = ItemEntryFor(inventoryType, nth, name);
    Check(stock != 0 && !g_itemDB.GetRecord(entry), "%s has looks, and no row in the list", name);
    ItemTemplate& item = g_server.items[entry];
    item = g_server.items[stock];
    item.requiredLevel = 0;
    return item;
}

static uint32_t GuildTabard() {
    for (int32_t i = 0; i < g_itemDB.GetNumRecords(); i++) {
        const ItemRec* item = g_itemDB.GetRecordByIndex(i);
        ItemDisplayInfoRec display;

        if (item->m_inventoryType == INVTYPE_TABARD && g_itemDisplayInfoDB.GetRecord(item->m_displayInfoID, &display) && (display.m_flags & ItemDisplayInfoRec::DISPLAY_FLAGS::GUILD_TABARD)) {
            return static_cast<uint32_t>(item->m_displayInfoID);
        }
    }

    return 0;
}

static void Damage(ItemTemplate& item) {
    item.itemClass = 256 + ITEM_CLASS_WEAPON;
    item.subClass = 77;
    item.inventoryType = 400;
    item.sheathe = 900;
}

static void MakeRecords() {
    Describe(NEW_HELM, INVTYPE_HEAD, 41, "Late Helm");
    Describe(NEW_CHEST, INVTYPE_CHEST, 41, "Late Chestpiece");
    Describe(NEW_CLOAK, INVTYPE_CLOAK, 41, "Late Cloak");
    Describe(NEW_SWORD, INVTYPE_WEAPON, 40, "Late Sword").sheathe = SHEATHE_MAINHAND;
    Describe(NEW_SHIELD, INVTYPE_SHIELD, 40, "Late Shield").sheathe = SHEATHE_SHIELD;
    Describe(NEW_TABARD, INVTYPE_TABARD, 1, "Late Tabard").displayId = GuildTabard();
    Describe(CARRIED_CHEST, INVTYPE_CHEST, 60, "Carried Chestpiece");
    Describe(NEW_BOW, INVTYPE_RANGED, 5, "Late Bow");
    Damage(Describe(DAMAGED_ITEM, INVTYPE_CHEST, 60, "Damaged Chestpiece"));
    Damage(Describe(DAMAGED_SWORD, INVTYPE_WEAPON, 40, "Damaged Sword"));
    s_otherHelm = g_server.items[ItemEntryFor(INVTYPE_HEAD, 60, "Other Helm")].displayId;
    s_otherSword = g_server.items[ItemEntryFor(INVTYPE_WEAPON, 60, "Other Sword")].displayId;
    s_otherBow = g_server.items[ItemEntryFor(INVTYPE_RANGED, 15, "Other Bow")].displayId;
    s_stockShoulders = ItemEntryFor(INVTYPE_SHOULDERS, 41, "Stock Shoulders");
    s_stockDisplay = g_server.items[s_stockShoulders].displayId;
    Check(s_otherHelm != g_server.items[NEW_HELM].displayId && s_otherSword != g_server.items[NEW_SWORD].displayId && s_otherBow != g_server.items[NEW_BOW].displayId, "the second description of an item has another look");
    g_server.itemsKeptBack.insert(WORN_ITEMS);
}

static uint16_t WornField(INVENTORY_SLOTS slot) {
    return static_cast<uint16_t>(F_PLAYER_VISIBLE_ITEM_1 + 2 * slot);
}

static Thing Person(uint32_t low, const char* name, float side, WEAPONMODE weapons = WEAPONMODE_SHEATHEDMODE) {
    Thing person = MakePlayer(low, name, PLACE[0] + 4.0f, PLACE[1] + side, PLACE[2], PLACE[3]);
    person.SetBytes(F_UNIT_BYTES_2, static_cast<uint8_t>(weapons), 0, 0, 0);
    const auto wear = [&person](INVENTORY_SLOTS slot, uint32_t entry) { person.Set(WornField(slot), entry); };
    wear(INVSLOT_HEAD, NEW_HELM);
    wear(INVSLOT_SHOULDER, s_stockShoulders);
    wear(INVSLOT_CHEST, NEW_CHEST);
    wear(INVSLOT_BACK, NEW_CLOAK);
    wear(INVSLOT_MAINHAND, NEW_SWORD);
    wear(INVSLOT_OFFHAND, NEW_SHIELD);
    wear(INVSLOT_TABARD, NEW_TABARD);
    return person;
}

// ---- What the client shows

static const CCharacterComponent* ComponentOf(const Thing& person) {
    Unit unit = Unit::Find(WOWGUID{ person.guid });
    return unit ? unit.State().m_appearance->m_characterComponent : nullptr;
}

static uint32_t Shown(const Thing& person, ITEM_SLOT slot) {
    const CCharacterComponent* component = ComponentOf(person);
    return component ? component->GetItemDisplay(slot) : 0;
}

static bool IsDressed(const Thing& person) {
    const CCharacterComponent* component = ComponentOf(person);
    return component && component->GetBaseTexture() && ClientModelLoaded(person.guid);
}

/// How many models hang at these points of a person.
static uint32_t ModelsAt(const Thing& person, std::initializer_list<MODEL_ATTACHMENT_ID> points) {
    Unit unit = Unit::Find(WOWGUID{ person.guid });
    uint32_t count = 0;

    for (const CM2Model* model = unit && unit->m_worldModel ? unit->m_worldModel->m_attachList : nullptr; model; model = model->m_attachNext) {
        count += std::ranges::count(points, static_cast<MODEL_ATTACHMENT_ID>(model->m_attachmentId));
    }

    return count;
}

static uint32_t Swords(const Thing& person) {
    return ModelsAt(person, { ATTACH_HANDR, ATTACH_SHEATH_MAINHAND, ATTACH_LARGEWEAPONLEFT, ATTACH_HIPWEAPONLEFT });
}

static uint32_t Shields(const Thing& person) {
    return ModelsAt(person, { ATTACH_HANDL, ATTACH_SHIELD, ATTACH_SHEATH_SHIELD });
}

static void CheckBow(uint32_t count) {
    Check(ModelsAt(s_archer, { ATTACH_HANDL }) == count, "%u bows in the hand, %u wanted", ModelsAt(s_archer, { ATTACH_HANDL }), count);
}

static void CheckDrawn(uint32_t count) {
    Check(Swords(s_drawn) == count && ModelsAt(s_drawn, { ATTACH_HANDR }) == count, "%u swords, in the right hand, %u wanted", Swords(s_drawn), count);
    Check(Shields(s_drawn) == count && ModelsAt(s_drawn, { ATTACH_HANDL }) == count, "%u damaged swords, in the left hand, %u wanted", Shields(s_drawn), count);
}

static void CheckShown(const Thing& person, ITEM_SLOT slot, uint32_t display, const char* what) {
    const uint32_t shown = Shown(person, slot);
    Check(shown == display, "%s, %s: the display %u is worn, %u is wanted", person.name.c_str(), what, shown, display);
}

static void CheckIcon(const char* global, uint32_t display, const char* where) {
    char wanted[260];
    std::string icon;
    Items::GetInventoryArtPath(wanted, sizeof(wanted), static_cast<int32_t>(display));
    Check(LuaGlobal(global, icon) && icon == wanted && !strstr(wanted, "QuestionMark"), "the icon %s is %s, %s is wanted", where, icon.c_str(), wanted);
}

// ---- The steps

/// An item in a place of the character, described before it is made.
static void Give(uint32_t entry, uint32_t low, uint16_t slot) {
    ServerTellItem(entry);
    const uint16_t field = static_cast<uint16_t>(F_PLAYER_INV_SLOT_HEAD + 2 * slot);
    g_server.carried.push_back(MakeItem(entry, low, g_server.player.guid, g_server.player.guid));
    g_server.player.SetGuid(field, GuidItem(low));
    Update().Create(g_server.carried.back(), true).Values(g_server.player, { field, static_cast<uint16_t>(field + 1) }).Send();
}

static void SendGuildBank(uint32_t entry) {
    Out out;
    out.U64(0).U8(0).U32(0).U8(0).U8(1);
    out.U8(0).U32(entry).U32(0).U32(0).U32(1).U32(0).U8(0).U8(0);
    out.Send(SMSG_GUILD_BANK_QUERY_RESULTS);
}

static void StepsRows(Script& script) {
    script.After(1000, "the character is given a chestpiece and a damaged item, one more is in its bank", [] {
        Check(!Items::RowOf(CARRIED_CHEST) && !Items::RowOf(0), "nothing is known of an item without an answer");
        Give(CARRIED_CHEST, 500, SLOT_PACK_10);
        Give(DAMAGED_ITEM, 501, SLOT_PACK_11);
        Give(CARRIED_CHEST, 502, SLOT_BANK);
        SendGuildBank(CARRIED_CHEST);
        s_banker = MakeUnit(930001, 1, "Banker", PLACE[0] + 2.0f, PLACE[1] + 2.0f, PLACE[2], PLACE[3]).Set(F_UNIT_NPC_FLAGS, UNIT_NPC_FLAG_BANKER);
        Update().Create(s_banker).Send();
        ServerTellItem(REFUSED_ITEM);
    });
    script.After(300, "they are what the server says", [] {
        const ItemTemplate& chest = g_server.items[CARRIED_CHEST];
        const std::optional<ItemRec> row = Items::RowOf(CARRIED_CHEST);
        Check(row && row->m_id == CARRIED_CHEST && row->m_classID == static_cast<int32_t>(chest.itemClass) && row->m_subclassID == static_cast<int32_t>(chest.subClass) && row->m_displayInfoID == static_cast<int32_t>(chest.displayId)
                && row->m_inventoryType == INVTYPE_CHEST && row->m_material == static_cast<int32_t>(chest.material) && row->m_soundOverrideSubclassID == -1,
            "the chestpiece has the numbers of its answer");
        Check(Items::CanGoInSlot(CARRIED_CHEST, INVSLOT_CHEST, 0) && !Items::CanGoInSlot(CARRIED_CHEST, INVSLOT_HEAD, 0), "it goes on the chest and not on the head");
        Check(!Items::RowOf(REFUSED_ITEM), "nothing is known of an item the server refused");

        const std::optional<ItemRec> damaged = Items::RowOf(DAMAGED_ITEM);
        Check(damaged && damaged->m_displayInfoID == static_cast<int32_t>(chest.displayId) && damaged->m_classID == ITEM_CLASS_CONSUMABLE && damaged->m_subclassID == 0 && damaged->m_inventoryType == INVTYPE_NON_EQUIP && damaged->m_sheatheType == SHEATHE_NONE,
            "the damaged item keeps its looks alone");

        for (uint32_t slot = INVSLOT_HEAD; slot <= INVSLOT_TABARD; slot++) {
            Check(!Items::CanGoInSlot(DAMAGED_ITEM, slot, 0), "the damaged item does not go in the place %u", slot);
        }

        Check(Items::CanGoInSlot(DAMAGED_ITEM, BACKPACK_FIRST, 0), "it goes in the backpack");
        RunLua("RowsLink = GetItemIcon(910007) RowsBag = GetContainerItemInfo(0, 10) RowsDamaged = GetContainerItemInfo(0, 11)");
        RunLua("RowsGuild = GetGuildBankItemInfo(1, 1) PickupContainerItem(0, 10) PlaceAction(3) ClearCursor() RowsBar = GetActionTexture(3)");
        CheckIcon("RowsLink", chest.displayId, "by its number");
        CheckIcon("RowsBag", chest.displayId, "in the backpack");
        CheckIcon("RowsDamaged", chest.displayId, "of the damaged item");
        CheckIcon("RowsGuild", chest.displayId, "in a guild bank");
        CheckIcon("RowsBar", chest.displayId, "on the bar");
        RunLua("PickupItem(910007) PlaceAction(4) ClearCursor() RowsBar = GetActionTexture(4)");
        CheckIcon("RowsBar", chest.displayId, "on the bar, from its number");
        s_equips = LinkSentCount(CMSG_AUTO_EQUIP_ITEM);
        RunLua("UseContainerItem(0, 11)");
        Check(LinkSentCount(CMSG_AUTO_EQUIP_ITEM) == s_equips, "the client does not ask to wear the damaged item");
        RunLua("UseContainerItem(0, 10)");
        Check(LinkSentCount(CMSG_AUTO_EQUIP_ITEM) == s_equips + 1, "the client asks to wear the chestpiece");
        Out out;
        out.U64(s_banker.guid);
        out.Send(SMSG_SHOW_BANK);
    });
    script.After(300, "the bank is open", [] {
        RunLua("RowsBank = GetInventoryItemTexture('player', 40) CloseBankFrame()");
        CheckIcon("RowsBank", g_server.items[CARRIED_CHEST].displayId, "in the bank");
    });
}

static void CheckFirstLooks() {
    CheckShown(s_plain, ITEMSLOT_HEAD, g_server.items[NEW_HELM].displayId, "helm");
    CheckShown(s_plain, ITEMSLOT_CHEST, g_server.items[NEW_CHEST].displayId, "chestpiece");
    CheckShown(s_plain, ITEMSLOT_CAPE, g_server.items[NEW_CLOAK].displayId, "cloak");
    CheckShown(s_plain, ITEMSLOT_TABARD, g_server.items[NEW_TABARD].displayId, "tabard");
    CheckShown(s_plain, ITEMSLOT_SHOULDER, s_stockDisplay, "stock shoulders");
    Check(Swords(s_plain) == 1 && ModelsAt(s_plain, { ATTACH_SHEATH_MAINHAND }) == 1, "%u swords, on the back", Swords(s_plain));
    Check(Shields(s_plain) == 1, "%u shields", Shields(s_plain));
    CheckShown(s_hidden, ITEMSLOT_HEAD, 0, "hidden helm");
    CheckShown(s_hidden, ITEMSLOT_CAPE, 0, "hidden cloak");
    CheckShown(s_hidden, ITEMSLOT_CHEST, g_server.items[NEW_CHEST].displayId, "chestpiece");
    CheckShown(s_shaped, ITEMSLOT_HEAD, 0, "in the shape of a creature");
    CheckDrawn(1);
    CheckShown(s_drawn, ITEMSLOT_CHEST, g_server.items[DAMAGED_ITEM].displayId, "damaged chestpiece");
    CheckBow(1);
    CheckShown(g_server.player, ITEMSLOT_HEAD, g_server.items[NEW_HELM].displayId, "helm of the character itself");
    Check(LinkSentCount(CMSG_ITEM_QUERY_SINGLE) == s_queries, "the client asked for %u items, for %u before the answers", LinkSentCount(CMSG_ITEM_QUERY_SINGLE), s_queries);
    Check(!LinkSent(CMSG_QUERY_GUILD_INFO).empty(), "the client asks for the colours of the guild");
}

static void StepsWorn(Script& script) {
    script.After(500, "players come who wear what the client does not know", [] {
        s_plain = Person(6400, "Plain", 0.0f).Set(F_PLAYER + CGPlayerLocalData::PLAYER_GUILDID, GUILD);
        s_hidden = Person(6410, "Hidden", 2.0f).Set(F_PLAYER_FLAGS, PLAYER_FLAG_HIDE_HELM | PLAYER_FLAG_HIDE_CLOAK);
        s_shaped = Person(6420, "Shaped", -2.0f).Set(F_UNIT_DISPLAYID, CreatureDisplay(5));
        s_drawn = Person(6430, "Drawn", 4.0f, WEAPONMODE_NORMALMODE).Set(WornField(INVSLOT_CHEST), DAMAGED_ITEM).Set(WornField(INVSLOT_OFFHAND), DAMAGED_SWORD);
        s_archer = Person(6440, "Archer", -4.0f, WEAPONMODE_RANGEDMODE).Set(WornField(INVSLOT_RANGED), NEW_BOW);
        g_server.player.Set(WornField(INVSLOT_HEAD), NEW_HELM);
        ServerTellItem(s_stockShoulders);
        Update().Create(s_plain).Create(s_hidden).Create(s_shaped).Create(s_drawn).Create(s_archer).Values(g_server.player, { WornField(INVSLOT_HEAD) }).Send();
    });
    script.When("they are drawn", [] { return IsDressed(s_plain) && IsDressed(s_hidden) && IsDressed(s_drawn) && IsDressed(s_archer) && ClientModelLoaded(s_shaped.guid); }, 60000);
    script.After(500, "the answers come", [] {
        for (const ITEM_SLOT slot : { ITEMSLOT_HEAD, ITEMSLOT_CHEST, ITEMSLOT_CAPE, ITEMSLOT_TABARD }) {
            CheckShown(s_plain, slot, 0, "before the answers");
        }

        CheckShown(s_plain, ITEMSLOT_SHOULDER, s_stockDisplay, "stock shoulders");
        Check(Swords(s_plain) == 0 && Shields(s_plain) == 0, "no sword and no shield yet");
        CheckDrawn(0);
        CheckBow(0);
        CheckShown(s_drawn, ITEMSLOT_CHEST, g_server.items[DAMAGED_ITEM].displayId, "damaged chestpiece");
        CheckShown(g_server.player, ITEMSLOT_HEAD, 0, "the character itself, before the answers");
        s_queries = LinkSentCount(CMSG_ITEM_QUERY_SINGLE);
        g_server.itemsKeptBack.clear();

        for (const uint32_t entry : WORN_ITEMS) {
            ServerTellItem(entry);
        }
    });
    script.After(300, "they wear them", CheckFirstLooks);
    script.After(1000, "the server describes the items otherwise, and a stock item too", [] {
        g_server.items[NEW_HELM].displayId = s_otherHelm;
        g_server.items[NEW_SWORD].displayId = s_otherSword;
        g_server.items[NEW_SWORD].sheathe = SHEATHE_HIP;
        g_server.items[NEW_SHIELD].inventoryType = INVTYPE_HOLDABLE;
        g_server.items[NEW_BOW].displayId = s_otherBow;
        g_server.items[s_stockShoulders].displayId = g_server.items[NEW_CHEST].displayId;

        for (const uint32_t entry : { +NEW_HELM, +NEW_CHEST, +NEW_SWORD, +NEW_SHIELD, +NEW_BOW, s_stockShoulders }) {
            ServerTellItem(entry);
        }
    });
    script.After(300, "they are worn as they are now, and the stock item as the list says", [] {
        CheckShown(s_plain, ITEMSLOT_HEAD, s_otherHelm, "other helm");
        Check(ModelsAt(s_plain, { ATTACH_HELM }) == 1, "%u helms", ModelsAt(s_plain, { ATTACH_HELM }));
        CheckShown(s_plain, ITEMSLOT_CHEST, g_server.items[NEW_CHEST].displayId, "same chestpiece");
        CheckShown(s_plain, ITEMSLOT_SHOULDER, s_stockDisplay, "stock shoulders");
        CheckShown(s_hidden, ITEMSLOT_HEAD, 0, "hidden helm");
        Check(Swords(s_plain) == 1 && ModelsAt(s_plain, { ATTACH_HIPWEAPONLEFT }) == 1, "%u swords, at the hip", Swords(s_plain));
        Check(Shields(s_plain) == 1, "%u things in the other hand", Shields(s_plain));
        CheckDrawn(1);
        CheckBow(1);
        CheckShown(g_server.player, ITEMSLOT_HEAD, s_otherHelm, "other helm of the character itself");
        const std::optional<ItemRec> row = Items::RowOf(static_cast<int32_t>(s_stockShoulders));
        Check(row && row->m_displayInfoID == static_cast<int32_t>(s_stockDisplay), "an item of the list is what the list says");
        Check(LinkSentCount(CMSG_ITEM_QUERY_SINGLE) == s_queries, "the client asked for no other item");
        Update().Values(s_shaped.Set(F_UNIT_DISPLAYID, s_shaped.Get(F_UNIT_NATIVEDISPLAYID)), { F_UNIT_DISPLAYID }).Send();
    });
    script.When("the third player has its own shape again", [] { return IsDressed(s_shaped); }, 60000);
    script.After(300, "it wears the items as they are now", [] { CheckShown(s_shaped, ITEMSLOT_HEAD, s_otherHelm, "own shape again"); });
    script.After(300, "the sword is carried elsewhere, and one more player comes, whose body is not loaded yet", [] {
        s_loading = Person(6453, "Loading", 0.0f);
        Update().Create(s_loading).Send();

        for (const SHEATHE_TYPE place : { SHEATHE_BACK, SHEATHE_HIP, SHEATHE_MAINHAND }) {
            g_server.items[NEW_SWORD].sheathe = place;
            ServerTellItem(NEW_SWORD);
        }
    });
    script.When("it is drawn", [] { return IsDressed(s_loading); }, 60000);
    script.After(300, "each has one sword, on the back", [] {
        for (const Thing* person : { &s_plain, &s_loading }) {
            Check(Swords(*person) == 1 && ModelsAt(*person, { ATTACH_SHEATH_MAINHAND }) == 1, "%s: %u swords, on the back", person->name.c_str(), Swords(*person));
        }
    });
}

static void SceneItemRows(Script& script) {
    BuildPlayer(0, 1519, PLACE[0], PLACE[1], PLACE[2], PLACE[3]);
    MakeRecords();
    StepsEnterWorld(script);
    StepsRows(script);
    StepsWorn(script);
    StepsLogout(script);
    StepsQuit(script);
}

static SceneEntry s_itemRows("item-rows", "items the list of the client lacks: icons, places, and what players wear once the server describes them", SceneItemRows);
