#include "tools/scripted-world/ScriptedWorld.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <map>
#include <sstream>
#include <string>
#include <vector>
#include "engine/math/crandom.h"
#include "engine/models/M2Model.h"
#include "engine/models/M2Scene.h"
#include "engine/models/M2Shared.h"
#include "engine/ui/widgets/CSimpleModel.h"
#include "game/data/Tables.h"
#include "game/data/db2/CreatureLooks.h"
#include "game/data/records/ItemDisplayInfoRec.h"
#include "game/data/records/ItemRec.h"
#include "game/data/Types.h"
#include "game/entities/appearance/CharacterComponent.h"
#include "game/entities/appearance/Types.h"
#include "game/entities/units/Types.h"
#include "game/network/Types.h"
#include "game/network/client-services/Types.h"
#include "game/ui/character-select/CharacterCreation.h"
#include "game/ui/character-select/CharacterSelection.h"
#include "game/ui/character-select/CSimpleModelFFX.h"
#include "game/ui/login/CGlueMgr.h"
#include "game/ui/login/Types.h"
#include "tools/scripted-world/StageCalls.h"

// What hangs where is looked at in the models themselves.
#define private public
#include "game/ui/model-frames/ModelStage.h"
#undef private

// Scene "creation": a stage on the screen where a character is made. Every race and both sexes under a camera that moves, with a
// wolf in the hand, moved, half transparent and hidden; weapons and clothes; what scripts do meanwhile; and all of it given
// back, down to the message the server gets.
//
// Scene "creation-show": that screen in pictures, in Screenshots. For each of -creation-people <race>:<sex>:<class>/..., the
// numbers of the tables, the same clock and the same random numbers in every run, so that two programs can be compared pixel by
// pixel. By itself as the client alone draws it; -creation-stage 1 puts a stage there, with a camera and weapons.

static ArgumentEntry s_peopleGiven("creation-people");
static ArgumentEntry s_stageGiven("creation-stage");
static ArgumentEntry s_blurGiven("creation-blur");

static const float PLACE[4] = { -8833.38f, 628.63f, 94.01f, 0.6f };
static constexpr const char* WOLF = "Creature\\Wolf\\Wolf.mdx";
static constexpr const char* BEAR = "Creature\\Bear\\Bear.mdx";
static constexpr const char* FIRE = "Spells\\Fireball_Missile_High.mdx";
static constexpr uint32_t RIGHT_HAND = MODEL_ATTACHMENT_ID::ATTACH_HANDR, LEFT_HAND = MODEL_ATTACHMENT_ID::ATTACH_HANDL, ARM = MODEL_ATTACHMENT_ID::ATTACH_SHIELD;
static constexpr uint16_t WALK = 4;

static const ext_stages_api& s_api = ExtensionTables::g_stages;

struct Person {
    int32_t race;
    uint32_t sex;
    int32_t classId;
};

// ---- The screen

static CSimpleModelFFX& Frame() {
    return *CCharacterCreation::m_charCustomizeFrame;
}

static CM2Model* Background() {
    return CCharacterCreation::m_charCustomizeFrame ? Frame().m_model : nullptr;
}

static CM2Model* Character() {
    return CCharacterCreation::m_character ? CCharacterCreation::m_character->m_data.model2 : nullptr;
}

/// Both are read, with what hangs on them.
static bool IsReady() {
    return Background() && Character() && Background()->IsDrawable(0, 1) && Character()->IsDrawable(0, 1);
}

static bool AtCreation() {
    std::string screen;
    return LuaGlobal("CURRENT_GLUE_SCREEN", screen) && screen == "charcreate" && Character();
}

/// As the buttons of the screen do.
static void Select(const Person& person) {
    for (uint32_t i = 0; i < CCharacterCreation::m_races.Count(); i++) {
        if (CCharacterCreation::m_races[i] == person.race) {
            CCharacterCreation::SetSelectedRace(i);
        }
    }

    CCharacterCreation::SetSelectedSex(person.sex);
    CCharacterCreation::SetSelectedClass(person.classId);
    RunLua("SetCharacterRace(GetSelectedRace())");
}

static void StepsToCreation(Script& script) {
    BuildPlayer(0, 1519, PLACE[0], PLACE[1], PLACE[2], PLACE[3]);
    StepsLogin(script);
    script.When("the character list is there", AtCharacterList, 60000, [] {
        uint64_t stage = 0;
        Check(!s_api.open(WidgetOf("CharacterCreate"), &stage) && !stage, "no stage on a screen that is not shown");
        g_rndSeed.SetSeed(12345);
        RunLua("SetGlueScreen('charcreate') CharacterCreateNameEdit:ClearFocus()");
    });
}

static void StepsBack(Script& script) {
    script.After(1500, "back to the list", [] { RunLua("SetGlueScreen('charselect')"); });
    script.When("the character list is there again", AtCharacterList, 60000);
}

// ---- What is told, and what is asked

static std::map<uint64_t, uint32_t> s_ready;
static uint64_t s_stage, s_background, s_character, s_wolf;
static void (*s_whenTold)(uint64_t model);

static void OnTold(uint64_t model, uint32_t what, int32_t) {
    s_ready[model] += what == EXT_STAGE_READY;

    if (s_whenTold) {
        std::exchange(s_whenTold, nullptr)(model);
    }
}

static ModelStage* StageShown() {
    return static_cast<ModelStage*>(Frame().GetStage());
}

static CM2Model* ModelOf(uint64_t number) {
    return StageShown()->m_models.at(number).m_model;
}

static bool OpenStage() {
    s_stage = s_background = s_character = 0;
    return s_api.open(WidgetOf("CharacterCreate"), &s_stage) && s_api.client_model(s_stage, EXT_STAGE_BACKGROUND, &s_background) && s_api.client_model(s_stage, EXT_STAGE_CHARACTER, &s_character) && s_api.set_told(OnTold);
}

static bool LookFrom(float x, float y, float z, float targetZ) {
    const ext_stage_camera camera = { .struct_size = sizeof(ext_stage_camera), .x = x, .y = y, .z = z, .target_x = 0.0f, .target_y = 0.0f, .target_z = targetZ, .roll = 0.0f, .field_of_view = 0.9f, .near_clip = 0.1f, .far_clip = 500.0f };
    return s_api.set_camera(s_stage, &camera) == 1;
}

