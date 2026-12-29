#include "tools/scripted-world/ScriptedWorld.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>
#include "engine/base/Handle.h"
#include "engine/blizzard-core/files/SFile2-Core.h"
#include "engine/graphics/camera/Camera.h"
#include "engine/models/M2Model.h"
#include "engine/models/M2Scene.h"
#include "engine/models/M2Shared.h"
#include "engine/models/data/ModelData.h"
#include "engine/ui/script/FrameScript.h"
#include "engine/ui/widgets/CSimpleModel.h"
#include "game/data/Tables.h"
#include "game/data/db2/CharacterRows.h"
#include "game/data/db2/CreatureLooks.h"
#include "game/data/records/ChrRacesRec.h"
#include "game/data/records/ItemDisplayInfoRec.h"
#include "game/entities/appearance/Types.h"
#include "game/entities/units/Unit.h"
#include "game/extensions/Common.h"
#include "third-party/lua-5.1/src/lua.h"
#include "tools/scripted-world/Fields.h"
#include "tools/scripted-world/HeldLooks.h"
#include "tools/scripted-world/StageCalls.h"

// What a picture shows of an animation is looked at in the model itself: the table tells where its points are alone.
#define private public
#include "game/ui/model-frames/ModelStage.h"
#undef private

// Scene "stages": the table "stages" of the extensions on models of the game. The front of a shop: somebody dressed, a wolf at
// the feet and another on the hand, what is told of them, their poses, a part apart, what a file knows of itself, a model that
// leaves with its particles, a hidden window, a model a script puts there, and the DLL that goes.
//
// Scene "stage-show": pictures, held -stage-hold <ms>. Two bodies that cross, a wolf on the hand of one, one half transparent,
// in a window that is cut on its right; -stage-displays <a>,<b> for the bodies, -stage-files <a>,<b> for files in their place,
// -stage-lamp 1 for a red light beside them in place of the one from above, -stage-holds <a>,<b> for displays of weapons in the
// hands of the first of them. With
// -stage-pair <file>: the same model in a Model frame on the left and on a stage on the right, by the first camera of its file.
//
// Scene "stage-load": -stage-models <n>, 1 to 64, that play in one stage; the frames of ten seconds are in the log.

static ArgumentEntry s_hold("stage-hold");
static ArgumentEntry s_displays("stage-displays");
static ArgumentEntry s_files("stage-files");
static ArgumentEntry s_pair("stage-pair");
static ArgumentEntry s_models("stage-models");
static ArgumentEntry s_lamp("stage-lamp");
static ArgumentEntry s_holds("stage-holds");

static const float PLACE[4] = { -8833.38f, 628.63f, 94.01f, 0.6f };
static constexpr const char* WOLF = "Creature\\Wolf\\Wolf.mdx";
static constexpr const char* FIRE = "Spells\\Fireball_Missile_High.mdx";
static constexpr uint32_t RIGHT_HAND = 1, LEFT_HAND = 2; // MODEL_ATTACHMENT_ID
static constexpr uint32_t RIGHT_ARM = 1; // the key bones
static constexpr int32_t NO_PART = 999; // no body has it, the newer ones neither
static constexpr uint16_t WALK = 4, ATTACK = 17;

static const ext_stages_api& s_api = ExtensionTables::g_stages;

struct Told {
    uint32_t ready = 0;
    uint32_t never = 0;
    uint32_t gone = 0;
    std::vector<int32_t> ended; // the key bones
};

static std::map<uint64_t, Told> s_told;
static uint64_t s_stage, s_body, s_wolf, s_held, s_missing, s_fire;
static CSimpleModel* s_frame;
static uint32_t s_toldInside;
static uint64_t s_restarted; // what the first end told has walk again
static ext_stage_point s_before, s_other;
static uint32_t s_length;
static uint32_t s_frames;
static bool s_isWrong;

// ---- What the client shows

static CSimpleModel* FrameOf(const char* name) {
    return static_cast<CSimpleModel*>(ExtensionTables::WidgetFrame(WidgetOf(name)));
}

static ModelStage& StageShown() {
    return static_cast<ModelStage&>(*s_frame->GetStage());
}

static CM2Model& ModelOf(uint64_t number) {
    return *StageShown().m_models.at(number).m_model;
}

static uint32_t DisplayOfRace(uint32_t race, uint32_t sex) {
    const ChrRacesRec* row = g_table<ChrRacesRec>.Find(static_cast<int32_t>(race));
    return row ? static_cast<uint32_t>(sex ? row->m_FemaleDisplayId : row->m_MaleDisplayId) : 0;
}

static ext_model_outfit OutfitOf(uint32_t race, uint32_t sex) {
    static constexpr uint32_t TYPES[] = { INVTYPE_HEAD, INVTYPE_SHOULDERS, INVTYPE_BODY, INVTYPE_CHEST, INVTYPE_WAIST, INVTYPE_LEGS, INVTYPE_FEET, INVTYPE_WRISTS, INVTYPE_HANDS };
    ext_model_outfit outfit = { .struct_size = sizeof(ext_model_outfit), .display = DisplayOfRace(race, sex), .race = race, .sex = sex, .class_id = 1, .skin = 2, .face = 3, .hair_style = 4, .hair_colour = 3, .facial_hair = 2, .items = {} };

    for (size_t i = 0; i < std::size(TYPES); i++) {
        outfit.items[i] = g_server.items[ItemEntryFor(TYPES[i], 41, "Shop Item")].displayId;
    }

    return outfit;
}

// ---- What the scene asks

static ext_stage_point PointOf(uint64_t model, uint32_t point) {
    ext_stage_point found = { .struct_size = sizeof(ext_stage_point) };
    Check(s_api.point(model, point, &found) == 1, "the point %u of a model is known", point);
    return found;
}

static float Apart(const ext_stage_point& one, const ext_stage_point& other) {
    return std::hypot(one.x - other.x, one.y - other.y, one.z - other.z);
}

