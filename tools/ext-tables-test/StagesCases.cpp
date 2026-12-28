// What the table "stages" takes and refuses, on frames without a game: no file is there, so each model is one that never comes.
// Models that are read are in the scene "stages" of ScriptedWorld.
#include <algorithm>
#include <limits>
#include <string>
#include <thread>
#include <utility>
#include <vector>
#include "engine/ui/frames/CSimpleTop.h"
#include "engine/ui/frames/SimpleFrameScript.h"
#include "engine/ui/widgets/CSimpleModel.h"
#include "engine/ui/xml/FrameXML.h"
#include "game/extensions/Common.h"
#include "tools/ext-tables-test/Checks.h"
#include "tools/ext-tables-test/Scripts.h"
#include "tools/ext-tables-test/SilentDevice.h"

namespace {

const ext_stages_api& s_stages = ExtensionTables::g_stages;

constexpr float NOT_A_NUMBER = std::numeric_limits<float>::quiet_NaN();
constexpr float ENDLESS = std::numeric_limits<float>::infinity();

struct Told {
    uint64_t model;
    uint32_t what;
    int32_t keyBone;
};

std::vector<Told> s_told;
/// What the function told does too.
void (*s_then)();

void OnTold(uint64_t model, uint32_t what, int32_t keyBone) {
    CHECK(!ExtensionTables::TaintNow().tainted);
    s_told.push_back({ model, what, keyBone });

    if (s_then) {
        std::exchange(s_then, nullptr)();
    }
}

/// Frames the scripts make, on a device that draws nothing.
class Frames {
    public:
    Frames() : m_found(g_theGxDevicePtr) {
        g_theGxDevicePtr = &m_device;
        this->Open();
    }

    Frames(const Frames&) = delete;
    Frames& operator=(const Frames&) = delete;

    ~Frames() {
        this->Close();
        g_theGxDevicePtr = m_found;
    }

    void Open() {
        m_top = new (__FILE__, __LINE__) CSimpleTop();
        RegisterSimpleFrameScriptMethods();
        FrameXML_RegisterDefault();
        Run("Shelf = CreateFrame('Model', 'Shelf') Shelf:SetWidth(100) Shelf:SetHeight(100) Shelf:SetPoint('CENTER', 0, 0)");
    }

    /// Every frame goes.
    void Close() {
        delete std::exchange(m_top, nullptr);
        UnregisterSimpleFrameScriptMethods();
        FrameXML_FreeHashNodes();
        FrameXML_ClearFactories();
    }