/// The display of the first item of a type with a model, and a row whose name holds this text.
static uint32_t DisplayOf(uint32_t type, const char* text) {
    for (const ItemRec& item : g_table<ItemRec>.Rows()) {
        const ItemDisplayInfoRec* row = g_table<ItemDisplayInfoRec>.Find(item.m_displayInfoID);

        if (static_cast<uint32_t>(item.m_inventoryType) == type && item.m_displayInfoID > 0 && row && strstr(row->m_modelName[0], text)) {
            return static_cast<uint32_t>(item.m_displayInfoID);
        }
    }

    return 0;
}

static ext_stage_clothes Clothes() {
    static constexpr uint32_t TYPES[] = { INVTYPE_HEAD, INVTYPE_SHOULDERS, INVTYPE_BODY, INVTYPE_CHEST, INVTYPE_WAIST, INVTYPE_LEGS, INVTYPE_FEET, INVTYPE_WRISTS, INVTYPE_HANDS };
    ext_stage_clothes clothes = { .struct_size = sizeof(ext_stage_clothes) };

    for (size_t i = 0; i < std::size(TYPES); i++) {
        clothes.items[i] = g_server.items[ItemEntryFor(TYPES[i], 41, "Shown Item")].displayId;
    }

    return clothes;
}

/// The file of what the client hung on a point, or nothing.
static std::string HeldOn(const CM2Model& body, uint32_t point) {
    for (const CM2Model* child = body.m_attachList; child; child = child->m_attachNext) {
        const bool isOfStage = StageShown() && std::ranges::any_of(StageShown()->m_models, [child](const auto& entry) { return entry.second.m_model == child; });

        if (child->m_attachmentId == point && !isOfStage) {
            return child->m_shared->m_fileName;
        }
    }

    return {};
}

/// All the client's character wears and holds.
static std::string Worn() {
    std::string worn;

    for (uint32_t slot = 0; slot < NUM_ITEM_SLOT; slot++) {
        worn += std::to_string(CCharacterCreation::m_character->GetItemDisplay(static_cast<ITEM_SLOT>(slot))) + " ";
    }

    return worn + "hands " + HeldOn(*Character(), RIGHT_HAND) + "," + HeldOn(*Character(), LEFT_HAND) + "," + HeldOn(*Character(), ARM);
}

/// How the client has its two models.
static std::string StateOf(const CM2Model& model) {
    char text[256];
    const C44Matrix& at = model.m_worldTransform;
    // Those of a model that hangs nowhere are set for each picture.
    const uint32_t shown = M2_FLAGS::M2_ATTACHED_DRAW_AND_PARTICLES_MASK;
    snprintf(text, sizeof(text), "%.3f %.3f %.3f %.3f at %.3f %.3f %.3f, alpha %.2f, flags %x, on %u of %s, plays %u", at.a0, at.a1, at.b0, at.c2, at.d0, at.d1, at.d2, model.m_fadeAlpha, model.m_runtimeFlags & shown, model.m_attachParent ? model.m_attachmentId : 999, model.m_attachParent ? model.m_attachParent->m_shared->m_fileName : "nothing", model.m_bones[0].sequence.m_sequenceIndex);
    return text;
}

static std::string StateOfScreen() {
    return StateOf(*Background()) + "\n" + StateOf(*Character()) + "\n" + Worn();
}

// ---- Scene "creation"

static std::string s_stock;
static uint32_t s_frames;

/// Waits for so many frames, and says what each must be like.
static void Frames(Script& script, const char* text, uint32_t count, bool (*look)(), std::function<void()> then) {
    script.After(0, "the frames are counted", [] { s_frames = 0; });
    script.When(text, [count, look, text] {
        if (look && !look()) {
            Check(false, "%s: frame %u is not as it should be", text, s_frames);
        }

        return ++s_frames > count;
    }, 60000, std::move(then));
}

/// The character is asked for, and the server says the name is taken.
static void StepsMake(Script& script, const char* text) {
    script.After(500, text, [] { CCharacterCreation::CreateCharacter("Testor"); });
    script.When("the server has it", [] { return CGlueMgr::m_idleState == IDLE_CREATE_CHARACTER; }, 10000, [] { Out().U8(CHAR_CREATE_NAME_IN_USE).Send(SMSG_CHAR_CREATE); });
    script.When("the screen goes on", [] { return CGlueMgr::m_idleState == IDLE_NONE; }, 10000, [] { RunLua("GlueDialog:Hide()"); });
}

static float LengthOf(const C44Matrix& matrix) {
    return std::hypot(matrix.a0, matrix.a1, matrix.a2);
}

/// The size told of the point where the character stands is the one it is drawn with, its own aside.
static void CheckSize(int32_t race, uint32_t sex) {
    ext_stage_point at = { .struct_size = sizeof(ext_stage_point) };
    Check(s_api.point(s_background, ARM, &at) == 1, "the background has the point");
    const float drawn = LengthOf(Character()->GetAnimatedWorldTransform()), own = LengthOf(Character()->m_worldTransform);
    Check(at.scale > 0.0f && own > 0.0f && std::fabs(drawn / own - at.scale) < 1e-3f, "race %d, sex %u: the point says %.4f, the character is drawn %.4f times its file, by itself %.4f", race, sex, at.scale, drawn, own);
}