static ext_stage_camera Camera(float away, float height, float lookedAt = 1.0f, float fieldOfView = 0.9f) {
    return { .struct_size = sizeof(ext_stage_camera), .x = away, .y = 0.0f, .z = height, .target_x = 0.0f, .target_y = 0.0f, .target_z = lookedAt, .roll = 0.0f, .field_of_view = fieldOfView, .near_clip = 0.1f, .far_clip = 100.0f };
}

static void OnTold(uint64_t model, uint32_t what, int32_t keyBone) {
    s_toldInside += ExtensionTables::TaintNow().tainted != nullptr;
    Told& told = s_told[model];

    if (what == EXT_STAGE_READY) {
        told.ready++;
    } else if (what == EXT_STAGE_NEVER) {
        told.never++;
    } else if (what == EXT_STAGE_GONE) {
        told.gone++;
    } else {
        told.ended.push_back(keyBone);

        if (const uint64_t model = std::exchange(s_restarted, 0)) {
            Check(Play(model, WALK, 0, 1.0f), "the function has the other walk again");
        }
    }
}

static void MakeWindow(const char* name, const char* place) {
    RunLua((std::string(name) + " = CreateFrame('Model', '" + name + "') " + name + ":SetWidth(500) " + name + ":SetHeight(500) " + name + ":SetPoint(" + place + ")").c_str());
    s_frame = FrameOf(name);
    Check(s_frame && s_api.open(WidgetOf(name), &s_stage) == 1, "%s shows a stage", name);
}

/// Waits for so many frames that show the stage. Whether each is as it should be is what `look` says.
static void Frames(Script& script, const char* text, uint32_t count, bool (*look)(), std::function<void()> then) {
    script.After(0, "the frames are counted", [] { s_frames = 0; s_isWrong = false; });
    script.When(text, [count, look] {
        s_isWrong = s_isWrong || (look && !look());
        return ++s_frames > count;
    }, 60000, std::move(then));
}

// ---- Scene "stages"

static void StepsRead(Script& script) {
    script.After(1000, "a window opens, and models are put there", [] {
        MakeWindow("Shop", "'CENTER', 0, 0");
        Check(s_api.set_told(OnTold) == 1, "the extension is told");
        const ext_stage_camera camera = Camera(5.0f, 1.5f);
        Check(s_api.set_camera(s_stage, &camera) == 1, "the camera");
        const ext_model_outfit outfit = OutfitOf(1, 0);
        s_body = AddDisplay(s_stage, outfit.display, &outfit);
        s_wolf = AddFile(s_stage, WOLF);
        s_held = AddFile(s_stage, WOLF);
        s_missing = AddFile(s_stage, "World\\NoSuchThing.m2");
        Check(s_body && s_wolf && s_held && s_missing, "somebody dressed, two wolves, and a file that is not there");
        ext_model_outfit other = outfit;
        other.display = DisplayOfRace(3, 0);
        Check(!AddDisplay(s_stage, outfit.display, &other), "an outfit for another display");
        // Before anything is read.
        Check(Put(s_held, On(s_body, RIGHT_HAND)) && Put(s_wolf, At(0.0f, -1.0f, 0.0f)), "their places");
        Check(Play(s_body, 0, 0, 0.0f) && Play(s_wolf, 0, 0, 0.0f) && Play(s_held, 0, 0, 0.0f) && Play(s_body, WALK, 0, 1.0f, 0, NO_PART), "their poses, and a part it has not");
        Check(s_told.empty(), "nobody is told inside a call");
    });
    script.When("all are told", [] { return s_told[s_body].ready && s_told[s_wolf].ready && s_told[s_held].ready && s_told[s_missing].never; }, 60000, [] {
        Check(ModelOf(s_body).IsDrawable(0, 1) && ModelOf(s_wolf).IsDrawable(0, 1), "they can be drawn");
        Check(!s_api.has_bone(s_missing, 0) && Put(s_missing, At(0.0f, 0.0f, 0.0f)), "the one that never comes keeps its number");
        Check(s_api.remove(s_missing, 0) == 1 && !s_api.remove(s_missing, 0), "it goes");
        Check(!Put(s_held, On(s_body, 9999)) && Put(s_held, On(s_body, RIGHT_HAND)), "a point the body has not");
        Check(!Play(s_body, WALK, 0, 1.0f, 0, NO_PART) && s_api.has_bone(s_body, RIGHT_ARM) && !s_api.has_bone(s_body, NO_PART), "a part the body has not");
        uint32_t ms = 7;
        Check(!s_api.sequence(s_wolf, 60000, 0, &ms) && ms == 7 && s_api.sequence(s_body, WALK, 0, &s_length) && s_length > 100, "the walk is %u ms long", s_length);
    });
}

static bool StandsStill() {
    return Apart(PointOf(s_body, RIGHT_HAND), s_before) < 1e-4f;
}

