#include "tools/scripted-world/ScriptedWorld.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <span>
#include "engine/event/Event.h"
#include "engine/event/Types.h"
#include "engine/models/M2Model.h"
#include "engine/models/M2Shared.h"
#include "engine/models/data/ModelData.h"
#include "engine/ui/script/FrameScript.h"
#include "game/data/db2/CharacterRows.h"
#include "game/data/db2/CreatureLooks.h"
#include "game/data/dbc/DBClient.h"
#include "game/data/records/ItemDisplayInfoRec.h"
#include "game/data/records/ItemRec.h"
#include "game/entities/appearance/CharacterComponent.h"
#include "game/entities/appearance/CharacterOutfit.h"
#include "game/entities/units/Unit.h"
#include "game/entities/units/UnitAppearance.h"
#include "game/entities/units/UnitState.h"
#include "game/extensions/Common.h"
#include "game/network/Types.h"
#include "game/ui/framework/GameUI.h"
#include "game/ui/model-frames/CharacterModelBase.h"
#include "third-party/lua-5.1/src/lua.h"
#include "tools/scripted-world/Fields.h"

// Scene "model-outfits": what an extension has a window show by set_model_display and set_model_outfit of the table
// "widgets", next to the same creature in the world, a mirror image the server tells the clothes of. Two windows, a PlayerModel
// and a DressUpModel: before and after the display, hidden and shown, with a player of the same display, with creatures, with
// what a script does to them, with numbers no file has, and when the DLL goes. Then what set_model_animation, set_model_ready
// and keep_model of the same table do to them, and the world told of as a frame by set_mouse_button.
//
// Scene "model-outfit-show": the two side by side for a picture. -model-race, -model-sex: whose display it is, 1 and 0
// without them, in both scenes; -model-worker <display>: the creature with clothes of its own. -model-hold <ms>.

static ArgumentEntry s_race("model-race");
static ArgumentEntry s_sex("model-sex");
static ArgumentEntry s_clothed("model-worker");
static ArgumentEntry s_hold("model-hold");

static const float PLACE[4] = { -8833.38f, 628.63f, 94.01f, 0.6f };
static const uint32_t NOT_IN_A_FILE = 0x7FFFFFF0;
static const char* const PLAIN = "OutfitPlain";
static const char* const ROOM = "OutfitRoom";

static Thing s_image, s_worker, s_absent;
static ext_model_outfit s_outfit;
static uint32_t s_otherHelm, s_otherChest;
static uint32_t s_triedChest;
static const CM2Model* s_before;

static const ext_widgets_api& Widgets() {
    return ExtensionTables::g_widgets;
}

// ---- What the client shows

static uint64_t WidgetOf(const char* name) {
    lua_State* L = FrameScript_GetContext();
    lua_getfield(L, LUA_GLOBALSINDEX, name);
    const uint64_t widget = Widgets().from_script(L, -1);
    lua_pop(L, 1);

    if (!widget) {
        Check(false, "%s is a widget", name);
    }

    return widget;
}

static CGCharacterModelBase& Window(const char* name) {
    return *static_cast<CGCharacterModelBase*>(ExtensionTables::WidgetObject(WidgetOf(name)));
}

static const CCharacterComponent* ComponentOf(const Thing& unit) {
    const Unit found = Unit::Find(WOWGUID{ unit.guid });
    return found ? found.State().m_appearance->m_characterComponent : nullptr;
}

static bool IsWorn(const CCharacterComponent* component) {
    if (!component || !component->m_data.model2->IsLoaded(0, 1)) {
        return false;
    }

    // The skin of a 3.3.5 creature is a file, with its clothes painted on it: only its meshes are prepared.
    if (!component->GetNewerModel() && (component->m_data.flags & ComponentData::DATA_FLAGS::NPC_SKIN)) {
        return !(component->m_flags & CCharacterComponent::FLAGS::GEOSETS_DIRTY);
    }

    return component->GetBaseTexture() && !(component->m_flags & CCharacterComponent::FLAGS::TEXTURES_AND_GEOSETS_DIRTY);
}

static bool IsWorn(const char* window) {
    return IsWorn(Window(window).m_component);
}

static bool IsRead(const char* window) {
    CM2Model* model = Window(window).m_model;
    return model && model->IsLoaded(0, 1);
}

/// For a wait that may fail: who is not dressed.
static bool AllWorn(const Thing& unit) {
    static uint32_t s_asked = 0;
    const bool world = IsWorn(ComponentOf(unit)), plain = IsWorn(PLAIN), room = IsWorn(ROOM);

    if (++s_asked % 1000 == 0) {
        Log("waiting: the world %d, the plain window %d, the dressing room %d", world, plain, room);
    }

    return world && plain && room;
}

static bool BothWorn() {
    return IsWorn(PLAIN) && IsWorn(ROOM);
}

/// The meshes a body shows, and how many models hang at each of the points of a helm and of shoulders.
static std::string BodyOf(const CM2Model& model) {
    std::string text = "meshes";
    const std::span<const ModelSection> sections = model.m_shared->GetSkin()->sections;

    for (size_t i = 0; i < sections.size(); i++) {
        text += model.m_skinSections[i] ? " " + std::to_string(sections[i].id) : "";
    }

    for (const MODEL_ATTACHMENT_ID point : { ATTACH_HELM, ATTACH_SHOULDERL, ATTACH_SHOULDERR }) {
        uint32_t count = 0;

        for (const CM2Model* child = model.m_attachList; child; child = child->m_attachNext) {
            count += static_cast<MODEL_ATTACHMENT_ID>(child->m_attachmentId) == point;
        }

        text += "; " + std::to_string(count) + " at " + std::to_string(point);
    }

    return text;
}