static void StepsOpen(Script& script) {
    script.When("the screen is there", AtCreation, 60000, [] { Select({ RACE_HUMAN, 0, CLASS_WARRIOR }); });
    script.When("both are read", IsReady, 60000);
    StepsMake(script, "a character is made without a stage");
    script.After(500, "a stage opens", [] {
        s_stock = StateOfScreen();
        Trace("the client alone:\n%s", s_stock.c_str());
        Check(OpenStage(), "the screen shows a stage, with both models of the client");
        uint64_t again = 0;
        Check(!s_api.open(WidgetOf("CharacterCreate"), &again) && s_api.client_model(s_stage, EXT_STAGE_CHARACTER, &again) && again == s_character && s_background != s_character, "one stage, and a number that stays");
        Check(!s_api.client_model(s_stage, 0, &again) && !s_api.client_model(s_stage, 3, &again), "there are two");
        Check(!s_api.remove(s_background, 0) && !s_api.remove(s_character, EXT_STAGE_LET_END), "they are not to be removed");
        Check(!Put(s_background, On(s_character, RIGHT_HAND)) && !Put(s_character, On(s_character, RIGHT_HAND)), "the background stands on nothing, and nothing on itself");
        Check(Put(s_character, On(s_background, ARM)), "the character where it was");
        Check(s_ready.empty(), "nobody is told inside a call");
    });
    Frames(script, "a stage without anything asked of it", 10, nullptr, [] {
        Check(s_ready[s_background] == 1 && s_ready[s_character] == 1, "both are told ready once: %u and %u", s_ready[s_background], s_ready[s_character]);
        const std::string state = StateOfScreen();
        Check(state == s_stock, "nothing changed:\n%s", state.c_str());
        CheckSize(RACE_HUMAN, 0);
        s_wolf = AddFile(s_stage, WOLF);
        Check(s_wolf && Put(s_wolf, On(s_character, RIGHT_HAND, 0.4f)) && LookFrom(6.0f, 1.0f, 1.5f, 1.0f), "a wolf in the hand, and a camera");
        Check(StageShown()->GetCount() == 1, "the two of the client are not counted");
    });
    script.When("the wolf is told", [] { return s_ready[s_wolf] == 1; }, 60000, [] {
        CM2Model& wolf = *ModelOf(s_wolf);
        Check(wolf.m_lightingCallback == &CCharacterSelection::GenericLightingCallback && wolf.m_lightingArg == Frame().m_lightArray2, "it is lit as the character");
    });
}

// ---- Every body

static ext_stage_place s_place;
static ext_stage_clothes s_clothes;
static uint32_t s_seen, s_readyBefore, s_backgroundBefore;
static std::string s_fileBefore;

static bool IsNear(float one, float other) {
    return std::fabs(one - other) < 0.002f;
}

/// The last picture had the body as it was asked for, or did not have it yet.
static bool LooksRight() {
    const CM2Model* const body = Character();

    if (!body || body->m_shownStamp == UINT32_MAX || body->m_scene->m_frameStamp - body->m_shownStamp > 1) {
        return true;
    }

    s_seen++;

    if (s_place.flags & EXT_STAGE_HIDDEN) {
        return false;
    }

    const C44Matrix& at = body->m_worldTransform;
    const float yaw = s_place.yaw + CCharacterCreation::m_charFacing;
    const bool isPlaced = IsNear(at.d0, s_place.x) && IsNear(at.d1, s_place.y) && IsNear(at.a0, std::cos(yaw)) && IsNear(at.a1, std::sin(yaw)) && body->m_attachParent == (s_place.parent ? Background() : nullptr);
    const bool isHeld = ModelOf(s_wolf)->m_attachParent == body && ModelOf(s_wolf)->m_attachmentId == RIGHT_HAND;
    return isPlaced && isHeld && IsNear(body->m_fadeAlpha, s_place.alpha) && !HeldOn(*body, LEFT_HAND).empty() && CCharacterCreation::m_character->GetItemDisplay(ITEMSLOT_CHEST) == s_clothes.items[3];
}

static void StepsBodies(Script& script) {
    script.After(100, "clothes, and a sword in the left hand", [] {
        s_clothes = Clothes();
        s_clothes.weapons[1] = { DisplayOf(INVTYPE_WEAPON, "Sword"), INVTYPE_WEAPON };
        Check(s_clothes.weapons[1].display && s_api.wear(s_character, &s_clothes), "they are worn");
    });

    static constexpr int32_t RACES[] = { 1, 2, 3, 4, 5, 6, 7, 8, 10, 11 };
    static constexpr int32_t CLASSES[] = { 1, 1, 1, 1, 1, 1, 1, 1, 2, 1 };
    uint32_t nth = 0;

    for (const uint32_t sex : { 1u, 0u }) {
        for (size_t i = 0; i < std::size(RACES); i++, nth++) {
            const Person person = { RACES[i], sex, CLASSES[i] };
            script.After(50, "another body", [person, nth] {
                // On its point of the background, in the stage itself and half transparent, hidden.
                s_place = nth % 3 == 1 ? At(0.5f, -0.4f, 0.0f, 0.7f) : On(s_background, ARM);
                s_place.alpha = nth % 3 == 1 ? 0.5f : 1.0f;
                s_place.y = -0.25f;
                s_place.flags = nth % 3 == 2 ? EXT_STAGE_HIDDEN : 0;
                Check(Put(s_character, s_place) && LookFrom(5.0f + static_cast<float>(nth % 4), 1.0f, 1.5f, 1.0f), "a place and a camera");
                CCharacterCreation::SetCharacterFacing(0.1f * static_cast<float>(nth));
                s_seen = 0;
                s_readyBefore = s_ready[s_character];
                s_backgroundBefore = s_ready[s_background];
                s_fileBefore = Background()->m_shared->m_fileName;
                Select(person);
            });
            script.When("it is told ready", [] {
                if (!LooksRight()) {
                    Check(false, "a picture shows the body before it is as asked");
                }

                return s_ready[s_character] > s_readyBefore && StageShown()->m_models.at(s_background).m_state == StageModel::State::Ready;
            }, 60000);
            Frames(script, "it is seen", 8, LooksRight, [person] {
                const bool isElsewhere = s_fileBefore != Background()->m_shared->m_fileName;
                Check(s_ready[s_character] == s_readyBefore + 1 && s_ready[s_background] == s_backgroundBefore + isElsewhere, "race %d, sex %u: told ready once, the background %d", person.race, person.sex, isElsewhere);
                Check((s_place.flags & EXT_STAGE_HIDDEN) ? s_seen == 0 : s_seen >= 5, "it is in %u pictures", s_seen);
                Check(ModelOf(s_character) == Character() && ModelOf(s_background) == Background(), "the stage has the models of the client");

                if (s_place.parent && !s_place.flags) {
                    CheckSize(person.race, person.sex);
                }
            });
        }
    }
}

// ---- Clothes and weapons

static uint64_t s_npc, s_dressed;