static void StepsPoses(Script& script) {
    script.After(100, "the poses of an animation", [] {
        // One that goes on is at its start in the moment it is asked for: this is what a held one must show.
        const uint32_t middle = s_length / 2;
        Check(Play(s_body, WALK, middle, 1.0f), "the walk, from its middle");
        const ext_stage_point goes = PointOf(s_body, RIGHT_HAND);
        Check(Play(s_body, WALK, 0, 1.0f), "from its start");
        const ext_stage_point start = PointOf(s_body, RIGHT_HAND);
        Check(Play(s_body, WALK, middle, 0.0f), "held at its middle");
        s_before = PointOf(s_body, RIGHT_HAND);
        Check(Play(s_body, WALK, 0, 0.0f), "held at its start");
        const float off = Apart(PointOf(s_body, RIGHT_HAND), start);
        Check(off < 1e-4f, "one that was just asked for is at its start: %f away", off);
        Check(Play(s_body, WALK, middle, 0.0f), "held at its middle again");
        Check(Apart(goes, s_before) < 0.01f && Apart(start, s_before) > 0.02f, "the hand is where it is in the middle: %f away, %f from the start", Apart(goes, s_before), Apart(start, s_before));
    });
    Frames(script, "it is held", 30, StandsStill, [] {
        Check(!s_isWrong && s_told[s_body].ended.empty(), "the hand never moves, and nothing is told");
        Check(Play(s_body, WALK, 0, 1.0f, EXT_STAGE_BLEND), "it goes on");
        const float off = Apart(PointOf(s_body, RIGHT_HAND), s_before);
        Check(off < 0.01f, "it goes over from the pose it was held in: %f away", off);
    });
    Frames(script, "it walks", 30, nullptr, [] {
        Check(Apart(PointOf(s_body, RIGHT_HAND), s_before) > 0.0f && s_told[s_body].ended.empty(), "a loop never ends");
        Check(Play(s_body, WALK, s_length - 1, 0.0f), "the last pose");
        s_before = PointOf(s_body, RIGHT_HAND);
        Check(Play(s_body, WALK, 0, 2.0f, EXT_STAGE_ONCE), "once, twice as fast");
    });
    // What each frame shows: the walk before its end, or its last pose.
    script.When("the walk ends", [] {
        const M2ModelBoneSeq& sequence = ModelOf(s_body).m_bones[0].sequence;
        const float played = static_cast<float>(static_cast<int32_t>(ModelOf(s_body).m_scene->m_time - sequence.m_startTime)) * sequence.m_speed;
        s_isWrong = s_isWrong || played >= static_cast<float>(s_length);
        return !s_told[s_body].ended.empty();
    }, 60000, [] { Check(!s_isWrong && StandsStill(), "it is in its last pose, and never showed its start again"); });
    Frames(script, "it stays there", 60, StandsStill, [] {
        Check(!s_isWrong && s_told[s_body].ended == std::vector<int32_t>{ -1 }, "it is told once: %zu", s_told[s_body].ended.size());
        s_told[s_body].ended.clear();
    });
}

/// Where a point is that is given in the axes of another.
static C3Vector From(const ext_stage_point& base, const ext_stage_point& local) {
    const C3Vector forward(base.forward_x, base.forward_y, base.forward_z), up(base.up_x, base.up_y, base.up_z);
    const C3Vector left(up.y * forward.z - up.z * forward.y, up.z * forward.x - up.x * forward.z, up.x * forward.y - up.y * forward.x);
    return { base.x + forward.x * local.x + left.x * local.y + up.x * local.z, base.y + forward.y * local.x + left.y * local.y + up.y * local.z, base.z + forward.z * local.x + left.z * local.y + up.z * local.z };
}

static uint32_t PointOfWolf() {
    for (uint32_t point = 0; point < 40; point++) {
        if (ModelOf(s_wolf).HasAttachment(point)) {
            return point;
        }
    }

    return 0;
}

static void StepsParts(Script& script) {
    script.After(100, "a part apart", [] {
        Check(Play(s_body, 0, 0, 0.0f), "the body stands");
        s_before = PointOf(s_body, RIGHT_HAND);
        s_other = PointOf(s_body, LEFT_HAND);
        Check(Play(s_body, ATTACK, 0, 1.0f, EXT_STAGE_ONCE, RIGHT_ARM), "the right arm strikes");
    });
    script.When("the arm is at its end", [] {
        s_isWrong = s_isWrong || Apart(PointOf(s_body, LEFT_HAND), s_other) > 1e-4f;
        return !s_told[s_body].ended.empty();
    }, 60000, [] {
        Check(!s_isWrong && s_told[s_body].ended == std::vector<int32_t>{ static_cast<int32_t>(RIGHT_ARM) }, "the other arm did not move, and the end of the part is told");
        const float moved = Apart(PointOf(s_body, RIGHT_HAND), s_before);
        Check(moved > 0.02f, "the right hand is %f away", moved);
        Check(Play(s_body, -1, 0, 1.0f, 0, RIGHT_ARM), "the arm is given back");
    });
    Frames(script, "it is given back", 5, nullptr, [] {
        const float moved = Apart(PointOf(s_body, RIGHT_HAND), s_before);
        Check(moved < 1e-3f, "the right hand is where the body has it: %f away", moved);

        // The two wolves are in the same pose, one on the hand.
        const uint32_t point = PointOfWolf();
        Check(Put(s_wolf, At(0.0f, 0.0f, 0.0f)), "a wolf at the origin");
        const C3Vector wanted = From(PointOf(s_body, RIGHT_HAND), PointOf(s_wolf, point));
        const ext_stage_point held = PointOf(s_held, point);
        const float apart = std::hypot(held.x - wanted.x, held.y - wanted.y, held.z - wanted.z);
        Check(apart < 0.01f, "the other is on the hand: its point %u is %f away", point, apart);
        // Turned to its left, then twice as large.
        const ext_stage_point plain = PointOf(s_wolf, point);
        Check(Put(s_wolf, At(3.0f, 2.0f, 1.0f, 1.5707963f, 2.0f)), "a place");
        const ext_stage_point placed = PointOf(s_wolf, point);
        const float off = std::hypot(placed.x - (3.0f - 2.0f * plain.y), placed.y - (2.0f + 2.0f * plain.x), placed.z - (1.0f + 2.0f * plain.z));
        Check(off < 0.01f, "it is turned to its left, sized and moved: %f away", off);
        Check(plain.scale > 0.0f && std::fabs(placed.scale - 2.0f * plain.scale) < 1e-3f, "its size is told: %f, then %f", plain.scale, placed.scale);
        // Who knows the first form of the point has no room for more.
        ext_stage_point first = { .struct_size = 40, .scale = -7.0f };
        Check(s_api.point(s_wolf, point, &first) == 1 && first.struct_size == 40 && Apart(first, placed) == 0.0f && first.up_z == placed.up_z && first.scale == -7.0f, "the first form is filled, and nothing behind it");
        first = { .struct_size = 39, .x = -7.0f };
        Check(!s_api.point(s_wolf, point, &first) && first.x == -7.0f, "a smaller one is refused");
        Check(Put(s_wolf, At(0.0f, -1.0f, 0.0f)), "back");
    });
}