static std::string ClothesOf(const CCharacterComponent& component) {
    const CharacterPreferences& look = component.m_data.preferences;
    std::string text = "look";

    for (const uint32_t number : { look.m_raceID, look.m_sexID, look.m_skinID, look.m_faceId, look.m_hairStyleId, look.m_hairColorId, look.m_facialHairId }) {
        text += " " + std::to_string(number);
    }

    text += "; items";

    for (int32_t slot = 0; slot < NUM_ITEM_SLOT; slot++) {
        text += " " + std::to_string(component.GetItemDisplay(static_cast<ITEM_SLOT>(slot)));
    }

    return text;
}

static std::string TextOf(const CCharacterComponent* component) {
    return component ? ClothesOf(*component) + "; " + BodyOf(*component->m_data.model2) + (component->GetNewerModel() ? "; a newer body" : "; a 3.3.5 body") : "nobody dressed";
}

static void CheckSame(const char* window, const CCharacterComponent* wanted, const char* what) {
    const std::string shown = TextOf(Window(window).m_component), other = TextOf(wanted);
    Check(shown == other && wanted, "%s, %s: %s", window, what, shown.c_str());

    if (shown != other) {
        Trace("  wanted: %s", other.c_str());
    }
}

static void CheckItem(const char* window, ITEM_SLOT slot, uint32_t display, const char* what) {
    const CCharacterComponent* component = Window(window).m_component;
    const uint32_t shown = component ? component->GetItemDisplay(slot) : 0;
    Check(component && shown == display, "%s, %s: the display %u is worn, %u is wanted", window, what, shown, display);
}

static void CheckEmpty(const char* window, const char* what) {
    Check(!Window(window).m_model && !Window(window).m_component, "%s shows nothing: %s", window, what);
}

// ---- What the scene does

static bool Display(const char* window, uint32_t display) {
    return Widgets().set_model_display(WidgetOf(window), display) == 1;
}

static bool Wear(const char* window, const ext_model_outfit* outfit) {
    return Widgets().set_model_outfit(WidgetOf(window), outfit) == 1;
}

static void Run(const char* window, const char* call) {
    RunLua((std::string(window) + ":" + call).c_str());
}

static uint32_t DisplayOfItem(uint32_t inventoryType, uint32_t nth) {
    return g_server.items[ItemEntryFor(inventoryType, nth, "Outfit Item")].displayId;
}

static uint32_t DisplayOfRace(uint32_t race, uint32_t sex) {
    const ChrRacesRec* row = g_chrRacesDB.GetRecord(static_cast<int32_t>(race));
    return row ? static_cast<uint32_t>(sex ? row->m_FemaleDisplayId : row->m_MaleDisplayId) : 0;
}

/// The display of shoulders with a model for each side.
static uint32_t ShouldersWithModels() {
    for (uint32_t nth = 41; nth < 400; nth++) {
        const uint32_t id = DisplayOfItem(INVTYPE_SHOULDERS, nth);
        ItemDisplayInfoRec display;

        if (g_itemDisplayInfoDB.GetRecord(static_cast<int32_t>(id), &display) && *display.m_modelName[0] && *display.m_modelName[1]) {
            return id;
        }
    }

    return 0;
}

/// A creature with clothes of its own, a helm among them.
static uint32_t DressedCreature() {
    if (const int asked = atoi(Option("model-worker", "0"))) {
        return static_cast<uint32_t>(asked);
    }

    for (int32_t i = 0; i < g_creatureDisplayInfoDB.GetNumRecords(); i++) {
        const CreatureDisplayRow* display = CreatureLooks::FindDisplay(g_creatureDisplayInfoDB.GetRecordByIndex(i)->m_ID);
        const CreatureExtraRow* extra = CreatureLooks::ExtraOf(display);

        if (extra && extra->raceId == 3 && extra->items[ITEMSLOT_HEAD] && extra->items[ITEMSLOT_CHEST] && CreatureLooks::ModelOf(*display)) {
            return static_cast<uint32_t>(g_creatureDisplayInfoDB.GetRecordByIndex(i)->m_ID);
        }
    }

    return 0;
}

static void MakeOutfit() {
    const uint32_t race = static_cast<uint32_t>(atoi(Option("model-race", "1"))), sex = static_cast<uint32_t>(atoi(Option("model-sex", "0")));
    s_outfit = { .struct_size = sizeof(ext_model_outfit), .display = DisplayOfRace(race, sex), .race = race, .sex = sex, .class_id = 1, .skin = 2, .face = 3, .hair_style = 4, .hair_colour = 3, .facial_hair = 2, .items = {} };
    // In the order of the message: head, shoulders, shirt, chest, waist, legs, feet, wrists, hands, back, tabard.
    static constexpr std::array TYPES = { INVTYPE_HEAD, INVTYPE_SHOULDERS, INVTYPE_BODY, INVTYPE_CHEST, INVTYPE_WAIST, INVTYPE_LEGS, INVTYPE_FEET, INVTYPE_WRISTS, INVTYPE_HANDS, INVTYPE_CLOAK };

    for (size_t i = 0; i < TYPES.size(); i++) {
        s_outfit.items[i] = DisplayOfItem(TYPES[i], 41);
    }

    s_outfit.items[1] = ShouldersWithModels();
    s_otherHelm = DisplayOfItem(INVTYPE_HEAD, 60);
    s_otherChest = DisplayOfItem(INVTYPE_CHEST, 60);
    s_triedChest = ItemEntryFor(INVTYPE_CHEST, 75, "Tried Chestpiece");
    g_server.items[s_triedChest].requiredLevel = 0;
    Check(s_outfit.display && s_otherHelm != s_outfit.items[0] && s_otherChest != s_outfit.items[3], "the clothes of the scene are there");
}