static bool IsSameLook(const CharacterPreferences& one, const CharacterPreferences& other) {
    return one.m_raceID == other.m_raceID && one.m_sexID == other.m_sexID && one.m_classId == other.m_classId && one.m_skinID == other.m_skinID && one.m_faceId == other.m_faceId && one.m_hairStyleId == other.m_hairStyleId && one.m_hairColorId == other.m_hairColorId && one.m_facialHairId == other.m_facialHairId;
}

/// A skin or a face the files have, and that no player may have.
static bool IsOfNoPlayer(const CreatureExtraRow& extra) {
    ComponentData known, player;
    known.SetCreature(extra);
    player.SetCreature(extra);
    CCharacterComponent::ValidateComponentData(&known, COMPONENT_CONTEXT_2);
    CCharacterComponent::ValidateComponentData(&player, COMPONENT_CONTEXT_1);
    const bool isKnown = known.preferences.m_faceId == extra.faceId && known.preferences.m_skinID == extra.skinId;
    return isKnown && (player.preferences.m_faceId != extra.faceId || player.preferences.m_skinID != extra.skinId);
}

/// A display of a 3.3.5 body whose clothes are painted on its skin.
static uint32_t PaintedDisplay(bool isOfNoPlayer = false) {
    for (const CreatureDisplayRow& row : g_table<CreatureDisplayRow>.StockRows()) {
        const CreatureDisplayRow* const display = CreatureLooks::FindDisplay(static_cast<int32_t>(row.id));
        const CreatureExtraRow* const extra = display ? CreatureLooks::ExtraOf(display) : nullptr;

        if (extra && (isOfNoPlayer || extra->raceId == RACE_HUMAN) && extra->bakeName && *extra->bakeName && (!isOfNoPlayer || IsOfNoPlayer(*extra))) {
            return row.id;
        }
    }

    return 0;
}

static bool Wear(uint64_t model, std::initializer_list<ext_stage_weapon> weapons) {
    ext_stage_clothes clothes = Clothes();
    std::ranges::copy(weapons, clothes.weapons);
    return s_api.wear(model, &clothes) == 1;
}

static void StepsClothes(Script& script) {
    script.After(100, "weapons", [] {
        s_place = On(s_background, ARM);
        Check(Put(s_character, s_place) && s_api.wear(s_character, nullptr), "its own clothes");
        const std::string worn = Worn();
        const uint32_t sword = DisplayOf(INVTYPE_WEAPON, "Sword"), shield = DisplayOf(INVTYPE_SHIELD, "Shield"), bow = DisplayOf(INVTYPE_RANGED, "Bow"), gun = DisplayOf(INVTYPE_RANGEDRIGHT, "Firearm");
        Check(sword && shield && bow && gun, "a sword, a shield, a bow and a gun");
        CM2Model& body = *Character();
        Check(Wear(s_character, { { sword, INVTYPE_WEAPON }, { shield, INVTYPE_SHIELD }, {} }), "a sword and a shield");
        Check(HeldOn(body, RIGHT_HAND).find("weapon") != std::string::npos && HeldOn(body, ARM).find("shield_") != std::string::npos && HeldOn(body, LEFT_HAND).empty(), "in the right hand and on the arm: %s", Worn().c_str());
        Check(Wear(s_character, { { sword, INVTYPE_WEAPON }, { sword, INVTYPE_WEAPON }, { gun, INVTYPE_RANGEDRIGHT } }), "two swords and a gun");
        Check(HeldOn(body, RIGHT_HAND).find("firearm") != std::string::npos && HeldOn(body, LEFT_HAND).find("sword") != std::string::npos && HeldOn(body, ARM).empty(), "the gun takes the place of the sword: %s", Worn().c_str());
        Check(Wear(s_character, { {}, {}, { bow, INVTYPE_RANGED } }), "a bow");
        Check(HeldOn(body, LEFT_HAND).find("bow") != std::string::npos && HeldOn(body, RIGHT_HAND).empty(), "in the left hand: %s", Worn().c_str());
        ext_stage_clothes bare = { .struct_size = sizeof(ext_stage_clothes) };
        Check(s_api.wear(s_character, &bare) && Worn() == "0 0 0 0 0 0 0 0 0 0 0 0 hands ,,", "nothing at all: %s", Worn().c_str());
        bare.weapons[0] = { shield, INVTYPE_SHIELD };
        Check(!s_api.wear(s_character, &bare), "a shield in the right hand");
        bare.weapons[0] = { sword, INVTYPE_COUNT };
        Check(!s_api.wear(s_character, &bare), "no such type of item");
        bare = { .struct_size = sizeof(ext_stage_clothes) - 4 };
        Check(!s_api.wear(s_character, &bare) && !s_api.wear(s_background, nullptr) && !s_api.wear(s_wolf, nullptr), "too small, and models that wear nothing");
        bare = { .struct_size = sizeof(ext_stage_clothes), .items = { 0x7FFFFFF0 }, .weapons = { { 0x7FFFFFF0, INVTYPE_WEAPON }, {}, {} } };
        Check(s_api.wear(s_character, &bare) && HeldOn(body, RIGHT_HAND).empty(), "what no file has is not there");
        Check(s_api.wear(s_character, nullptr) && Worn() == worn, "the clothes of the class again: %s", Worn().c_str());
        Check(Wear(s_character, { { sword, INVTYPE_WEAPON }, {}, {} }) && ModelOf(s_wolf)->m_attachParent == nullptr, "a sword where the wolf is");
        // Two displays, one with clothes painted on its skin.
        s_npc = AddDisplay(s_stage, PaintedDisplay(true), nullptr);
        Check(s_npc && Put(s_npc, At(0.0f, 1.5f, 0.0f)), "somebody of the world");
    });
    Frames(script, "both are in the hand", 3, nullptr, [] {
        Check(ModelOf(s_wolf)->m_attachParent == Character() && !HeldOn(*Character(), RIGHT_HAND).empty(), "the stage hung the wolf there again, beside the sword");
    });
    script.When("the other is told", [] { return s_ready[s_npc] == 1; }, 60000, [] {
        const CCharacterComponent* const before = StageShown()->m_models.at(s_npc).m_component;
        const CharacterPreferences look = before->m_data.preferences;
        const CreatureExtraRow* const creature = before->m_data.creature;
        Check(before && (before->m_data.flags & ComponentData::DATA_FLAGS::NPC_SKIN), "its clothes are painted on its skin");
        Check(Wear(s_npc, { { DisplayOf(INVTYPE_WEAPON, "Sword"), INVTYPE_WEAPON }, { DisplayOf(INVTYPE_SHIELD, "Shield"), INVTYPE_SHIELD }, {} }), "it wears others");
        const CCharacterComponent* const after = StageShown()->m_models.at(s_npc).m_component;
        Check(!(after->m_data.flags & ComponentData::DATA_FLAGS::NPC_SKIN) && after->GetItemDisplay(ITEMSLOT_CHEST) == Clothes().items[3], "over the skin of its look");
        Check(IsSameLook(after->m_data.preferences, look) && after->m_data.creature == creature, "with the face it had: skin %u and %u, face %u and %u", look.m_skinID, after->m_data.preferences.m_skinID, look.m_faceId, after->m_data.preferences.m_faceId);
        Check(!HeldOn(*ModelOf(s_npc), RIGHT_HAND).empty() && !HeldOn(*ModelOf(s_npc), ARM).empty(), "and holds a sword and a shield");
    });
    script.When("it is seen in them", [] { return StageShown()->IsSeen(StageShown()->m_models.at(s_npc)) && StageShown()->m_models.at(s_npc).IsDressed(); }, 60000, [] {
        Check(s_api.wear(s_npc, nullptr) == 1, "its own again");
        const CCharacterComponent* const own = StageShown()->m_models.at(s_npc).m_component;
        Check((own->m_data.flags & ComponentData::DATA_FLAGS::NPC_SKIN) && HeldOn(*ModelOf(s_npc), RIGHT_HAND).empty(), "painted, with empty hands");
    });
}