// ---- What a body holds

/// What the client hung on a point of the body, the models of the stage aside.
static CM2Model* HungOn(uint32_t point) {
    for (CM2Model* child = ModelOf(s_body).m_attachList; child; child = child->m_attachNext) {
        const bool isOfStage = std::ranges::any_of(StageShown().m_models, [child](const auto& entry) { return entry.second.m_model == child; });

        if (child->m_attachmentId == point && !isOfStage) {
            return child;
        }
    }

    return nullptr;
}

static bool Holds(uint32_t point, uint32_t display) {
    const CM2Model* const held = HungOn(point);
    return held && PlainPath(NameOf(held->m_shared->m_fileName)) == PlainPath(NewerHeldFile(display));
}

static bool Hold(uint32_t right, uint32_t left, uint32_t bow) {
    const ext_stage_clothes clothes = { .struct_size = sizeof(ext_stage_clothes), .items = {}, .weapons = { { right, INVTYPE_WEAPON }, { left, INVTYPE_WEAPON }, { bow, INVTYPE_RANGED } } };
    return s_api.wear(s_body, &clothes) == 1;
}

static uint32_t s_bow;

static void StepsHeld(Script& script) {
    script.After(100, "weapons of the newer files", [] {
        const uint32_t sword = NewerDisplay("sword_", false), both = NewerDisplay("sword_", true);
        s_bow = NewerDisplay("bow_1h", false);
        Trace("newer displays: a sword %u, %s; one the 3.3.5 file has too %u, %s; a bow %u, %s", sword, NewerHeldFile(sword).c_str(), both, NewerHeldFile(both).c_str(), s_bow, NewerHeldFile(s_bow).c_str());
        Check(Hold(0x7FFFFFF0, 0, 0) && !HungOn(RIGHT_HAND), "a display no file has puts nothing in the hand");

        if (sword) {
            Check(Hold(sword, 0, 0) && Holds(RIGHT_HAND, sword) && !HungOn(LEFT_HAND), "a sword the newer files alone have is in the hand");
        }

        if (both) {
            Check(Hold(0, both, 0) && Holds(LEFT_HAND, both) && !HungOn(RIGHT_HAND), "of one both files have, the newer model is in the hand");
        }

        if (s_bow) {
            Check(Hold(0, 0, s_bow) && Holds(LEFT_HAND, s_bow), "a newer bow is in the left hand");
        }
    });
    script.When("the bow is read", [] { return !s_bow || HungOn(LEFT_HAND)->IsLoaded(0, 0); }, 60000, [] {
        Check(!s_bow || HungOn(LEFT_HAND)->m_drawCallback, "it has its string");
        Check(s_api.wear(s_body, nullptr) == 1 && !HungOn(LEFT_HAND), "the clothes it came with");
    });
    script.When("the body can be drawn", [] { return ModelOf(s_body).IsDrawable(0, 1); }, 60000);
}

/// The path of the 3.3.5 model of a display, without its ending.
static std::string StockHeldPath(uint32_t display) {
    const ItemDisplayInfoRec* stock = g_table<ItemDisplayInfoRec>.Find(static_cast<int32_t>(display));
    return stock ? PlainPath(std::string("item/objectcomponents/weapon/") + stock->m_modelName[0]) : std::string();
}

/// The first display of the 3.3.5 file whose model has a name that begins so.
static uint32_t StockDisplay(const std::string& begins) {
    for (const ItemDisplayInfoRec& row : g_table<ItemDisplayInfoRec>.Rows()) {
        const uint32_t display = static_cast<uint32_t>(row.m_ID);

        if (StockHeldPath(display).starts_with("item/objectcomponents/weapon/" + begins)) {
            return display;
        }
    }

    return 0;
}

static uint32_t s_axe;
static bool s_isAxeNewer, s_isWhole;
static SArchive* s_archive;

static void StepsDamaged(Script& script) {
    script.After(100, "an axe whose file is damaged", [] {
        const uint32_t newer = NewerDisplay("axe_", true);
        s_isAxeNewer = newer != 0;
        s_axe = s_isAxeNewer ? newer : StockDisplay("axe_");
        const std::string path = (s_isAxeNewer ? PlainPath(NewerHeldFile(s_axe)) : StockHeldPath(s_axe)) + ".m2";
        // The files are written in the run folder, in a folder opened as an archive.
        const char* const archive = "damaged-files.MPQ";
        std::filesystem::create_directories((std::filesystem::path(archive) / path).parent_path());
        std::ofstream(std::filesystem::path(archive) / path, std::ios::binary | std::ios::trunc) << "MD20, and nothing that a model has";
        Check(SFile::OpenArchive(archive, 200, 0, &s_archive) && s_archive, "%s of the display %u is damaged", path.c_str(), s_axe);
        Check(Hold(s_axe, 0, 0) && HungOn(RIGHT_HAND) && !HungOn(RIGHT_HAND)->IsRefused(), "it is in the hand, and is read");
        ModelOf(s_body).SetLoadedCallback([](CM2Model*, void*) { s_isWhole = true; }, nullptr);
        Check(!s_isWhole, "the body waits for it");
    });
    script.When("its file is refused", [] { return HungOn(RIGHT_HAND) && HungOn(RIGHT_HAND)->IsRefused(); }, 60000, [] {
        Check(s_isWhole && ModelOf(s_body).IsLoaded(0, 1), "the body waits for it no more, and tells it");
    });
    script.When("the body can be drawn with it", [] { return ModelOf(s_body).IsDrawable(0, 1); }, 60000, [] {
        Check(Hold(s_axe, 0, 0) && HungOn(RIGHT_HAND) && HungOn(RIGHT_HAND)->IsRefused() != s_isAxeNewer, "it is taken in the hand again");
        Check(PlainPath(HungOn(RIGHT_HAND)->m_shared->m_fileName) == StockHeldPath(s_axe), "it is the one of the 3.3.5 file: %s", HungOn(RIGHT_HAND)->m_shared->m_fileName);
        Check(s_api.wear(s_body, nullptr) == 1 && !HungOn(RIGHT_HAND), "the clothes it came with");
        SFile::CloseArchive(s_archive);
    });
    script.When("the body can be drawn without it", [] { return ModelOf(s_body).IsDrawable(0, 1); }, 60000);
}