    private:
    CGxDevice* m_found;
    SilentDevice m_device;
    CSimpleTop* m_top = nullptr;
};

uint64_t Open(const char* frame) {
    uint64_t stage = 0;
    return s_stages.open(WidgetOfGlobal(frame), &stage) ? stage : 0;
}

uint64_t Add(uint64_t stage, const char* file = "World\\Trophy.m2") {
    const ext_stage_model what = { .struct_size = sizeof(ext_stage_model), .file_id = 0, .file = file, .outfit = nullptr, .display = 0, .reserved = 0 };
    uint64_t model = 0;
    return s_stages.add(stage, &what, &model) ? model : 0;
}

ext_stage_camera Camera() {
    return { .struct_size = sizeof(ext_stage_camera), .x = 5.0f, .y = 0.0f, .z = 1.0f, .target_x = 0.0f, .target_y = 0.0f, .target_z = 1.0f, .roll = 0.0f, .field_of_view = 0.9f, .near_clip = 0.1f, .far_clip = 50.0f };
}

ext_stage_place PlaceOn(uint64_t parent) {
    return { .struct_size = sizeof(ext_stage_place), .flags = 0, .parent = parent, .point = 1, .x = 0.0f, .y = 0.0f, .z = 0.0f, .yaw = 0.0f, .pitch = 0.0f, .roll = 0.0f, .scale = 1.0f, .alpha = 1.0f, .reserved = 0 };
}

ext_stage_animation Animation() {
    return { .struct_size = sizeof(ext_stage_animation), .animation = 0, .variation = -1, .key_bone = -1, .start = 0, .speed = 1.0f, .flags = 0 };
}

void OpenCases() {
    Case("stages: which frames may show one, and how long it lives");
    Frames frames;
    CHECK(!ExtensionTables::g_stagesHaveModels);
    Run("Plain = CreateFrame('Frame', 'Plain')");
    uint64_t stage = 5;
    CHECK(!s_stages.open(WidgetOfGlobal("Plain"), &stage) && !s_stages.open(0, &stage) && !s_stages.open(0x123456789, &stage) && !s_stages.open(WidgetOfGlobal("Shelf"), nullptr) && stage == 5);

    stage = Open("Shelf");
    CHECK(stage && !Open("Shelf"));
    CHECK(!s_stages.close(0) && !s_stages.close(stage + 1) && s_stages.close(stage) && !s_stages.close(stage));
    const uint64_t second = Open("Shelf");
    CHECK(second && second != stage && !s_stages.close(stage) && Add(second) && !Add(stage));
    CHECK(ExtensionTables::g_stagesHaveModels && s_stages.close(second) && !ExtensionTables::g_stagesHaveModels);

    // Two hundred and fifty-six at most, and the place of one that is closed is given again.
    Run("Shelves = {} for i = 1, 257 do _G['Shelf' .. i] = CreateFrame('Model', 'Shelf' .. i) end");
    std::vector<uint64_t> opened;

    for (uint32_t i = 1; i <= EXT_STAGES_MOST; i++) {
        opened.push_back(Open(("Shelf" + std::to_string(i)).c_str()));
    }

    CHECK(std::ranges::find(opened, 0u) == opened.end() && !Open("Shelf257") && s_stages.close(opened[7]) && Open("Shelf257") && !Open("Shelf8"));

    // The frames go: their stages too, and the places are given again.
    const uint64_t model = Add(opened[0]);
    const ext_stage_camera camera = Camera();
    const ext_stage_place place = PlaceOn(0);
    CHECK(model && s_stages.place(model, &place) && s_stages.set_camera(opened[0], &camera));
    frames.Close();
    CHECK(!s_stages.place(model, &place) && !s_stages.set_camera(opened[0], &camera) && !Add(opened[0]) && !s_stages.close(opened[0]));
    ExtensionTables::Stages();
    CHECK(!ExtensionTables::g_stagesHaveModels);
    frames.Open();
    stage = Open("Shelf");
    CHECK(stage && Add(stage));

    // The interface closes while the frame is there.
    ExtensionTables::StagesContextClosed();
    CHECK(!ExtensionTables::g_stagesHaveModels && !s_stages.close(stage) && Open("Shelf"));
    ExtensionTables::StagesContextClosed();
}

void NumbersCases() {
    Case("stages: numbers that are refused");
    Frames frames;
    const uint64_t stage = Open("Shelf");
    const uint64_t model = Add(stage);
    CHECK(stage && model);

    const auto camera = [stage](auto change) {
        ext_stage_camera given = Camera();
        change(given);
        return s_stages.set_camera(stage, &given) == 1;
    };
    CHECK(camera([](auto&) {}) && camera([](auto& to) { to.roll = 1000.0f; to.field_of_view = 3.0f; }) && !s_stages.set_camera(stage, nullptr) && !s_stages.set_camera(model, nullptr));
    CHECK(!camera([](auto& to) { to.struct_size--; }) && camera([](auto& to) { to.struct_size += 8; }));
    CHECK(!camera([](auto& to) { to.x = 0.05f; }) && !camera([](auto& to) { to.x = 0.0f; to.z = 9.0f; }) && !camera([](auto& to) { to.x = 0.0f; to.z = -9.0f; }));
    CHECK(!camera([](auto& to) { to.field_of_view = 0.0f; }) && !camera([](auto& to) { to.field_of_view = 3.1f; }) && !camera([](auto& to) { to.near_clip = 0.0f; }) && !camera([](auto& to) { to.near_clip = 50.0f; }));
    CHECK(!camera([](auto& to) { to.y = 2e5f; }));

    for (float ext_stage_camera::* const number : { &ext_stage_camera::x, &ext_stage_camera::target_z, &ext_stage_camera::roll, &ext_stage_camera::field_of_view, &ext_stage_camera::near_clip, &ext_stage_camera::far_clip }) {
        CHECK(!camera([number](auto& to) { to.*number = NOT_A_NUMBER; }) && !camera([number](auto& to) { to.*number = ENDLESS; }));
    }

    const auto place = [model](auto change) {
        ext_stage_place given = PlaceOn(0);
        change(given);
        return s_stages.place(model, &given) == 1;
    };
    CHECK(place([](auto&) {}) && place([](auto& to) { to.flags = EXT_STAGE_HIDDEN; to.alpha = 7.0f; }) && !s_stages.place(model, nullptr) && !s_stages.place(stage, nullptr));
    CHECK(!place([](auto& to) { to.struct_size--; }) && !place([](auto& to) { to.flags = 2; }) && !place([](auto& to) { to.reserved = 1; }) && !place([](auto& to) { to.scale = 0.0f; }) && !place([](auto& to) { to.scale = -1.0f; }) && !place([](auto& to) { to.scale = 1e6f; }));
    CHECK(!place([](auto& to) { to.scale = EXT_STAGE_SMALLEST / 2.0f; }) && place([](auto& to) { to.scale = EXT_STAGE_SMALLEST; }) && place([](auto& to) { to.scale = EXT_STAGE_LARGEST; }));

    for (float ext_stage_place::* const number : { &ext_stage_place::x, &ext_stage_place::y, &ext_stage_place::z, &ext_stage_place::yaw, &ext_stage_place::pitch, &ext_stage_place::roll, &ext_stage_place::scale, &ext_stage_place::alpha }) {
        CHECK(!place([number](auto& to) { to.*number = NOT_A_NUMBER; }) && !place([number](auto& to) { to.*number = -ENDLESS; }));
    }

    const auto animate = [model](auto change) {
        ext_stage_animation given = Animation();
        change(given);
        return s_stages.animate(model, &given) == 1;
    };
    CHECK(animate([](auto&) {}) && animate([](auto& to) { to.speed = 0.0f; to.start = 500; to.key_bone = 4; }) && animate([](auto& to) { to.animation = -1; to.key_bone = 4; to.flags = EXT_STAGE_BLEND; }) && !s_stages.animate(model, nullptr));
    CHECK(!animate([](auto& to) { to.animation = -1; }) && !animate([](auto& to) { to.animation = -2; }) && !animate([](auto& to) { to.animation = 0x10000; }) && !animate([](auto& to) { to.variation = -2; }) && !animate([](auto& to) { to.key_bone = -2; }));
    CHECK(!animate([](auto& to) { to.struct_size--; }) && !animate([](auto& to) { to.flags = 4; }) && !animate([](auto& to) { to.start = 0x80000000u; }));
    CHECK(!animate([](auto& to) { to.start = 0x40000000u; }) && animate([](auto& to) { to.start = 0x40000000u; to.speed = 2.0f; }) && !animate([](auto& to) { to.start = 20000000; to.speed = 0.01f; }) && animate([](auto& to) { to.start = INT32_MAX; to.speed = 0.0f; }));

    for (const float speed : { -1.0f, 0.001f, 101.0f, NOT_A_NUMBER, ENDLESS }) {
        CHECK(!animate([speed](auto& to) { to.speed = speed; }));
    }

    // What to put there.
    const auto add = [stage](auto change) {
        ext_stage_model given = { .struct_size = sizeof(ext_stage_model), .file_id = 0, .file = nullptr, .outfit = nullptr, .display = 0, .reserved = 0 };
        change(given);
        uint64_t added = 5;
        const bool isAdded = s_stages.add(stage, &given, &added) == 1;
        CHECK(isAdded == (added != 5));
        return isAdded;
    };
    static const std::string s_long = std::string(300, 'a') + ".m2";
    static const ext_model_outfit s_outfit = {};
    CHECK(!add([](auto&) {}) && !add([](auto& to) { to.file = ""; }) && !add([](auto& to) { to.file = s_long.c_str(); }) && !add([](auto& to) { to.file_id = 0x7FFFFFF0; }) && !add([](auto& to) { to.display = 0x7FFFFFF0; }));
    CHECK(!add([](auto& to) { to.file = "a.m2"; to.reserved = 1; }) && !add([](auto& to) { to.file = "a.m2"; to.struct_size--; }) && !add([](auto& to) { to.file = "a.m2"; to.outfit = &s_outfit; }) && add([](auto& to) { to.file = "a.m2"; }));
    CHECK(!s_stages.add(stage, nullptr, nullptr) && !s_stages.remove(model, 2) && !s_stages.remove(0, 0));

    // Nothing is read of what is not there.
    ext_stage_camera seen = Camera();
    ext_stage_point point = { .struct_size = sizeof(ext_stage_point) };
    uint32_t ms = 5;
    ExtensionTables::Stages();
    CHECK(!s_stages.camera(model, 0, &seen) && !s_stages.point(model, 1, &point) && !s_stages.sequence(model, 0, 0, &ms) && !s_stages.has_bone(model, 0) && seen.x == 5.0f && point.x == 0.0f && ms == 5);
    CHECK(!s_stages.camera(0, 0, &seen) && !s_stages.camera(model, 0, nullptr) && !s_stages.point(model, 1, nullptr) && !s_stages.sequence(model, 0, 0, nullptr) && !s_stages.has_bone(0, 0));

    // A frame that could show a stage: only the thread is wrong.
    Run("Other = CreateFrame('Model', 'Other')");
    const uint64_t free = WidgetOfGlobal("Other");
    std::thread([&] {
        uint64_t number = 0;
        const ext_stage_camera eye = Camera();
        const ext_stage_place at = PlaceOn(0);
        const ext_stage_animation what = Animation();
        CHECK(!s_stages.open(free, &number) && !number && !s_stages.close(stage) && !s_stages.set_camera(stage, &eye) && !Add(stage) && !s_stages.place(model, &at) && !s_stages.animate(model, &what) && !s_stages.remove(model, 0) && !s_stages.set_told(nullptr) && !s_stages.has_bone(model, 0));
    }).join();
    CHECK(Open("Other"));
    ExtensionTables::StagesContextClosed();
}

/// For the functions told, which take nothing.
uint64_t s_first, s_second, s_third, s_stage;

void ModelsCases() {
    Case("stages: models that stand on others, their number, and what is told");
    Frames frames;
    Run("Other = CreateFrame('Model', 'Other')");
    s_stage = Open("Shelf");
    const uint64_t other = Open("Other");
    s_first = Add(s_stage);
    s_second = Add(s_stage);
    s_third = Add(s_stage);
    const uint64_t elsewhere = Add(other);
    const auto standOn = [](uint64_t model, uint64_t parent) {
        const ext_stage_place place = PlaceOn(parent);
        return s_stages.place(model, &place) == 1;
    };
    CHECK(s_first && s_second && s_third && elsewhere && s_first != s_second);
    CHECK(standOn(s_second, s_first) && standOn(s_third, s_second) && !standOn(s_first, s_third) && !standOn(s_first, s_first) && !standOn(s_first, elsewhere) && !standOn(s_first, s_stage));

    // Never inside a call; each once; without the taint of what runs, and not those the function takes away.
    s_told.clear();
    CHECK(s_stages.set_told(OnTold) == 1 && s_told.empty());
    s_then = [] { CHECK(s_stages.remove(s_second, 0) && !s_stages.remove(s_third, 0)); };
    ExtensionTables::Stages();
    CHECK(s_told.size() == 2 && s_told[0].model == s_first && s_told[0].what == EXT_STAGE_NEVER && s_told[0].keyBone == -1 && s_told[1].model == elsewhere);
    ExtensionTables::Stages();
    CHECK(s_told.size() == 2);

    // One that never comes keeps its number, and may be put elsewhere.
    CHECK(standOn(s_first, 0) && s_stages.remove(s_first, EXT_STAGE_LET_END) && !standOn(s_first, 0));
    ExtensionTables::Stages();

    // The function closes all, and gives another in its place.
    s_told.clear();
    s_first = Add(s_stage);
    s_second = Add(s_stage);
    s_then = [] { CHECK(s_stages.close(s_stage)); };
    ExtensionTables::Stages();
    CHECK(s_told.size() == 1 && !Add(s_stage));

    // Sixty-four in all the stages together.
    s_stage = Open("Shelf");
    uint32_t added = 1;

    while (added < 100 && Add(added % 2 ? s_stage : other)) {
        added++;
    }

    CHECK(added == EXT_STAGE_MODELS_MOST && !Add(other) && s_stages.remove(elsewhere, 0) && Add(s_stage) && !Add(s_stage) && s_stages.close(s_stage) && Add(other));
    s_stages.set_told(nullptr);
    ExtensionTables::Stages();
    CHECK(s_told.size() == 1);
    ExtensionTables::StagesContextClosed();
}

void GoneCases() {
    Case("stages: the places of those that leave");
    Frames frames;
    s_stage = Open("Shelf");
    s_first = Add(s_stage);
    s_second = Add(s_stage);
    s_third = Add(s_stage);
    const ext_stage_place onFirst = PlaceOn(s_first), onSecond = PlaceOn(s_second);
    CHECK(s_stages.place(s_second, &onFirst) && s_stages.place(s_third, &onSecond));
    uint64_t last = 0, before = 0;

    for (uint64_t added = Add(s_stage); added; added = Add(s_stage)) {
        before = std::exchange(last, added);
    }

    s_stages.set_told(OnTold);
    ExtensionTables::Stages();
    s_told.clear();

    // The one that was removed by itself, and the one that took the other with it. Never inside a call.
    CHECK(before && !Add(s_stage) && s_stages.remove(s_third, EXT_STAGE_LET_END) && s_stages.remove(s_first, EXT_STAGE_LET_END) && !s_stages.remove(s_second, 0) && s_told.empty());
    s_then = [] { CHECK(Add(s_stage) && Add(s_stage) && Add(s_stage) && !Add(s_stage)); };
    ExtensionTables::Stages();
    CHECK(s_told.size() == 2 && s_told[0].model == s_third && s_told[1].model == s_first && s_told[0].what == EXT_STAGE_GONE && s_told[1].what == EXT_STAGE_GONE && s_told[0].keyBone == -1);

    // Without the flag the place is free at once, and a stage that is closed tells nothing.
    ExtensionTables::Stages();
    s_told.clear();
    CHECK(s_stages.remove(last, 0) && Add(s_stage) && !Add(s_stage));
    ExtensionTables::Stages();
    CHECK(s_told.size() == 1 && s_told[0].what == EXT_STAGE_NEVER);
    s_told.clear();
    CHECK(s_stages.remove(before, EXT_STAGE_LET_END) && s_stages.close(s_stage));
    ExtensionTables::Stages();
    CHECK(s_told.empty());
    s_stages.set_told(nullptr);
    ExtensionTables::StagesContextClosed();
}

void FrameCases() {
    Case("stages: the frame of one is a frame as another");
    Frames frames;
    const uint64_t stage = Open("Shelf");
    CHECK(stage && Add(stage));
    auto* shelf = static_cast<CSimpleModel*>(ExtensionTables::WidgetFrame(WidgetOfGlobal("Shelf")));
    CHECK(shelf && shelf->GetStage() && !shelf->GetStage()->GetCamera());
    Run("Shelf:SetAlpha(0.5) Shelf:Hide() Shelf:Show() Shelf:ClearModel()");
    const ext_stage_camera camera = Camera();
    // Without a model to be seen there is nothing to draw.
    CHECK(s_stages.set_camera(stage, &camera) && !shelf->GetStage()->GetCamera());
    shelf->OnLayerUpdate(0.05f);
    CHECK(!shelf->GetStage()->GetCamera() && s_stages.close(stage) && !shelf->GetStage());
    shelf->OnLayerUpdate(0.05f);
}

void ClothesCases() {
    Case("stages: models of the client, and what is worn");
    Frames frames;
    const uint64_t stage = Open("Shelf");
    const uint64_t model = Add(stage);

    // Only the screen where a character is made has models of the client.
    uint64_t number = 5;
    CHECK(!s_stages.client_model(stage, EXT_STAGE_BACKGROUND, &number) && !s_stages.client_model(stage, EXT_STAGE_CHARACTER, &number) && !s_stages.client_model(stage, 0, &number) && !s_stages.client_model(stage, 3, &number));
    CHECK(!s_stages.client_model(0, EXT_STAGE_CHARACTER, &number) && !s_stages.client_model(stage, EXT_STAGE_CHARACTER, nullptr) && number == 5);

    // A file has no character that could wear something.
    ext_stage_clothes clothes = { .struct_size = sizeof(ext_stage_clothes) };
    CHECK(!s_stages.wear(model, &clothes) && !s_stages.wear(model, nullptr) && !s_stages.wear(0, &clothes) && !s_stages.wear(stage, nullptr));
    ExtensionTables::StagesContextClosed();
}

void BlurCases() {
    Case("stages: a blurred back");
    Frames frames;
    const uint64_t stage = Open("Shelf");
    const uint64_t behind = Add(stage), before = Add(stage);
    const CSimpleModelStage* const shown = static_cast<CSimpleModel*>(ExtensionTables::WidgetFrame(WidgetOfGlobal("Shelf")))->GetStage();
    const uint64_t both[] = { behind, before };
    const uint64_t foreign[] = { behind, stage };

    CHECK(shown->GetBlur() == 0.0f && s_stages.set_blur(stage, &behind, 1, 0.01f) && shown->GetBlur() == 0.01f);
    // Nothing changes when one of them is refused.
    CHECK(!s_stages.set_blur(stage, foreign, 2, 0.5f) && !s_stages.set_blur(stage, nullptr, 1, 0.5f) && !s_stages.set_blur(0, &behind, 1, 0.5f) && !s_stages.set_blur(stage, &behind, 1, -0.1f) && !s_stages.set_blur(stage, &behind, 1, NOT_A_NUMBER) && shown->GetBlur() == 0.01f);
    CHECK(s_stages.set_blur(stage, both, 2, 5.0f) && shown->GetBlur() == 1.0f);
    CHECK(s_stages.set_blur(stage, &behind, 1, 0.0f) && shown->GetBlur() == 0.0f);
    // The list alone is not enough, nor the strength; and a model that is gone blurs nothing.
    CHECK(s_stages.set_blur(stage, nullptr, 0, 0.5f) && shown->GetBlur() == 0.0f);
    CHECK(s_stages.set_blur(stage, &behind, 1, 0.5f) && s_stages.remove(behind, 0) && shown->GetBlur() == 0.0f && !s_stages.set_blur(stage, &behind, 1, 0.5f));
    ExtensionTables::StagesContextClosed();
}

} // namespace

void StagesCases() {
    OpenCases();
    NumbersCases();
    ModelsCases();
    GoneCases();
    FrameCases();
    ClothesCases();
    BlurCases();
}