/// Somebody before the character, who faces it: clothes are only made for who is on the screen.
static Thing MakeNpc(uint32_t entry, const char* name, uint32_t display, float ahead, float side) {
    g_server.creatures[entry] = { .name = name, .displayId = display };
    return MakeUnit(entry, 1, name, PLACE[0] + ahead * std::cos(PLACE[3]) - side * std::sin(PLACE[3]), PLACE[1] + ahead * std::sin(PLACE[3]) + side * std::cos(PLACE[3]), PLACE[2], PLACE[3] + 3.14f).Set(F_UNIT_DISPLAYID, display).Set(F_UNIT_NATIVEDISPLAYID, display);
}

static void ShowWorld() {
    MakeOutfit();
    s_image = MakeNpc(940001, "Image", s_outfit.display, 2.5f, 0.0f).Set(static_cast<uint16_t>(F_UNIT + +CGUnitData::UNIT_FIELD_FLAGS_2), UNIT_FLAG2_MIRROR_IMAGE);
    s_worker = MakeNpc(940002, "Worker", DressedCreature(), 6.0f, 2.0f);
    Update().Create(s_image).Create(s_worker).Send();
}

/// The answer to the question of the client for the look of the image.
static void TellImage(const ext_model_outfit& outfit) {
    Out out;
    out.U64(s_image.guid).U32(outfit.display);

    for (const uint32_t number : { outfit.race, outfit.sex, outfit.class_id, outfit.skin, outfit.face, outfit.hair_style, outfit.hair_colour, outfit.facial_hair }) {
        out.U8(static_cast<uint8_t>(number));
    }

    out.U32(0);

    for (const uint32_t item : outfit.items) {
        out.U32(item);
    }

    out.Send(SMSG_MIRRORIMAGE_DATA);
}

static ext_model_outfit With(size_t place, uint32_t item) {
    ext_model_outfit outfit = s_outfit;
    outfit.items[place] = item;
    return outfit;
}

static void MakeWindows() {
    RunLua("OutfitPlain = CreateFrame('PlayerModel', 'OutfitPlain') OutfitPlain:SetWidth(300) OutfitPlain:SetHeight(400) OutfitPlain:SetPoint('LEFT', 60, 0) OutfitPlain:Hide()");
    RunLua("OutfitRoom = CreateFrame('DressUpModel', 'OutfitRoom') OutfitRoom:SetWidth(300) OutfitRoom:SetHeight(400) OutfitRoom:SetPoint('RIGHT', -60, 0) OutfitRoom:Show()");
}

static bool ImageAsksForItsLook() {
    return LinkSentCount(CMSG_GET_MIRROR_IMAGE_DATA) > 0;
}

// ---- The steps

static void CheckRefusals() {
    RunLua("OutfitFrame = CreateFrame('Frame', 'OutfitFrame') OutfitTabard = CreateFrame('TabardModel', 'OutfitTabard') OutfitModel = CreateFrame('Model', 'OutfitModel')");

    for (const char* const window : { "OutfitFrame", "OutfitTabard", "OutfitModel" }) {
        Check(!Display(window, s_outfit.display) && !Wear(window, &s_outfit) && !Wear(window, nullptr), "%s is no such window", window);
    }

    Check(!Widgets().set_model_display(0x123456789, s_outfit.display) && !Widgets().set_model_outfit(0, &s_outfit), "a widget that is not there");
    Check(!Display(ROOM, NOT_IN_A_FILE), "a display no file has");

    const auto refused = [](uint32_t ext_model_outfit::* number, uint32_t value) {
        ext_model_outfit outfit = s_outfit;
        outfit.*number = value;
        return !Wear(ROOM, &outfit);
    };
    Check(refused(&ext_model_outfit::struct_size, sizeof(ext_model_outfit) - 1) && refused(&ext_model_outfit::display, NOT_IN_A_FILE) && refused(&ext_model_outfit::display, 0), "an outfit too small, or for no display");
    Check(refused(&ext_model_outfit::race, 0) && refused(&ext_model_outfit::race, 9999) && refused(&ext_model_outfit::sex, 2) && refused(&ext_model_outfit::sex, 0xFFFFFFFF), "an outfit of no race or no sex");
}

static void StepsSameAsWorld(Script& script) {
    script.After(1000, "a mirror image and a creature with clothes come, and two windows are made", [] {
        ShowWorld();
        MakeWindows();
        CheckRefusals();
        CheckEmpty(ROOM, "after what was refused");
        Check(Wear(PLAIN, &s_outfit) && Display(PLAIN, s_outfit.display), "the clothes before the display, in a hidden window");
        CheckEmpty(PLAIN, "it is hidden");
        Check(Display(ROOM, s_outfit.display) && Wear(ROOM, &s_outfit), "the display before the clothes, while its model is read");
        Run(PLAIN, "Show()");
    });
    script.When("the client asks for the look of the image", ImageAsksForItsLook, 60000, [] {
        TellImage(With(0, s_otherHelm));
        TellImage(s_outfit);
    });
    script.When("all three are dressed", [] { return AllWorn(s_image); }, 60000);
    script.After(500, "they are the same", [] {
        Trace("the world: %s", TextOf(ComponentOf(s_image)).c_str());
        CheckSame(PLAIN, ComponentOf(s_image), "as in the world");
        CheckSame(ROOM, ComponentOf(s_image), "as in the world");
        CheckItem(ROOM, ITEMSLOT_HEAD, s_outfit.items[0], "the helm of the outfit");
        CheckItem(PLAIN, ITEMSLOT_CAPE, s_outfit.items[9], "the cloak of the outfit");
        Run(PLAIN, "Hide()");
        Run(ROOM, "Hide()");
        CheckEmpty(PLAIN, "hidden");
        CheckEmpty(ROOM, "hidden");
    });
    script.After(200, "both are shown again", [] {
        Run(PLAIN, "Show()");
        Run(ROOM, "Show()");
    });
    script.When("they are dressed again", BothWorn, 60000);
    script.After(300, "they are the same again", [] {
        CheckSame(PLAIN, ComponentOf(s_image), "shown again");
        CheckSame(ROOM, ComponentOf(s_image), "shown again");
    });
}