static void StepsCamera(Script& script) {
    script.After(100, "the camera of a file", [] {
        ext_stage_camera seen = { .struct_size = sizeof(ext_stage_camera) };
        Check(Put(s_body, At(0.0f, 0.0f, 0.0f)) && s_api.camera(s_body, 0, &seen) == 1 && !s_api.camera(s_body, 9999, &seen), "the body has one");
        // The same one, as a frame of the client takes it.
        RunLua("Other = CreateFrame('Model', 'Other') Other:SetWidth(100) Other:SetHeight(100) Other:SetPoint('TOPLEFT', 0, 0)");
        CSimpleModel& other = *FrameOf("Other");
        other.SetModel(ModelOf(s_body).m_shared->m_fileName);
        other.SetCameraByIndex(0);
        s_before = { .struct_size = 0, .x = seen.x, .y = seen.y, .z = seen.z, .forward_x = seen.field_of_view, .forward_y = seen.near_clip, .forward_z = seen.far_clip, .up_x = seen.target_x, .up_y = seen.target_y, .up_z = seen.target_z };
    });
    script.When("the other frame has it", [] { return FrameOf("Other")->m_camera != nullptr; }, 60000, [] {
        const HDATAMGR data = std::bit_cast<HDATAMGR>(FrameOf("Other")->m_camera);
        C3Vector eye, target;
        DataMgrGetCoord(data, 7, &eye);
        DataMgrGetCoord(data, 8, &target);
        const float apart = std::hypot(eye.x - s_before.x, eye.y - s_before.y, eye.z - s_before.z) + std::hypot(target.x - s_before.up_x, target.y - s_before.up_y, target.z - s_before.up_z);
        Check(apart < 0.05f, "it is the same: %f away, at %f %f %f", apart, s_before.x, s_before.y, s_before.z);
        Check(std::fabs(DataMgrGetFloat(data, 4) - s_before.forward_x) < 1e-3f && std::fabs(DataMgrGetFloat(data, 3) - s_before.forward_y) < 1e-3f, "its field of view %f and its planes too", s_before.forward_x);
        RunLua("Other:Hide()");
    });
}

static void StepsHidden(Script& script) {
    script.After(100, "the window is hidden", [] {
        Check(StageShown().GetCamera() != nullptr, "the stage is drawn");
        Check(Play(s_body, WALK, 0, 1.0f), "the body walks");
        RunLua("Shop:Hide()");
        s_before = PointOf(s_body, RIGHT_HAND);
        s_fire = AddFile(s_stage, FIRE);
        Check(s_fire && Put(s_fire, At(0.0f, 1.0f, 1.0f)), "one more is put there");
    });
    script.When("it is told while hidden", [] { return s_told[s_fire].ready != 0; }, 60000);
    Frames(script, "it stays hidden", 30, StandsStill, [] {
        Check(!s_isWrong, "nothing moves there");
        RunLua("Shop:Show()");
    });
    Frames(script, "it is shown", 10, nullptr, [] {
        Check(!StandsStill() && StageShown().GetCamera(), "the body goes on");
        ext_stage_place away = At(0.0f, 0.0f, 0.0f);
        away.flags = EXT_STAGE_HIDDEN;
        Check(Put(s_body, away) && Put(s_wolf, away) && Put(s_fire, away), "all are hidden one by one, and the wolf on the hand with the body");
    });
    Frames(script, "they are hidden", 5, nullptr, [] {
        Check(!StageShown().GetCamera(), "there is nothing to draw");
        ext_stage_place half = At(0.0f, 0.0f, 0.0f);
        half.alpha = 0.5f;
        Check(Put(s_body, half) && Put(s_wolf, At(0.0f, -1.0f, 0.0f)) && Put(s_fire, At(0.0f, 1.0f, 1.0f)), "they are shown");
        RunLua("Shop:SetAlpha(0.5)");
        Check(std::fabs(ModelOf(s_body).m_fadeAlpha - 0.25f) < 0.01f && std::fabs(ModelOf(s_wolf).m_fadeAlpha - 0.5f) < 0.01f, "the alpha of the frame counts too: %f and %f", ModelOf(s_body).m_fadeAlpha, ModelOf(s_wolf).m_fadeAlpha);
        RunLua("Shop:SetAlpha(1)");
    });
}

// ---- What a script does meanwhile

static CSimpleModel* s_side;
static uint64_t s_sideStage, s_sideWolf;

static int32_t CloseSide(lua_State*) {
    Check(s_api.close(s_sideStage) == 1, "the script closes the stage");
    return 0;
}

/// The models of a frame that its next picture moves, its own aside.
static uint32_t CountAnimated(CSimpleModel& frame) {
    uint32_t count = 0;

    for (const CM2Model* model = frame.GetScene()->m_animateList; model; model = model->m_animateNext) {
        count += model != frame.m_model;
    }

    return count;
}