// ---- Where the character may stand

static void StepsStand(Script& script) {
    script.After(100, "the character on the hand of the other", [] {
        Check(Put(s_character, On(s_npc, RIGHT_HAND)) && Character()->m_attachParent == ModelOf(s_npc), "it hangs there");
        Check(!Put(s_npc, On(s_character, RIGHT_HAND)) && !Put(s_npc, On(s_wolf, 0)), "not the other way round");
        s_readyBefore = s_ready[s_character];
        Select({ RACE_ORC, 1, CLASS_WARRIOR });
    });
    script.When("another body is told", [] { return s_ready[s_character] > s_readyBefore; }, 60000);
    Frames(script, "it is there too", 3, nullptr, [] {
        Check(Character()->m_attachParent == ModelOf(s_npc) && ModelOf(s_wolf)->m_attachParent == Character(), "the next one hangs there, with the wolf");
        ext_stage_point point = { .struct_size = sizeof(ext_stage_point) };
        Check(s_api.point(s_wolf, 0, &point) || s_api.point(s_character, RIGHT_HAND, &point), "a point of what hangs on it is known");
        Check(s_api.remove(s_npc, EXT_STAGE_LET_END) == 1 && Character()->m_attachParent == Background() && StageShown()->Has(s_wolf), "the other goes: the character is on the background again, with the wolf");
        // A background that lacks the point.
        s_backgroundBefore = s_ready[s_background];
        Frame().SetModel(FIRE);
        Check(!Character()->m_attachParent && ModelOf(s_character) == Character(), "the background goes, the character stays");
    });
    script.When("a fire in its place", [] { return s_ready[s_background] > s_backgroundBefore; }, 60000);
    Frames(script, "nothing to stand on", 3, nullptr, [] {
        Check(!Background()->HasAttachment(ARM), "the fire has no such point");
        Check(!Character()->m_attachParent && Character()->m_scene->m_frameStamp - Character()->m_shownStamp <= 1 && StageShown()->IsSeen(StageShown()->m_models.at(s_character)), "the character stands in the middle, and is seen");
        ext_stage_point point = { .struct_size = sizeof(ext_stage_point) };
        Check(s_api.point(s_character, RIGHT_HAND, &point) == 1 && std::hypot(point.x, point.y) < 2.0f, "at %f %f", point.x, point.y);
        RunLua("CharacterCreate:ClearModel()");
        Check(!Background() && !ModelOf(s_background), "no background at all");
    });
    Frames(script, "it is empty", 5, nullptr, [] {
        s_backgroundBefore = s_ready[s_background];
        RunLua("SetCharacterRace(GetSelectedRace())");
    });
    script.When("the background is back", [] { return s_ready[s_background] > s_backgroundBefore; }, 60000);
    Frames(script, "both together", 3, nullptr, [] {
        Check(Character()->m_attachParent == Background(), "the character stands on it");
        ext_stage_place aside = At(1.0f, 2.0f, 0.5f);
        aside.alpha = 0.5f;
        Check(Put(s_background, aside) && Play(s_character, WALK, 0, 1.0f) && Play(s_background, 0, 0, 0.0f), "the background moves, the character walks");
    });
    Frames(script, "the background elsewhere", 3, nullptr, [] {
        Check(IsNear(Background()->m_worldTransform.d1, 2.0f) && IsNear(Background()->m_worldTransform.a0, 1.0f) && IsNear(Background()->m_fadeAlpha, 0.5f), "it is where it was put");
        ext_stage_place hidden = At(0.0f, 0.0f, 0.0f);
        hidden.flags = EXT_STAGE_HIDDEN;
        Check(Put(s_background, hidden), "it is hidden");
    });
    Frames(script, "nothing is seen", 3, nullptr, [] {
        Check(!StageShown()->m_isSeen, "nor what stands on it");
        Check(Put(s_background, At(0.0f, 0.0f, 0.0f)), "it is shown");
    });
}

// ---- What stands on what stands on it

static uint64_t s_bear, s_rider;
static bool s_isAnswered;

/// Where the wolf on the bear on the hand is said to be: by the character, and not where a model that hangs nowhere is.
static void CheckRider(const char* when) {
    uint32_t point = 0;

    while (point < 64 && !ModelOf(s_rider)->HasAttachment(point)) {
        point++;
    }

    ext_stage_point at = { .struct_size = sizeof(ext_stage_point) };
    s_isAnswered = s_api.point(s_rider, point, &at) == 1;
    Check(s_isAnswered && std::hypot(at.x - 20.0f, at.y - 20.0f) < 8.0f, "%s: it is by the hand, at %f %f", when, at.x, at.y);
}