static void StepsChanges(Script& script) {
    script.After(100, "the clothes change", [] {
        const ext_model_outfit other = With(3, s_otherChest);
        s_before = Window(PLAIN).m_model;
        Check(Wear(PLAIN, &other) && Window(PLAIN).m_model == s_before, "the same model takes the other clothes");
        TellImage(other);
    });
    script.When("they are worn", [] { return IsWorn(PLAIN) && IsWorn(ComponentOf(s_image)); }, 60000);
    script.After(300, "the image changed the same way, and the clothes go", [] {
        CheckItem(PLAIN, ITEMSLOT_CHEST, s_otherChest, "the other chestpiece");
        CheckSame(PLAIN, ComponentOf(s_image), "in the other clothes");
        Check(Wear(PLAIN, nullptr) && Window(PLAIN).m_model && Window(PLAIN).m_model != s_before, "another model without the clothes");
        ext_model_outfit damaged = With(0, 0xFFFFFFFF);
        damaged.items[1] = NOT_IN_A_FILE;
        damaged.skin = damaged.face = damaged.hair_style = 255;
        damaged.hair_colour = damaged.facial_hair = 0xFFFFFFFF;
        damaged.class_id = 0x101;
        Check(Wear(ROOM, &damaged), "numbers no file has");
    });
    script.When("the other window is dressed", [] { return IsRead(PLAIN) && IsWorn(ROOM); }, 60000);
    script.After(300, "what there is is worn, and nothing of the former clothes", [] {
        CheckItem(ROOM, ITEMSLOT_CHEST, s_outfit.items[3], "the chestpiece among the damaged");
        CheckItem(ROOM, ITEMSLOT_HEAD, 0, "a damaged helm");
        Check(Window(ROOM).m_component->m_data.preferences.m_classId <= UINT8_MAX, "the class %u is a byte", Window(ROOM).m_component->m_data.preferences.m_classId);
        const std::string bare = BodyOf(*Window(ROOM).m_model);
        Check(bare.find("; 0 at 11; 0 at 6; 0 at 5") != std::string::npos, "neither helm nor shoulders hang: %s", bare.c_str());
        const CCharacterComponent* plain = Window(PLAIN).m_component;
        Check(!plain || !plain->GetItemDisplay(ITEMSLOT_CHEST), "nobody is dressed without clothes: %s", TextOf(plain).c_str());
        Check(Wear(PLAIN, &s_outfit) && Wear(ROOM, &s_outfit), "the clothes are given again");
        TellImage(s_outfit);
    });
    script.When("all are dressed", [] { return AllWorn(s_image); }, 60000);
}

static void StepsUnits(Script& script) {
    script.After(300, "a player of the same race and display takes the place", [] {
        CheckSame(PLAIN, ComponentOf(s_image), "dressed again");
        CheckSame(ROOM, ComponentOf(s_image), "dressed again");
        Run(PLAIN, "SetUnit('player')");
        Run(ROOM, "SetUnit('player')");
    });
    script.When("it is there", [] { return IsRead(PLAIN) && IsWorn(ROOM) && IsWorn(ComponentOf(g_server.player)); }, 60000);
    script.After(300, "it keeps its own clothes", [] {
        const CCharacterComponent& own = *ComponentOf(g_server.player);
        Check(!Window(PLAIN).m_component && BodyOf(*Window(PLAIN).m_model) == BodyOf(*own.m_data.model2), "the player as in the world: %s", BodyOf(*Window(PLAIN).m_model).c_str());
        Check(ClothesOf(*Window(ROOM).m_component) == ClothesOf(own), "the player in its clothes: %s", ClothesOf(*Window(ROOM).m_component).c_str());
        const std::string clothes = ClothesOf(own);
        Check(Wear(ROOM, nullptr) && Wear(ROOM, &s_outfit) && ClothesOf(*Window(ROOM).m_component) == clothes, "clothes that come and go do not touch it");
        Run(ROOM, "Hide()");
        Run(ROOM, "Show()");
    });
    script.When("it is there after a hide", [] { return IsWorn(ROOM); }, 60000, [] {
        Check(ClothesOf(*Window(ROOM).m_component) == ClothesOf(*ComponentOf(g_server.player)), "still the player");
        Run(PLAIN, "SetCreature(940001)");
        Run(ROOM, "SetCreature(940002)");
    });
    script.When("creatures take the place", [] { return AllWorn(s_worker); }, 60000);
    script.After(300, "the one of the display wears the clothes, the other its own", [] {
        CheckItem(PLAIN, ITEMSLOT_HEAD, s_outfit.items[0], "a creature of the display");
        CheckSame(ROOM, ComponentOf(s_worker), "a creature with clothes of its own");
        Check(Display(PLAIN, s_worker.Get(F_UNIT_DISPLAYID)), "the display of that creature");
    });
    script.When("it is there", [] { return IsWorn(PLAIN); }, 60000);
    script.After(300, "it wears its own clothes in a plain window too", [] {
        CheckSame(PLAIN, ComponentOf(s_worker), "the display of a creature with clothes");
        ServerTellItem(s_triedChest);
        Check(Display(ROOM, s_outfit.display), "the dressing room has the outfit again");
    });
}