static void StepsAside(Script& script) {
    script.After(100, "a window past the edge of the screen, without a camera", [] {
        RunLua("Side = CreateFrame('Model', 'Side') Side:SetWidth(100) Side:SetHeight(100) Side:SetPoint('LEFT', UIParent, 'RIGHT', 500, 0)");
        s_side = FrameOf("Side");
        Check(s_api.open(WidgetOf("Side"), &s_sideStage) == 1, "it shows a stage");
        s_sideWolf = AddFile(s_sideStage, WOLF);
        Check(s_sideWolf && Play(s_sideWolf, WALK, 300, 0.0f), "a wolf");
    });
    script.When("the wolf is there", [] { return s_told[s_sideWolf].ready != 0; }, 60000);
    Frames(script, "it has no camera", 5, nullptr, [] {
        Check(CountAnimated(*s_side) == 0, "nothing is to be drawn");
        const ext_stage_camera camera = Camera(5.0f, 1.5f);
        Check(s_api.set_camera(s_sideStage, &camera) == 1, "a camera");
    });
    Frames(script, "it has one", 5, nullptr, [] {
        Check(CountAnimated(*s_side) == 1, "the wolf waits for a picture that is not made");
        s_before = PointOf(s_sideWolf, PointOfWolf());
        // Not read yet: the one that is there at once has the scene drawn empty.
        s_side->SetModel("Creature\\Bear\\Bear.mdx");
        Check(CountAnimated(*s_side) == 0, "a script shows a model of its own, and the wolf of the stage waits no more");
        const float off = Apart(PointOf(s_sideWolf, PointOfWolf()), s_before);
        Check(off < 1e-4f, "where it is, is known all the same: %f away", off);
        FrameScript_RegisterFunction("CloseSide", CloseSide);
        RunLua("Side:SetScript('OnAnimFinished', function(self) self:SetScript('OnAnimFinished', nil) CloseSide() end)");
    });
    script.When("the animation of the script's model ends", [] { return !s_side->GetStage(); }, 60000);
    Frames(script, "it goes on without the stage", 5, nullptr, [] {
        Check(s_side->m_model != nullptr, "the script's model is there");
        RunLua("Side:Hide()");
    });
    script.After(100, "two animations that end together", [] {
        s_told[s_wolf].ended.clear();
        s_told[s_held].ended.clear();
        // The first that is told is the one put there first.
        s_restarted = s_held;
        Check(Play(s_wolf, WALK, 0, 1.0f, EXT_STAGE_ONCE) && Play(s_held, WALK, 0, 1.0f, EXT_STAGE_ONCE), "both wolves walk once");
    });
    script.When("the first is told", [] { return !s_told[s_wolf].ended.empty(); }, 60000);
    Frames(script, "the other walks again", 5, nullptr, [] {
        Check(!s_restarted && s_told[s_held].ended.empty(), "the end it no longer has is not told");
        // An animation the client did not start when it was asked for a second time.
        StageModel& wolf = StageShown().m_models.at(s_wolf);
        s_told[s_wolf].ended.clear();
        Check(Play(s_wolf, WALK, 0, 0.0f), "a wolf that is held");
        wolf.m_parts = { { .animation = { .keyBone = M2_KEY_BONE_NONE, .id = ATTACK }, .isRetried = true } };
    });
    Frames(script, "a file that is not there", 5, nullptr, [] {
        Check(s_told[s_wolf].ended.size() == 1, "it is not asked for again, and its end is told");
        // The key bones on the first bone move the whole.
        const CM2Model& wolf = ModelOf(s_wolf);

        for (uint32_t keyBone = 0; keyBone < 64; keyBone++) {
            if (wolf.FindBone(keyBone) == 0) {
                Check(Play(s_wolf, WALK, 0, 1.0f, EXT_STAGE_ONCE) && Play(s_wolf, WALK, 0, 1.0f, EXT_STAGE_ONCE, static_cast<int32_t>(keyBone)), "the whole walks, by its key bone %u too", keyBone);
                Check(StageShown().m_models.at(s_wolf).m_parts.size() == 1 && !Play(s_wolf, -1, 0, 1.0f, 0, static_cast<int32_t>(keyBone)), "they are one part");
                break;
            }
        }

        // No scale that is taken leads there on one model: they stand on one another.
        StagePlace none;
        none.matrix.Scale(0.0f);
        ext_stage_point point = { .struct_size = sizeof(ext_stage_point), .x = 7.0f };
        Check(StageShown().Place(s_wolf, none) && !s_api.point(s_wolf, PointOfWolf(), &point) && point.x == 7.0f, "a model without a size has no directions");
        Check(Put(s_wolf, At(0.0f, -1.0f, 0.0f)) && Play(s_wolf, 0, 0, 0.0f), "back");
    });
}

static size_t s_count;

static void StepsLeave(Script& script) {
    script.When("the fire has particles", [] { return ModelOf(s_fire).HasLiveParticles() != 0; }, 60000, [] {
        s_count = StageShown().GetCount();
        Check(s_api.remove(s_fire, EXT_STAGE_LET_END) == 1 && !Put(s_fire, At(0.0f, 0.0f, 0.0f)) && !s_api.remove(s_fire, 0), "it goes, and its number at once");
        Check(StageShown().GetCount() == s_count, "it is still there to be seen");
    });
    Frames(script, "it ends", 5, nullptr, [] { Check(StageShown().GetCount() == s_count && !s_told[s_fire].gone, "it is not told yet"); });
    script.When("it is told gone", [] { return s_told[s_fire].gone != 0; }, 25000, [] {
        Check(StageShown().GetCount() == s_count - 1, "its place is free");
        s_fire = AddFile(s_stage, FIRE);
        Check(s_fire && Put(s_fire, On(s_wolf, PointOfWolf())), "another fire, on the wolf");
    });
    script.When("it has particles", [] { return s_told[s_fire].ready && ModelOf(s_fire).HasLiveParticles() != 0; }, 60000, [] {
        ext_stage_place away = At(0.0f, -1.0f, 0.0f);
        away.flags = EXT_STAGE_HIDDEN;
        Check(Put(s_wolf, away) && s_api.remove(s_fire, EXT_STAGE_LET_END) == 1 && StageShown().GetCount() == s_count - 1, "the wolf is hidden: nobody sees its particles end, and it goes at once");
        Check(Put(s_wolf, At(0.0f, -1.0f, 0.0f)), "the wolf is back");
        Check(s_api.remove(s_body, 0) == 1 && !s_api.remove(s_held, 0) && StageShown().GetCount() == 1, "the body goes with what it holds");
        // A script shows a model of its own there.
        s_frame->SetModel(WOLF);
        Check(!s_api.open(WidgetOf("Shop"), &s_stage), "the frame has a stage");
    });
    Frames(script, "the script shows its model", 20, nullptr, [] {
        Check(s_frame->m_model && s_frame->GetStage(), "both are there");
        Check(s_told[s_fire].gone == 1 && !s_told[s_body].gone && !s_told[s_held].gone, "the one that went at once is told, and not those removed without the flag");
        RunLua("Shop:ClearModel()");
    });
    Frames(script, "the stage is shown again", 5, nullptr, [] {
        Check(StageShown().GetCamera() != nullptr, "it is drawn");
        // The frames of the client that make models themselves.
        RunLua("Sheet = CreateFrame('PlayerModel', 'Sheet') Plain = CreateFrame('Frame', 'Plain') Full = CreateFrame('Model', 'Full')");
        FrameOf("Full")->SetModel(WOLF);
        uint64_t stage = 0;
        Check(!s_api.open(WidgetOf("Sheet"), &stage) && !s_api.open(WidgetOf("Plain"), &stage) && !s_api.open(WidgetOf("Full"), &stage) && !stage, "frames that show no stage");
        Check(s_toldInside == 0 && s_told[s_wolf].ready == 1 && s_told[s_missing].never == 1 && s_told[s_missing].ready == 0, "each was told once, without the taint of anybody");
        s_wolf = AddFile(s_stage, WOLF);
        Check(s_wolf != 0, "one is on its way");
        ExtensionTables::StagesForget();
        Check(!s_frame->GetStage() && !ExtensionTables::g_stagesHaveModels, "the DLL goes: the frame is empty");
    });
    Frames(script, "the client goes on", 5, nullptr, [] {});
}