static void StepsChain(Script& script) {
    script.After(100, "a bear on the hand, and a wolf on the bear", [] {
        Check(Put(s_character, At(20.0f, 20.0f, 0.0f)) && s_api.wear(s_character, nullptr), "the character far from the middle");
        s_bear = AddFile(s_stage, BEAR);
        s_rider = AddFile(s_stage, WOLF);
        Check(s_bear && s_rider && Put(s_bear, On(s_character, RIGHT_HAND, 0.3f)) && Put(s_rider, On(s_bear, 0, 0.3f)), "they are put there");
    });
    script.When("both are told", [] { return s_ready[s_bear] && s_ready[s_rider]; }, 60000);
    Frames(script, "they hang there", 3, nullptr, [] {
        CheckRider("before anything");
        Check(Wear(s_character, { { DisplayOf(INVTYPE_WEAPON, "Sword"), INVTYPE_WEAPON }, {}, {} }) && !ModelOf(s_bear)->m_attachParent, "a sword takes the place of the bear");
        CheckRider("right after the sword");
        s_isAnswered = false;
        s_whenTold = [](uint64_t model) {
            Check(model == s_character && !ModelOf(s_bear)->m_attachParent, "the next body is told, and nothing hangs on it yet");
            CheckRider("in the function told");
        };
        CCharacterCreation::SetSelectedClass(CCharacterCreation::m_selectedClassID);
    });
    script.When("it is answered there", [] { return s_isAnswered; }, 60000, [] {
        Check(s_api.remove(s_bear, 0) == 1 && !StageShown()->Has(s_rider), "both go");
        Check(Put(s_character, On(s_background, ARM)), "the character where it was");
    });
}

// ---- What scripts do meanwhile

static CM2Model* s_after;
static uint32_t s_ends;

static void CountEnd(CM2Model*, uint32_t, uint32_t, int32_t, uint32_t, uint64_t) {
    s_ends++;
}

/// In the time of the scene: the model that comes next goes, and the one after it still has to be told that its animation ended.
static void RemoveNext() {
    const CM2Model* const next = Background()->m_animateNext;
    const uint64_t gone = next == ModelOf(s_wolf) ? s_wolf : s_rider;
    s_after = ModelOf(gone == s_wolf ? s_rider : s_wolf);
    Check(next == ModelOf(gone) && next->m_animateNext == s_after, "two wolves are still to come");
    s_after->SetSequenceCallback(CountEnd, 0);
    s_ends = 0;
    Check(s_api.remove(gone, 0) == 1, "the first of them goes");
}

static void (*s_inside)();
static uint32_t s_done;

static int32_t RunInside(lua_State*) {
    if (s_inside) {
        std::exchange(s_inside, nullptr)();
        s_done++;
    }

    return 0;
}

static void NextRace() {
    Select({ Character() && CCharacterCreation::m_character->m_data.preferences.m_raceID == RACE_TROLL ? RACE_DWARF : RACE_TROLL, 0, CLASS_WARRIOR });
}

static void AddWolf() {
    s_wolf = AddFile(s_stage, WOLF);
    Check(s_wolf && Put(s_wolf, At(0.0f, -1.0f, 0.0f)), "a wolf beside them");
}

/// Does something in the middle of a picture or of the time of the scene, and lets the client go on.
static void StepsInside(Script& script, const char* text, void (*action)()) {
    script.After(50, text, [action] {
        if (!StageShown()) {
            Check(OpenStage() && LookFrom(6.0f, 1.0f, 1.5f, 1.0f), "a new stage");
            AddWolf();
        }

        s_done = 0;
        s_inside = action;
    });
    script.When("it is done", [] { return s_done == 1; }, 60000);
    script.When("the client goes on", IsReady, 60000);
    Frames(script, "a few pictures", 5, nullptr, nullptr);
}