/// Undress, TryOn and Dress over the clothes of a window that wears `head`.
static void StepsTryOn(Script& script) {
    script.When("it is worn", [] { return IsWorn(ROOM); }, 60000, [] {
        Run(ROOM, "Undress()");
        CheckItem(ROOM, ITEMSLOT_HEAD, 0, "undressed");
        RunLua(("OutfitRoom:TryOn(" + std::to_string(s_triedChest) + ")").c_str());
    });
    script.When("it is worn again", [] { return IsWorn(ROOM); }, 60000);
    script.After(300, "the item is tried on, then the clothes come back", [] {
        CheckItem(ROOM, ITEMSLOT_CHEST, g_server.items[s_triedChest].displayId, "tried on");
        Run(ROOM, "Dress()");
        CheckItem(ROOM, ITEMSLOT_HEAD, s_outfit.items[0], "dressed again");
        CheckItem(ROOM, ITEMSLOT_CHEST, s_outfit.items[3], "dressed again");
    });
}

static void StepsNoRaceOfPlayers(Script& script) {
    script.When("the outfit is there", [] { return IsWorn(ROOM); }, 60000, [] {
        // The goblins: a race with a row, that no player has.
        ext_model_outfit goblin = s_outfit;
        goblin.race = 9;
        goblin.sex = 0;
        goblin.display = DisplayOfRace(9, 0);
        Check(goblin.display && Wear(ROOM, &goblin) && Display(ROOM, goblin.display), "the display %u of a race no player has", goblin.display);
    });
    script.When("it is read", [] { return IsRead(ROOM) && Window(ROOM).m_component; }, 60000);
    StepsTryOn(script);
}

static void StepsScripts(Script& script) {
    script.After(300, "a script empties the windows", [] {
        Run(PLAIN, "ClearModel()");
        CheckEmpty(PLAIN, "ClearModel");
        Run(PLAIN, "Hide()");
        Run(PLAIN, "Show()");
        CheckEmpty(PLAIN, "ClearModel, then a hide");
        Check(Display(ROOM, 0), "no display");
        CheckEmpty(ROOM, "no display");
        Check(Wear(ROOM, &s_outfit) && Display(ROOM, s_outfit.display), "the display again");
        Run(ROOM, "SetModel('Creature\\\\Wolf\\\\Wolf.m2')");
        Check(!Window(ROOM).m_component, "the model of a script is not dressed");
        Check(Wear(ROOM, nullptr) && Wear(ROOM, &s_outfit) && !Window(ROOM).m_component, "nor by clothes that come later");
        RunLua(("ToggleCharacter('PaperDollFrame') DressUpItemLink('item:" + std::to_string(s_triedChest) + ":0:0:0:0:0:0:0')").c_str());
    });
    script.When("the character sheet and the dressing room are there", [] { return IsRead("CharacterModelFrame") && IsWorn("DressUpModel"); }, 60000);
    script.After(300, "they show the character", [] {
        const CCharacterComponent& own = *ComponentOf(g_server.player);
        Check(!Window("CharacterModelFrame").m_component && BodyOf(*Window("CharacterModelFrame").m_model) == BodyOf(*own.m_data.model2), "the character sheet: %s", BodyOf(*Window("CharacterModelFrame").m_model).c_str());
        CheckItem("DressUpModel", ITEMSLOT_CHEST, g_server.items[s_triedChest].displayId, "the item of the dressing room");
        CheckItem("DressUpModel", ITEMSLOT_PANTS, own.GetItemDisplay(ITEMSLOT_PANTS), "the rest of the dressing room");
        RunLua("HideUIPanel(DressUpFrame) HideUIPanel(CharacterFrame)");
    });
}

/// What the next OnUpdateModel of a window does, once.
static void Once(const char* window, const char* call) {
    Run(window, (std::string("SetScript('OnUpdateModel', function(self) self:SetScript('OnUpdateModel', nil) self:") + call + " end)").c_str());
}

/// A script that runs as a model is put in place, or is drawn, and puts something else there. The model is in memory: it runs at once.
static void StepsNested(Script& script) {
    script.After(300, "a script shows the character as a display is put in place", [] {
        Check(Display(PLAIN, s_outfit.display) && Wear(ROOM, nullptr) && Display(ROOM, s_outfit.display) && Wear(ROOM, &s_outfit), "both show the display");
    });
    script.When("its model is read", [] { return IsRead(PLAIN) && IsWorn(ROOM); }, 60000, [] {
        const CGCharacterModelBase& room = Window(ROOM);
        Once(ROOM, "SetUnit('player')");
        Check(Display(ROOM, s_outfit.display), "the display is asked for");
        Check(room.m_unitGuid.m_guid == g_server.player.guid, "the script ran inside the call");
        Check(room.m_component && room.m_component->m_data.model2 == room.m_model && ClothesOf(*room.m_component) == ClothesOf(*ComponentOf(g_server.player)), "what the script showed is dressed, and stays: %s", TextOf(room.m_component).c_str());
        Once(PLAIN, "ClearModel()");
        Check(Display(PLAIN, s_outfit.display), "a display a script takes away at once");
        CheckEmpty(PLAIN, "taken away inside the call");
        Once(ROOM, "ClearModel()");
    });
    script.After(300, "a script emptied a window as it was drawn", [] { CheckEmpty(ROOM, "taken away as it was drawn"); });
}