static void Start(Script& script) {
    BuildPlayer(0, 1519, PLACE[0], PLACE[1], PLACE[2], PLACE[3]);
    StepsEnterWorld(script);
}

static void End(Script& script) {
    StepsLogout(script);
    StepsQuit(script);
}

static void SceneStages(Script& script) {
    Start(script);
    StepsRead(script);
    StepsPoses(script);
    StepsParts(script);
    StepsHeld(script);
    StepsDamaged(script);
    StepsCamera(script);
    StepsHidden(script);
    StepsAside(script);
    StepsLeave(script);
    End(script);
}

static SceneEntry s_stages("stages", "models an extension puts together in one window: places, poses, ends, a file that is not there", SceneStages);

// ---- Scene "stage-show"

static uint64_t s_shown[3];

/// A creature of the stock wolf, whose coat its display gives.
static uint32_t WolfDisplay() {
    for (const CreatureDisplayRow& row : g_table<CreatureDisplayRow>.StockRows()) {
        const int32_t id = static_cast<int32_t>(row.id);
        const CreatureDisplayRow* const display = CreatureLooks::FindDisplay(id);
        const CreatureModelRow* const body = display ? CreatureLooks::ModelOf(*display) : nullptr;

        if (body && body->modelName && !_strnicmp(body->modelName, WOLF, strlen(WOLF) - 4)) {
            return static_cast<uint32_t>(id);
        }
    }

    return 0;
}

static bool AreReady(std::span<const uint64_t> models) {
    return std::ranges::all_of(models, [](uint64_t model) { return s_told[model].ready || s_told[model].never; });
}

static uint64_t Body(size_t nth) {
    const std::string files = Option("stage-files", ""), displays = Option("stage-displays", "");
    const std::string& given = files.empty() ? displays : files;
    const size_t comma = std::min(given.find(','), given.size());
    const std::string one = nth ? given.substr(std::min(comma + 1, given.size())) : given.substr(0, comma);

    if (!files.empty()) {
        return AddFile(s_stage, one.c_str());
    }

    const ext_model_outfit outfit = OutfitOf(nth ? 2 : 1, 0);
    return one.empty() ? AddDisplay(s_stage, outfit.display, &outfit) : AddDisplay(s_stage, static_cast<uint32_t>(atoi(one.c_str())), nullptr);
}

static void ShowTogether() {
    RunLua("UIParent:Hide() CameraZoomIn(50) Cut = CreateFrame('Frame', 'Cut') Cut:SetWidth(700) Cut:SetHeight(560) Cut:SetPoint('CENTER', 0, 0) local back = Cut:CreateTexture(nil, 'BACKGROUND') back:SetAllPoints() back:SetTexture(0.2, 0.25, 0.35, 1)");
    MakeWindow("Shop", "'CENTER', 120, 0");
    RunLua("Shop:SetParent(Cut) Shop:SetWidth(800) Shop:SetHeight(560) Shop:SetLight(1, 0, -1, -1, -0.7, 0.6, 1, 1, 1, 0.9, 1, 1, 1)");

    if (atoi(Option("stage-lamp", "0"))) {
        RunLua("Shop:SetLight(1, 1, 1.5, 1.5, 1.2, 0.2, 1, 1, 1, 1, 1, 0.2, 0.1)");
    }

    Check(ExtensionTables::g_drawing.set_clip(WidgetOf("Cut"), EXT_CLIP_CHILDREN) == 1, "the window cuts what is in it");
    const ext_stage_camera camera = Camera(6.5f, 1.4f, 1.1f, 0.75f);
    s_api.set_camera(s_stage, &camera);
    s_shown[0] = Body(0);
    s_shown[1] = Body(1);
    s_shown[2] = AddDisplay(s_stage, WolfDisplay(), nullptr);
    if (const std::string held = Option("stage-holds", ""); !held.empty()) {
        const size_t comma = std::min(held.find(','), held.size());
        const auto number = [](const std::string& text) { return static_cast<uint32_t>(atoi(text.c_str())); };
        const ext_stage_clothes clothes = { .struct_size = sizeof(ext_stage_clothes), .items = {}, .weapons = { { number(held), INVTYPE_WEAPON }, { number(held.substr(std::min(comma + 1, held.size()))), INVTYPE_WEAPON }, {} } };
        Check(s_api.wear(s_shown[0], &clothes) == 1, "the first holds them");
    }

    // They stand in one another, each with an arm before the other.
    ext_stage_place second = At(0.0f, 0.35f, 0.0f, -0.5f);
    ext_stage_place third = On(s_shown[0], RIGHT_HAND, 0.3f);
    Check(Put(s_shown[0], At(0.0f, -0.35f, 0.0f, 0.5f)) && Put(s_shown[1], second) && Put(s_shown[2], third), "their places");
    // One more of the first, half transparent, behind and at the side.
    const uint64_t ghost = Body(0);
    ext_stage_place pale = At(-0.5f, -1.9f, 0.0f, 0.3f);
    pale.alpha = 0.4f;
    Check(ghost && Put(ghost, pale) && Play(ghost, WALK, 300, 0.0f), "a pale one, in the middle of a step");
    // And one past the edge of the window.
    const uint64_t edge = AddDisplay(s_stage, WolfDisplay(), nullptr);
    Check(edge && Put(edge, At(0.0f, 1.55f, 0.0f, 1.2f)) && Play(edge, 0, 0, 0.0f), "a wolf the edge cuts");
}