static void StepsScripts(Script& script) {
    script.After(100, "the scripts of the screen", [] {
        FrameScript_RegisterFunction("RunInside", RunInside);
        RunLua("CharacterCreate:SetScript('OnUpdateModel', function(self) CharacterCreate_UpdateModel(self) RunInside() end)");
        Check(s_api.close(s_stage) == 1, "the stage closes");
    });
    StepsInside(script, "a race in the middle of a picture", NextRace);
    script.After(50, "the character is hidden", [] {
        s_place = On(s_background, ARM);
        s_place.flags = EXT_STAGE_HIDDEN;
        Check(Put(s_character, s_place), "hidden");
    });
    Frames(script, "a few pictures without it", 5, nullptr, [] {
        s_inside = [] { CCharacterCreation::SetSelectedClass(CCharacterCreation::m_selectedClassID); };
        s_done = 0;
        s_readyBefore = s_ready[s_character];
    });
    script.When("the same body is made again in the middle of a picture", [] {
        if (s_done && !LooksRight()) {
            Check(false, "a picture shows it");
        }

        return s_done && s_ready[s_character] > s_readyBefore;
    }, 60000);
    script.After(50, "it is shown again", [] { Check(Put(s_character, On(s_background, ARM)), "shown"); });
    StepsInside(script, "a model removed there", [] { Check(s_api.remove(s_wolf, 0) == 1, "it goes"); AddWolf(); });
    StepsInside(script, "the background taken away there", [] { RunLua("CharacterCreate:ClearModel() SetCharacterRace(GetSelectedRace())"); });
    StepsInside(script, "the stage closed there, and a race", [] { Check(s_api.close(s_stage) == 1, "it closes"); NextRace(); });
    StepsInside(script, "a stage that is there from now on", [] {});

    script.After(50, "a second wolf", [] {
        s_rider = AddFile(s_stage, WOLF);
        Check(s_rider && Put(s_rider, At(0.0f, 1.0f, 0.0f)), "a second wolf");
    });
    script.When("it is told", [] { return s_ready[s_rider] == 1; }, 60000);
    script.After(50, "a script at the end of an animation", [] {
        RunLua("CharacterCreate:SetScript('OnUpdateModel', CharacterCreate_UpdateModel)");
        s_backgroundBefore = s_ready[s_background];
        Frame().SetModel(BEAR);
    });
    script.When("a bear", [] { return s_ready[s_background] > s_backgroundBefore && s_ready[s_wolf]; }, 60000, [] {
        // Without a picture in between the background is walked first, and the wolf after it.
        ext_stage_place hidden = At(0.0f, 0.0f, 0.0f);
        hidden.flags = EXT_STAGE_HIDDEN;
        Put(s_background, hidden);
        Frame().OnLayerUpdate(0.01f);
        Put(s_background, At(0.0f, 0.0f, 0.0f));
        RunLua("CharacterCreate:SetScript('OnAnimFinished', function() RunInside() end)");
        s_done = 0;
        s_inside = RemoveNext;
        Check(Play(s_wolf, WALK, 0, 1.0f) && Play(s_rider, WALK, 0, 1.0f), "both walk");
        // So long that the animations of all of them end within it.
        Frame().OnLayerUpdate(30.0f);
        Check(s_done == 1 && s_ends > 0, "those after the one that went are told of %u ends", s_ends);
        s_after->SetSequenceCallback(nullptr, 0);
        s_done = 0;
        s_inside = [] {
            const CM2Model* const next = Background()->m_animateNext;
            Check(next != nullptr, "others are still to come");
            Check(s_api.close(s_stage) == 1, "the stage closes");
            Check(next && next->m_refCount == 1, "the next one waits for its turn, held by the scene alone");
            NextRace();
        };

        for (uint32_t i = 0; i < 2000 && !s_done; i++) {
            Frame().OnLayerUpdate(0.02f);
        }

        Check(s_done == 1 && !StageShown(), "the script did it");
        RunLua("CharacterCreate:SetScript('OnAnimFinished', nil)");
    });
    script.When("the client goes on", IsReady, 60000);

    script.After(100, "a function told", [] {
        s_ready.clear();
        Check(OpenStage() && LookFrom(6.0f, 1.0f, 1.5f, 1.0f), "a stage");
        AddWolf();
        // The other of the two is not told of the body that is gone.
        s_whenTold = [](uint64_t) { NextRace(); };
    });
    script.When("all are told", [] { return s_ready[s_background] && s_ready[s_character] && s_ready[s_wolf]; }, 60000);
    Frames(script, "a few pictures", 5, nullptr, [] {
        Check(s_ready[s_character] == 1, "the character once: %u", s_ready[s_character]);
        s_whenTold = [](uint64_t) { Check(s_api.close(s_stage) == 1, "it closes in a function told"); };
        NextRace();
    });
    script.When("it closed", [] { return !StageShown() && IsReady(); }, 60000);
}

// ---- All is given back

/// Of the male blood elf: a key bone that lies on the bone of the whole, and one on another bone without a parent.
static constexpr int32_t WHOLE = 26, APART = 22;

/// Changes what can be changed. The character walks by `whole`, a key bone, or -1.
static void ChangeAll(int32_t whole = -1) {
    Check(OpenStage() && LookFrom(3.0f, 2.0f, 1.5f, 1.0f) && Wear(s_character, { { DisplayOf(INVTYPE_WEAPON, "Sword"), INVTYPE_WEAPON }, {}, {} }), "a stage, a camera and clothes");
    ext_stage_place place = At(1.0f, 0.0f, 0.0f, 1.0f, 2.0f);
    place.alpha = 0.3f;
    Check(Put(s_character, place) && Put(s_background, At(0.0f, 1.0f, 0.0f, 2.0f)) && Play(s_character, WALK, 0, 0.0f, 0, 1) && Play(s_character, WALK, 0, 1.0f, 0, whole) && Play(s_background, 0, 300, 0.0f), "places and animations");
    s_wolf = AddFile(s_stage, WOLF);
    Check(s_wolf && Put(s_wolf, On(s_character, RIGHT_HAND)), "a wolf in the hand");
}

static void CheckGivenBack(const char* what) {
    const std::string state = StateOfScreen();
    Check(!StageShown() && state == s_stock, "%s: the screen is as the client alone has it:\n%s", what, state.c_str());
}

static void StepsGiveBack(Script& script) {
    script.After(100, "the first character again", [] {
        CCharacterCreation::SetCharacterFacing(-15.0f * 3.14159265f / 180.0f);
        Select({ RACE_HUMAN, 0, CLASS_WARRIOR });
    });
    script.When("both are read", IsReady, 60000);
    Frames(script, "a few pictures", 5, nullptr, [] {
        s_stock = StateOfScreen();
        ChangeAll();
    });
    script.When("all are ready", [] { return s_ready[s_wolf] == 1 && IsReady(); }, 60000);
    Frames(script, "it is changed", 5, nullptr, [] { Check(StateOfScreen() != s_stock, "the screen is not the same"); });
    StepsMake(script, "a character is made in other clothes");
    script.After(100, "the same is asked", [] {
        const std::vector<std::vector<uint8_t>>& sent = LinkSent(CMSG_CHAR_CREATE);
        Check(sent.size() == 2 && sent[0] == sent[1], "the server got the same message: %zu of %zu bytes", sent.size(), sent.empty() ? 0 : sent[0].size());
        Check(s_api.close(s_stage) == 1, "the stage closes");
    });
    Frames(script, "closed", 5, nullptr, [] {
        CheckGivenBack("closed");
        Select({ RACE_BLOOD_ELF, 0, CLASS_PALADIN });
    });
    script.When("a blood elf", IsReady, 60000);
    Frames(script, "as the client has it", 5, nullptr, [] {
        s_stock = StateOfScreen();
        Check(Character()->FindBone(WHOLE) == 0 && Character()->FindBone(APART) != 0 && !Character()->BoneHasParent(APART), "its key bones");
        ChangeAll(WHOLE);
        Check(Play(s_character, WALK, 0, 1.0f, 0, APART), "one more part");
    });
    Frames(script, "changed by a key bone", 5, nullptr, [] {
        Check(StateOfScreen() != s_stock && s_api.close(s_stage) == 1, "it is changed, and the stage closes");
    });
    Frames(script, "closed again", 5, nullptr, [] {
        CheckGivenBack("closed after a key bone");
        Check(Character()->m_bones[Character()->FindBone(APART)].sequenceId == ANIM_STAND, "the other part stands too");
        ChangeAll();
    });
    Frames(script, "changed again", 5, nullptr, [] {
        RunLua("SetGlueScreen('charselect')");
        Check(!Frame().GetStage() && !s_api.set_camera(s_stage, nullptr) && !s_api.wear(s_character, nullptr), "the screen is left: no stage");
    });
    script.When("the list", AtCharacterList, 60000, [] { RunLua("SetGlueScreen('charcreate')"); });
    script.When("the screen again", [] { return AtCreation() && IsReady(); }, 60000, [] {
        Check(!StageShown(), "nothing of the stage is left");
        s_stock = StateOfScreen();
        ChangeAll();
    });
    Frames(script, "the DLL goes", 5, nullptr, [] { ExtensionTables::StagesForget(); });
    Frames(script, "without it", 5, nullptr, [] { CheckGivenBack("the DLL is gone"); });
}