/// A player asked for before it is there: the display stays to be seen, and nothing dresses it.
static void StepsUnitOutOfRange(Script& script) {
    script.After(100, "the outfit is there again", [] { Check(Wear(ROOM, &s_outfit) && Display(ROOM, s_outfit.display), "the outfit"); });
    script.When("it is worn", [] { return IsWorn(ROOM); }, 60000, [] {
        s_absent = MakePlayer(6400, "Absent", PLACE[0] + 5.0f, PLACE[1] + 3.0f, PLACE[2], PLACE[3]);
        CGCharacterModelBase& room = Window(ROOM);
        s_before = room.m_model;
        room.RefreshUnit(WOWGUID{ s_absent.guid });
        Run(ROOM, "Dress()");
        Check(Wear(ROOM, nullptr) && Wear(ROOM, &s_outfit) && room.m_model == s_before, "the model stays as it was while the player is not there");
        Update().Create(s_absent).Send();
    });
    script.When("the player is there", [] { return IsWorn(ComponentOf(s_absent)); }, 60000, [] {
        Check(Wear(ROOM, nullptr) && Wear(ROOM, &s_outfit) && Window(ROOM).m_model == s_before, "clothes that come and go still do nothing");
        Run(ROOM, "Dress()");
        Check(Window(ROOM).m_model != s_before, "Dress shows the player");
    });
    script.When("it is dressed", [] { return IsWorn(ROOM); }, 60000, [] {
        Check(ClothesOf(*Window(ROOM).m_component) == ClothesOf(*ComponentOf(s_absent)), "the player in its own clothes: %s", ClothesOf(*Window(ROOM).m_component).c_str());
    });
}

// ---- An animation that is held, a model that is told ready, and one that is kept

static const uint32_t DANCE = 69;
static std::vector<uint64_t> s_told;
static bool s_toldInOrder;
static bool s_lost;

static void OnReady(uint64_t widget) {
    CGCharacterModelBase* window = static_cast<CGCharacterModelBase*>(ExtensionTables::WidgetObject(widget));
    s_told.push_back(widget);
    s_toldInOrder = s_toldInOrder && window && window->m_model && window->IsDrawable() && window->m_camera && (!window->m_component || IsWorn(window->m_component));
}

static size_t Told(const char* window) {
    return static_cast<size_t>(std::ranges::count(s_told, WidgetOf(window)));
}

static uint32_t s_drawnUntold;
static const CM2Model* s_former; // Told already.

/// After each picture: whether a window drew a model nobody had been told of. The files of the clothes are read by then: a helm
/// that is not does not hold its body back.
static int32_t LookForUntold(const void*, void*) {
    for (const char* const name : { PLAIN, ROOM }) {
        const CGCharacterModelBase& window = Window(name);
        const bool isDrawn = window.m_model && window.IsVisible() && window.m_camera && window.m_model->IsDrawable(0, 0) && window.m_model->m_shownStamp == window.m_model->m_scene->m_frameStamp;
        s_drawnUntold += isDrawn && !Told(name) && window.m_model != s_former;
    }

    return 1;
}

static uint32_t Played(const char* window) {
    CM2Model* model = Window(window).m_model;
    return model && model->IsLoaded(0, 0) ? model->GetBoneSequenceId(M2_KEY_BONE_NONE) : 0xFFFFFFFF;
}

static bool Hold(const char* window, int32_t animation, int32_t variation) {
    return Widgets().set_model_animation(WidgetOf(window), animation, variation) == 1;
}

static bool Keep(const char* window, bool keep) {
    return Widgets().keep_model(WidgetOf(window), keep) == 1;
}

static uint32_t NumberOf(const char* global) {
    lua_State* L = FrameScript_GetContext();
    lua_getfield(L, LUA_GLOBALSINDEX, global);
    const uint32_t number = static_cast<uint32_t>(lua_tonumber(L, -1));
    lua_pop(L, 1);
    return number;
}

static uint32_t FramesDrawn() {
    return NumberOf("HeldFrames");
}

static void StepsHeld(Script& script) {
    script.After(300, "an animation is held, and the extension waits for the models", [] {
        for (const char* const window : { "OutfitFrame", "OutfitTabard", "OutfitModel" }) {
            Check(!Hold(window, DANCE, -1) && !Keep(window, true), "%s is no such window", window);
        }

        Check(!Hold(ROOM, -2, -1) && !Hold(ROOM, 0x10000, -1) && !Hold(ROOM, DANCE, -2) && !Hold(ROOM, DANCE, 0x10000), "numbers no file can have");
        s_told.clear();
        s_toldInOrder = true;
        s_lost = false;
        s_drawnUntold = 0;
        EventRegisterEx(EVENT_ID_PAINT, LookForUntold, nullptr, EVENT_PRIORITY_BELOW_NORMAL);
        Check(Widgets().set_model_ready(OnReady) == 1, "the extension waits");
        Run(PLAIN, "Show()");
        Run(ROOM, "Show()");
        Check(Hold(PLAIN, DANCE, 0) && Wear(PLAIN, &s_outfit) && Display(PLAIN, s_outfit.display), "the animation before the display");
        Check(Display(ROOM, s_outfit.display) && Hold(ROOM, DANCE, -1), "the animation after the display");
        Check(s_told.empty(), "nobody is told inside a call");
        RunLua("HeldFrames = 0 OutfitPlain:SetScript('OnUpdateModel', function(self) HeldFrames = HeldFrames + 1 end)");
    });
    script.When("both are told ready", [] { return Told(PLAIN) && Told(ROOM); }, 60000, [] {
        Check(s_toldInOrder, "each was dressed and had its camera when it was told");
        Check(!s_drawnUntold, "neither was drawn before it was told: %u", s_drawnUntold);
        EventUnregisterEx(EVENT_ID_PAINT, LookForUntold, nullptr, 0xFFFFFFFF);
        RunLua("HeldFrames = 0");
    });
    script.When("a hundred frames are drawn", [] {
        s_lost = s_lost || Played(PLAIN) != DANCE || Played(ROOM) != DANCE;
        return FramesDrawn() > 100;
    }, 60000, [] {
        Check(!s_lost, "the animation is held: %u and %u", Played(PLAIN), Played(ROOM));
        Check(Told(PLAIN) == 1 && Told(ROOM) == 1, "each is told once");
        Run(PLAIN, "SetRotation(1)");
        Check(Played(PLAIN) == DANCE, "a turn does not end it");
        // Its keys may be in a file of their own: it is looked at in the next step.
        Run(PLAIN, "SetSequence(60)");
        // Another display before the present one could be told of again, twice.
        Check(Display(ROOM, s_worker.Get(F_UNIT_DISPLAYID)) && Display(ROOM, s_outfit.display) && Display(ROOM, s_worker.Get(F_UNIT_DISPLAYID)), "other displays, one after the other");
        RunLua("HeldFrames = 0");
    });
    script.When("the last one is ready", [] { return Told(ROOM) > 1 && FramesDrawn() > 20; }, 60000, [] {
        Check(Told(ROOM) == 2 && Window(ROOM).m_model->IsLoaded(0, 0) && IsWorn(ROOM), "it is told for the last one only");
        Check(Played(ROOM) == DANCE, "the other display plays the same animation");
        Check(Played(PLAIN) == 60, "what a script plays stays: %u", Played(PLAIN));
        Check(Hold(PLAIN, -1, -1) && Hold(ROOM, -1, -1), "no animation is held any more");
        RunLua("HeldFrames = 0");
    });
    script.When("a few frames are drawn", [] { return FramesDrawn() > 5; }, 60000, [] { Check(Played(PLAIN) == 0 && Played(ROOM) == 0, "both stand: %u and %u", Played(PLAIN), Played(ROOM)); });
}