static void ShowPair() {
    const char* const file = Option("stage-pair", "");
    RunLua("UIParent:Hide() CameraZoomIn(50) local back = CreateFrame('Frame'):CreateTexture(nil, 'BACKGROUND') back:SetTexture(0.2, 0.25, 0.35, 1) back:SetWidth(840) back:SetHeight(420) back:SetPoint('CENTER', WorldFrame, 'CENTER', 0, 0)");
    RunLua("Plain = CreateFrame('Model', 'Plain') Plain:SetWidth(400) Plain:SetHeight(400) Plain:SetPoint('CENTER', -205, 0)");
    CSimpleModel& plain = *FrameOf("Plain");
    plain.SetModel(file);
    plain.SetCameraByIndex(0);
    MakeWindow("Shop", "'CENTER', 205, 0");
    RunLua("Shop:SetWidth(400) Shop:SetHeight(400) for _, frame in ipairs({ Plain, Shop }) do frame:SetLight(1, 0, -1, -1, -0.7, 0.6, 1, 1, 1, 0.9, 1, 1, 1) end");
    s_shown[0] = s_shown[1] = s_shown[2] = AddFile(s_stage, file);
    Check(Play(s_shown[0], 0, 0, 0.0f), "it stands in its first pose");
}

/// The frame of the client holds its model in the same pose, and gives its camera.
static void MatchPair() {
    CM2Model& model = *FrameOf("Plain")->m_model;
    ext_stage_camera camera = { .struct_size = sizeof(ext_stage_camera) };
    Check(s_api.camera(s_shown[0], 0, &camera) && s_api.set_camera(s_stage, &camera), "the camera of the file");
    model.SetBoneSequence(M2_KEY_BONE_NONE, 0, 0, 0, 0.0f, 0, 1);
    M2ModelBoneSeq& sequence = model.m_bones[0].sequence;
    sequence.m_startOffset = 0;
    sequence.m_pickRandomVariation = 0;
}

static void SceneStageShow(Script& script) {
    static const bool s_isPair = *Option("stage-pair", "") != 0;
    Start(script);
    script.After(1000, "the window opens", [] {
        s_api.set_told(OnTold);
        s_isPair ? ShowPair() : ShowTogether();
    });
    script.When("all can be drawn", [] { return AreReady(s_shown) && (!s_isPair || FrameOf("Plain")->m_camera); }, 60000, [] {
        Check(s_told[s_shown[0]].ready && s_told[s_shown[1]].ready && s_told[s_shown[2]].ready, "all are there");

        if (s_isPair) {
            MatchPair();
        } else {
            Check(Play(s_shown[0], WALK, 200, 0.0f) && Play(s_shown[1], ATTACK, 400, 0.0f), "their poses");
        }
    });
    script.After(static_cast<uint32_t>(atoi(Option("stage-hold", "20000"))), "it was held for the picture", [] {
        for (const uint64_t model : s_shown) {
            const CM2Model& drawn = ModelOf(model);
            Trace("%s is drawn by the %s programs", drawn.m_shared->m_fileName, drawn.m_lastFilePrograms == CM2Model::FilePrograms::Yes ? "player's" : "game's");
        }
    });
    End(script);
}

static SceneEntry s_stageShow("stage-show", "a stage held for a picture", SceneStageShow);

// ---- Scene "stage-load"

static void SceneStageLoad(Script& script) {
    static std::vector<uint64_t> s_crowd;
    static const uint32_t s_wanted = static_cast<uint32_t>(std::clamp(atoi(Option("stage-models", "8")), 1, static_cast<int>(EXT_STAGE_MODELS_MOST)));
    Start(script);
    script.After(1000, "the models come", [] {
        RunLua("UIParent:Hide() CameraZoomIn(50)");
        s_api.set_told(OnTold);
        MakeWindow("Shop", "'CENTER', 0, 0");
        const ext_stage_camera camera = Camera(22.0f, 9.0f);
        s_api.set_camera(s_stage, &camera);

        for (uint32_t i = 0; i < s_wanted; i++) {
            const uint64_t model = AddDisplay(s_stage, DisplayOfRace(1 + i % 8, i / 8 % 2), nullptr);
            Check(model && Put(model, At(-static_cast<float>(i / 8), 1.2f * (static_cast<float>(i % 8) - 3.5f), 0.0f)) && Play(model, WALK, i * 100, 1.0f), "model %u", i);
            s_crowd.push_back(model);
        }
    });
    script.When("all are there", [] { return AreReady(s_crowd); }, 120000);
    script.After(1000, "they walk", [] { FramesStart(); });
    script.After(10000, "ten seconds went", [] { FramesEnd(("a stage of " + std::to_string(s_wanted) + " models").c_str()); });
    End(script);
}

static SceneEntry s_stageLoad("stage-load", "a window with many models that play, and the time of its frames", SceneStageLoad);