static void SceneCreation(Script& script) {
    StepsToCreation(script);
    StepsOpen(script);
    StepsBodies(script);
    StepsClothes(script);
    StepsStand(script);
    StepsChain(script);
    StepsScripts(script);
    StepsGiveBack(script);
    StepsQuit(script);
}

static SceneEntry s_creation("creation", "a stage on the screen where a character is made: every body, clothes, weapons, scripts, and all given back", SceneCreation);

// ---- Scene "creation-show"

static std::vector<Person> People() {
    std::vector<Person> people;
    std::istringstream list(Option("creation-people", "1:0:1/2:1:1/4:1:3/5:0:8/10:1:3"));

    for (std::string entry; std::getline(list, entry, '/');) {
        Person person = {};

        if (sscanf_s(entry.c_str(), "%d:%u:%d", &person.race, &person.sex, &person.classId) == 3) {
            people.push_back(person);
        }
    }

    return people;
}

/// Somebody else is put on the screen, and a wolf in the hand of the character.
static void PutOthers() {
    if (StageShown()) {
        return;
    }

    Check(OpenStage(), "a stage");
    s_wolf = AddFile(s_stage, WOLF);
    s_npc = AddDisplay(s_stage, PaintedDisplay(), nullptr);
    Check(s_wolf && s_npc && Put(s_wolf, On(s_character, RIGHT_HAND, 0.2f)), "somebody, and a wolf in the hand");
}

/// Where something is that is so far before the background's place for the character, to its left and above it.
static C3Vector Before(const ext_stage_point& base, float forward, float left, float up) {
    return { base.x + base.forward_x * forward - base.forward_y * left, base.y + base.forward_y * forward + base.forward_x * left, base.z + up };
}

/// The camera comes nearer and goes to the side. For every second picture the weapons change hands, for the third the character
/// is half transparent.
static void ShowStage(uint32_t nth) {
    const uint32_t sword = DisplayOf(INVTYPE_WEAPON, "Sword"), shield = DisplayOf(INVTYPE_SHIELD, "Shield"), bow = DisplayOf(INVTYPE_RANGED, "Bow");
    ext_stage_point base = { .struct_size = sizeof(ext_stage_point) };
    Check(s_api.point(s_background, ARM, &base) == 1, "where the character stands");
    ext_stage_place place = On(s_background, ARM);
    place.y = nth % 2 ? 0.4f : 0.0f;
    place.alpha = nth % 3 == 2 ? 0.5f : 1.0f;
    const C3Vector beside = Before(base, -0.5f, -1.3f, 0.0f);
    Check(Put(s_character, place) && Put(s_npc, At(beside.x, beside.y, beside.z, std::atan2(base.forward_y, base.forward_x))), "places");
    Check(nth % 2 ? Wear(s_character, { {}, {}, { bow, INVTYPE_RANGED } }) : Wear(s_character, { { sword, INVTYPE_WEAPON }, { shield, INVTYPE_SHIELD }, {} }), "weapons");
    const C3Vector eye = Before(base, 4.5f, 1.5f, 1.6f), target = Before(base, 0.0f, -0.3f, 1.0f);
    const ext_stage_camera camera = { .struct_size = sizeof(ext_stage_camera), .x = eye.x, .y = eye.y, .z = eye.z, .target_x = target.x, .target_y = target.y, .target_z = target.z, .roll = 0.0f, .field_of_view = 0.9f, .near_clip = 0.1f, .far_clip = 500.0f };
    Check(s_api.set_camera(s_stage, &camera) == 1, "a camera beside it");
    // The wolf, which stands on the character, and the character on the background, stay sharp.
    Check(s_api.set_blur(s_stage, &s_background, 1, static_cast<float>(atof(Option("creation-blur", "0")))) == 1, "the background blurred");
}

static void SceneCreationShow(Script& script) {
    static const bool s_isStage = atoi(Option("creation-stage", "0")) != 0;
    StepsToCreation(script);
    uint32_t nth = 0;

    for (const Person& person : People()) {
        script.When("somebody is chosen", AtCreation, 60000, [person] { Select(person); });
        script.When("both are read", IsReady, 60000);
        script.After(3000, "the clock and the random numbers of every run", [nth, person] {
            Check(ClockAlign((nth + 1) * 100000), "the clock is set");
            g_rndSeed.SetSeed(12345);
            RunLua("SetCharCustomizeBackground([[Interface\\Glues\\Models\\UI_MainMenu\\UI_MainMenu.m2]])");
            CCharacterCreation::m_character->m_data.preferences = {};
            CCharacterCreation::m_character->m_data.preferences.m_raceID = person.race;
            CCharacterCreation::m_character->m_data.preferences.m_sexID = person.sex;
            CCharacterCreation::SetSelectedClass(person.classId);
            RunLua("SetCharacterRace(GetSelectedRace())");
        });
        script.When("both are read again", IsReady, 60000);

        if (s_isStage) {
            script.After(100, "others", [] { PutOthers(); });
            script.When("all are told", [] { return s_ready[s_wolf] && s_ready[s_npc] && StageShown()->FindReady(s_background) && StageShown()->FindReady(s_character); }, 60000, [nth] { ShowStage(nth); });
        }

        script.After(4000, "a picture", [] { RunLua("Screenshot()"); });
        nth++;
    }

    // With a stage the game ends on the screen.
    if (!s_isStage) {
        StepsBack(script);
    }

    StepsQuit(script);
}

static SceneEntry s_creationShow("creation-show", "pictures of the screen where a character is made", SceneCreationShow);