/// A model in memory, put in by the last scripts before the picture, is ready at once: it is told before that very picture.
static void StepsPutLate(Script& script) {
    script.After(100, "a window shows a file", [] {
        std::erase(s_told, WidgetOf(PLAIN));
        Run(PLAIN, "SetModel('Creature\\\\Wolf\\\\Wolf.m2')");
    });
    script.When("it is told", [] { return Told(PLAIN) == 1; }, 60000, [] {
        std::erase(s_told, WidgetOf(PLAIN));
        s_drawnUntold = 0;
        EventRegisterEx(EVENT_ID_PAINT, LookForUntold, nullptr, EVENT_PRIORITY_BELOW_NORMAL);
        Run(PLAIN, "SetScript('OnUpdate', function(self) self:SetScript('OnUpdate', nil) self:SetModel('Creature\\\\Wolf\\\\Wolf.m2') end)");
        Check(!Told(PLAIN), "the script did not run yet");
        // Until the script runs the former one is drawn, which was told.
        s_former = Window(PLAIN).m_model;
    });
    script.When("the same file again is told", [] { return Told(PLAIN) == 1; }, 60000, [] {
        Check(!s_drawnUntold, "it was not drawn before: %u", s_drawnUntold);
        EventUnregisterEx(EVENT_ID_PAINT, LookForUntold, nullptr, 0xFFFFFFFF);
        s_former = nullptr;
    });
}

static void StepsKept(Script& script) {
    script.After(100, "a window is kept, and hidden with its model", [] {
        s_told.clear();
        s_before = Window(ROOM).m_model;
        Check(Keep(ROOM, true) && Hold(ROOM, DANCE, -1), "it is kept");
        Run(ROOM, "Hide()");
        Check(Window(ROOM).m_model == s_before && Window(ROOM).m_component, "hiding leaves the model, dressed");
        Run(ROOM, "Show()");
        Check(Window(ROOM).m_model == s_before, "it is the same one");
    });
    script.When("it plays what was asked", [] { return Played(ROOM) == DANCE; }, 60000, [] {
        Check(Window(ROOM).m_model == s_before && Told(ROOM) == 0, "it is the same one still, not told again");
        Run(ROOM, "Hide()");
        Check(Played(ROOM) == DANCE, "hiding does not end it");
        Check(Display(ROOM, s_outfit.display) && Window(ROOM).m_model && Window(ROOM).m_model != s_before, "a display asked of the hidden window is made at once");
        Check(Wear(ROOM, &s_outfit), "its clothes");
        s_before = Window(ROOM).m_model;
    });
    script.When("it is told while hidden", [] { return Told(ROOM) == 1; }, 60000, [] {
        Check(s_toldInOrder && !Window(ROOM).IsVisible() && IsWorn(ROOM), "it was dressed and had its camera");
        Run(ROOM, "Show()");
        Check(Window(ROOM).m_model == s_before && IsWorn(ROOM), "it is shown at once");
        CheckItem(ROOM, ITEMSLOT_HEAD, s_outfit.items[0], "a kept window");
        Run(ROOM, "Hide()");
        Run(ROOM, "SetUnit('player')");
        CheckEmpty(ROOM, "a unit is asked of the kept window");
        Run(ROOM, "Show()");
        Check(Window(ROOM).m_model, "the unit is made as it is shown");
        Run(ROOM, "Hide()");
        CheckEmpty(ROOM, "the model of a unit is not kept");
        Check(Display(ROOM, s_outfit.display) && Window(ROOM).m_model && Keep(ROOM, false), "a display, then the window is not kept any more");
        CheckEmpty(ROOM, "hidden and not kept");
        Check(Widgets().set_model_ready(nullptr) == 1 && !ExtensionTables::g_modelReady, "the extension waits no more");
        Run(ROOM, "Show()");
        RunLua("OutfitPlain:SetScript('OnUpdateModel', nil)");
    });
}

static std::string s_buttons;

static void OnButton(uint64_t widget, uint32_t button, int down) {
    const char* name = Widgets().name(widget);

    if (button == 2 && down) {
        CGGameUI::ClearCursor(1, 0);
    }

    s_buttons += std::string(name ? name : "none") + (down ? "+" : "-") + std::to_string(button) + " ";
}

static void ClickHidden(MOUSEBUTTON button) {
    EVENT_DATA_MOUSE data = {};
    data.mode = MOUSE_MODE_RELATIVE;
    data.button = button;
    data.buttonState = button;
    data.time = ClockNow();
    EventQueuePost(nullptr, EVENT_ID_MOUSEDOWN, &data, sizeof(data));
    data.buttonState = 0;
    EventQueuePost(nullptr, EVENT_ID_MOUSEUP, &data, sizeof(data));
}

/// The mouse is hidden, as when it turns the camera. The world has it even if it takes no mouse, but for the press that empties
/// the cursor, which the extension empties first.
static void StepsButtons(Script& script) {
    script.After(100, "two buttons are pressed and released while the mouse is hidden", [] {
        Check(Widgets().set_mouse_button(OnButton) == 1, "the extension is told of the buttons");
        RunLua("WorldHeard = 0 WorldFrame:HookScript('OnMouseDown', function() WorldHeard = WorldHeard + 1 end) WorldFrame:HookScript('OnMouseUp', function() WorldHeard = WorldHeard + 10 end) WorldFrame:EnableMouse(false)");
        CGGameUI::m_cursorItemType = UICURSOR_MONEY;
        CGGameUI::m_cursorMoney = 1;
        ClickHidden(MOUSE_BUTTON_LEFT);
        ClickHidden(MOUSE_BUTTON_RIGHT);
    });
    script.When("both are told", [] { return s_buttons.find("-2") != std::string::npos; }, 10000, [] {
        Check(s_buttons == "WorldFrame+1 WorldFrame-1 WorldFrame+2 WorldFrame-2 ", "the world has the buttons: %s", s_buttons.c_str());
        Check(NumberOf("WorldHeard") == 21, "it got one press and two releases: %u", NumberOf("WorldHeard"));
        Check(!CGGameUI::m_cursorMoney, "the cursor is empty");
        Check(Widgets().set_mouse_button(nullptr) == 1, "the extension is told no more");
        RunLua("WorldFrame:EnableMouse(true)");
    });
}

/// The window with the creature, once the table answers nothing any more.
static const CGCharacterModelBase* s_gone;

static void StepsGone(Script& script) {
    script.After(300, "the DLL goes, while one window has a display and the other a creature", [] {
        Check(Hold(ROOM, DANCE, -1) && Keep(ROOM, true) && Widgets().set_model_ready(OnReady), "an animation, a model that is kept, a function");
        Check(Display(PLAIN, s_outfit.display) && Wear(PLAIN, &s_outfit) && Wear(ROOM, &s_outfit), "both are given clothes");
        Run(ROOM, "SetCreature(940001)");
        // The table answers nothing any more once it went.
        const CGCharacterModelBase& plain = Window(PLAIN);
        const CGCharacterModelBase& room = Window(ROOM);
        s_gone = &room;
        ExtensionTables::WidgetsForget();
        Check(!ExtensionTables::g_modelReady, "nobody waits for a model");
        Check(!plain.m_model && !plain.m_component, "its display is gone");
        Check(room.m_model && (!room.m_component || !room.m_component->GetItemDisplay(ITEMSLOT_HEAD)), "the creature stays, without the clothes");
        Run(PLAIN, "Hide()");
        Run(PLAIN, "Show()");
        Check(!plain.m_model, "nor is it there after a hide");
    });
    script.When("the creature is there", [] { return s_gone->m_model->IsLoaded(0, 1) != 0; }, 60000);
    script.After(300, "it stands, and is not kept", [] {
        const uint32_t played = s_gone->m_model->GetBoneSequenceId(M2_KEY_BONE_NONE);
        Check(played == 0, "it stands: %u", played);
        Run(ROOM, "Hide()");
        Check(!s_gone->m_model && !s_gone->m_component, "a hidden window is empty");
        Run(ROOM, "Show()");
        // Somebody dressed is in a window as the character leaves.
        Run(ROOM, "SetUnit('player')");
    });
}

static void SceneModelOutfits(Script& script) {
    BuildPlayer(0, 1519, PLACE[0], PLACE[1], PLACE[2], PLACE[3]);
    StepsEnterWorld(script);
    StepsSameAsWorld(script);
    StepsChanges(script);
    StepsUnits(script);
    StepsTryOn(script);
    StepsNoRaceOfPlayers(script);
    StepsScripts(script);
    StepsNested(script);
    StepsUnitOutOfRange(script);
    StepsHeld(script);
    StepsPutLate(script);
    StepsKept(script);
    StepsButtons(script);
    StepsGone(script);
    StepsLogout(script);
    StepsQuit(script);
}

static SceneEntry s_modelOutfits("model-outfits", "windows that show a creature in the clothes an extension gives, next to the same creature in the world", SceneModelOutfits);

static void SceneModelOutfitShow(Script& script) {
    BuildPlayer(0, 1519, PLACE[0], PLACE[1], PLACE[2], PLACE[3]);
    StepsEnterWorld(script);
    script.After(1000, "the image comes, and the two windows", [] {
        ShowWorld();
        MakeWindows();
        Check(Wear(PLAIN, &s_outfit) && Display(PLAIN, s_outfit.display) && Wear(ROOM, &s_outfit) && Display(ROOM, s_outfit.display), "both have the outfit");
        Run(PLAIN, "Show()");
        RunLua("CameraZoomIn(50) UIParent:Hide()");
    });
    script.When("the client asks for the look of the image", ImageAsksForItsLook, 60000, [] { TellImage(s_outfit); });
    script.When("all three are dressed", [] { return AllWorn(s_image); }, 60000, [] {
        Trace("the world: %s", TextOf(ComponentOf(s_image)).c_str());
        CheckSame(PLAIN, ComponentOf(s_image), "as in the world");
        CheckSame(ROOM, ComponentOf(s_image), "as in the world");
    });
    script.After(static_cast<uint32_t>(atoi(Option("model-hold", "20000"))), "it was held for the picture", [] {});
    StepsLogout(script);
    StepsQuit(script);
}

static SceneEntry s_modelOutfitShow("model-outfit-show", "the creature and the two windows of model-outfits, held for a picture", SceneModelOutfitShow);
