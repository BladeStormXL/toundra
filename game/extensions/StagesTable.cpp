#include "game/extensions/Common.h"
#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <typeinfo>
#include <vector>
#include "engine/models/M2Model.h"
#include "engine/services/WorldFileNames.h"
#include "engine/ui/widgets/CSimpleModel.h"
#include "game/entities/appearance/CharacterOutfit.h"
#include "game/entities/appearance/Types.h"
#include "game/ui/character-select/CharacterCreation.h"
#include "game/ui/character-select/CSimpleModelFFX.h"
#include "game/ui/model-frames/CharacterModelBase.h"
#include "game/ui/model-frames/ModelStage.h"

// The table "stages": models an extension puts together in one frame. The numbers, their rules and what is told are here; the
// stage itself is ModelStage.

namespace ExtensionTables {
    bool g_stagesHaveModels;

    // The longest name of a file the client opens, with its ending zero.
    static constexpr size_t FILE_NAME_SIZE = 260;
    // How near the eye may come to what it looks at, and how near to straight up or down it may look, as the sine of the angle.
    static constexpr float NEAREST_TARGET = 0.1f;
    static constexpr float LEAST_SLOPE = 0.001f;

    struct Stage {
        uint64_t number = 0;
        std::unique_ptr<ModelStage> stage;
    };

    // By their slots. The number of a model has the slot of its stage.
    static std::vector<Stage> s_stages;
    static void (*s_told)(uint64_t model, uint32_t what, int32_t keyBone);

    // ---- The numbers

    // Those of the client are not counted.
    static size_t CountModels() {
        size_t count = 0;

        for (const Stage& stage : s_stages) {
            count += stage.stage ? stage.stage->GetCount() : 0;
        }

        return count;
    }

    static void Refresh() {
        g_stagesHaveModels = std::ranges::any_of(s_stages, [](const Stage& stage) { return stage.stage && stage.stage->HasModels(); });
    }

    static ModelStage* StageAt(size_t slot) {
        return slot < s_stages.size() ? s_stages[slot].stage.get() : nullptr;
    }

    static ModelStage* InSlot(uint64_t number) {
        ModelStage* const stage = OnMainThread() ? StageAt(NumberSlot(number)) : nullptr;
        return stage && stage->HasFrame() ? stage : nullptr;
    }

    static ModelStage* FindStage(uint64_t number) {
        ModelStage* const stage = InSlot(number);
        return stage && s_stages[NumberSlot(number)].number == number ? stage : nullptr;
    }

    static ModelStage* StageOf(uint64_t model) {
        ModelStage* const stage = InSlot(model);
        return stage && stage->Has(model) ? stage : nullptr;
    }

    // ---- What is given

    static bool AreFinite(std::initializer_list<float> numbers) {
        return std::ranges::all_of(numbers, [](float number) { return std::isfinite(number); });
    }

    static bool AreNear(std::initializer_list<float> coordinates) {
        return std::ranges::all_of(coordinates, [](float coordinate) { return std::fabs(coordinate) <= EXT_STAGE_FARTHEST; });
    }

    static bool IsCamera(const ext_stage_camera& camera) {
        if (camera.struct_size < sizeof(ext_stage_camera) || !AreFinite({ camera.roll, camera.field_of_view, camera.near_clip, camera.far_clip })) {
            return false;
        }

        if (!AreNear({ camera.x, camera.y, camera.z, camera.target_x, camera.target_y, camera.target_z })) {
            return false;
        }

        const float aside = std::hypot(camera.target_x - camera.x, camera.target_y - camera.y);
        const float away = std::hypot(aside, camera.target_z - camera.z);
        return away >= NEAREST_TARGET && aside >= away * LEAST_SLOPE && camera.field_of_view >= 0.01f && camera.field_of_view <= 3.0f && camera.near_clip > 0.0f && camera.near_clip < camera.far_clip;
    }

    static bool IsPlace(const ext_stage_place& place) {
        return place.struct_size >= sizeof(ext_stage_place) && !(place.flags & ~EXT_STAGE_HIDDEN) && !place.reserved && AreNear({ place.x, place.y, place.z }) && AreFinite({ place.yaw, place.pitch, place.roll, place.alpha })
            && place.scale >= EXT_STAGE_SMALLEST && place.scale <= EXT_STAGE_LARGEST;
    }

    static bool IsAnimation(const ext_stage_animation& what) {
        // A time is counted with a sign, from the moment at which it would have started.
        const bool isSpeed = what.speed == 0.0f || (what.speed >= 0.01f && what.speed <= 100.0f && static_cast<double>(what.start) / what.speed <= INT32_MAX / 2);
        // Two are numbers of 16 bits in the files.
        return what.struct_size >= sizeof(ext_stage_animation) && what.animation >= -1 && what.animation <= UINT16_MAX && what.variation >= -1 && what.variation <= UINT16_MAX && what.key_bone >= -1 && what.start <= INT32_MAX && isSpeed
            && !(what.flags & ~(EXT_STAGE_BLEND | EXT_STAGE_ONCE)) && (what.animation != -1 || what.key_bone != -1);
    }

    static bool AreClothes(const ext_stage_clothes& clothes) {
        static_assert(std::size(ext_stage_clothes().items) == CharacterOutfit::SLOTS.size() && std::size(ext_stage_clothes().weapons) == CharacterClothes::WEAPON_SLOTS.size());

        if (clothes.struct_size < sizeof(ext_stage_clothes)) {
            return false;
        }

        for (size_t i = 0; i < CharacterClothes::WEAPON_SLOTS.size(); i++) {
            const uint32_t type = clothes.weapons[i].inventory_type;

            if (type >= INVTYPE_COUNT || (type == INVTYPE_SHIELD && CharacterClothes::WEAPON_SLOTS[i] != INVSLOT_OFFHAND)) {
                return false;
            }
        }

        return true;
    }

    static uint32_t KeyBoneOf(int32_t keyBone) {
        return keyBone == -1 ? M2_KEY_BONE_NONE : static_cast<uint32_t>(keyBone);
    }

    // The name of its file, empty when it has none the client can open.
    static std::string FileOf(const ext_stage_model& what) {
        if (what.file) {
            const std::string name = what.file;
            return name.size() < FILE_NAME_SIZE ? name : std::string();
        }

        char name[FILE_NAME_SIZE];
        return what.file_id && WorldFileNames::Find(what.file_id, "m2", name, sizeof(name)) ? name : std::string();
    }

    static C44Matrix MatrixOf(const ext_stage_place& place) {
        C44Matrix matrix;
        matrix.RotateAroundZ(place.yaw);
        matrix.RotateAroundY(place.pitch);
        matrix.RotateAroundX(place.roll);
        matrix.Scale(place.scale);
        matrix.d0 = place.x;
        matrix.d1 = place.y;
        matrix.d2 = place.z;
        return matrix;
    }

    // ---- The table

    // The frame of the screen where a character is made, while it is shown.
    static CSimpleModelFFX* AsCreationFrame(CSimpleFrame& frame) {
        CSimpleModelFFX* const creation = CCharacterCreation::m_charCustomizeFrame;
        return creation == &frame && creation->IsVisible() && !creation->GetStage() ? creation : nullptr;
    }

    // Null for a frame that cannot show a stage, or shows something already.
    static CSimpleModel* AsEmptyFrame(CSimpleFrame& frame) {
        // The kinds made from it put a model there themselves.
        CSimpleModel* const model = typeid(frame) == typeid(CSimpleModel) ? static_cast<CSimpleModel*>(&frame) : nullptr;
        return model && !model->m_model && !model->GetStage() ? model : nullptr;
    }

    static int ApiOpen(uint64_t frame, uint64_t* stage) {
        CSimpleFrame* const found = WidgetFrame(frame);

        if (!stage || !found) {
            return 0;
        }

        CSimpleModelFFX* const creation = AsCreationFrame(*found);
        CSimpleModel* const model = creation ? creation : AsEmptyFrame(*found);

        if (!model) {
            return 0;
        }

        auto place = std::ranges::find_if(s_stages, [](const Stage& other) { return !other.stage || !other.stage->HasFrame(); });

        if (place == s_stages.end()) {
            if (s_stages.size() == EXT_STAGES_MOST) {
                return 0;
            }

            place = s_stages.emplace(s_stages.end());
        }

        const size_t slot = static_cast<size_t>(place - s_stages.begin());
        place->number = NewNumber(slot);

        if (creation) {
            const uint64_t background = NewNumber(slot);
            place->stage = std::make_unique<ModelStage>(*creation, background, NewNumber(slot));
        } else {
            place->stage = std::make_unique<ModelStage>(*model);
        }

        Refresh();
        *stage = place->number;
        return 1;
    }

    static int ApiClose(uint64_t stage) {
        if (!FindStage(stage)) {
            return 0;
        }

        s_stages[NumberSlot(stage)] = {};
        Refresh();
        return 1;
    }

    static int ApiSetCamera(uint64_t stage, const ext_stage_camera* camera) {
        ModelStage* const found = FindStage(stage);

        if (!found || !camera || !IsCamera(*camera)) {
            return 0;
        }

        found->SetCamera({
            .position = C3Vector(camera->x, camera->y, camera->z),
            .target = C3Vector(camera->target_x, camera->target_y, camera->target_z),
            .roll = std::remainder(camera->roll, 2.0f * std::numbers::pi_v<float>),
            .fieldOfView = camera->field_of_view,
            .nearClip = camera->near_clip,
            .farClip = camera->far_clip,
        });
        return 1;
    }

    static bool AddTo(ModelStage& stage, const ext_stage_model& what, uint64_t number) {
        if (what.display) {
            const std::unique_ptr<ModelOutfit> outfit = what.outfit && what.outfit->display == what.display ? OutfitOf(*what.outfit) : nullptr;
            return (!what.outfit || outfit) && stage.AddDisplay(number, what.display, outfit ? &outfit->outfit : nullptr);
        }

        const std::string file = what.outfit ? std::string() : FileOf(what);

        if (file.empty()) {
            return false;
        }

        stage.AddFile(number, file.c_str());
        return true;
    }

    static int ApiAdd(uint64_t stage, const ext_stage_model* what, uint64_t* model) {
        ModelStage* const found = FindStage(stage);

        if (!found || !what || !model || what->struct_size < sizeof(ext_stage_model) || what->reserved || CountModels() >= EXT_STAGE_MODELS_MOST) {
            return 0;
        }

        const uint64_t number = NewNumber(NumberSlot(stage));

        if (!AddTo(*found, *what, number)) {
            return 0;
        }

        Refresh();
        *model = number;
        return 1;
    }

    static int ApiPlace(uint64_t model, const ext_stage_place* place) {
        ModelStage* const stage = StageOf(model);

        if (!stage || !place || !IsPlace(*place)) {
            return 0;
        }

        return stage->Place(model, {
            .parent = place->parent,
            .point = place->point,
            .matrix = MatrixOf(*place),
            .alpha = std::clamp(place->alpha, 0.0f, 1.0f),
            .isHidden = (place->flags & EXT_STAGE_HIDDEN) != 0,
        });
    }

    static int ApiAnimate(uint64_t model, const ext_stage_animation* what) {
        ModelStage* const stage = StageOf(model);

        if (!stage || !what || !IsAnimation(*what)) {
            return 0;
        }

        const bool isBlended = (what->flags & EXT_STAGE_BLEND) != 0;

        if (what->animation == -1) {
            return stage->Release(model, KeyBoneOf(what->key_bone), isBlended);
        }

        return stage->Animate(model, {
            .keyBone = KeyBoneOf(what->key_bone),
            .id = static_cast<uint16_t>(what->animation),
            .variation = what->variation == -1 ? M2_RANDOM_VARIATION : static_cast<uint32_t>(what->variation),
            .start = what->start,
            .speed = what->speed,
            .isBlended = isBlended,
            .isOnce = (what->flags & EXT_STAGE_ONCE) != 0,
        });
    }

    static int ApiRemove(uint64_t model, uint32_t flags) {
        ModelStage* const stage = StageOf(model);

        if (!stage || (flags & ~EXT_STAGE_LET_END)) {
            return 0;
        }

        const bool isRemoved = stage->Remove(model, (flags & EXT_STAGE_LET_END) != 0);
        Refresh();
        return isRemoved;
    }

    static int ApiSetTold(void (*fn)(uint64_t model, uint32_t what, int32_t keyBone)) {
        if (!OnMainThread()) {
            return 0;
        }

        s_told = fn;
        return 1;
    }

    static int ApiCamera(uint64_t model, uint32_t index, ext_stage_camera* out) {
        ModelStage* const stage = StageOf(model);
        const std::optional<StageCamera> camera = stage && out && out->struct_size >= sizeof(ext_stage_camera) ? stage->CameraOf(model, index) : std::nullopt;

        if (!camera) {
            return 0;
        }

        const C3Vector& eye = camera->position;
        const C3Vector& target = camera->target;
        *out = { out->struct_size, eye.x, eye.y, eye.z, target.x, target.y, target.z, camera->roll, camera->fieldOfView, camera->nearClip, camera->farClip };
        return 1;
    }

    static int ApiPoint(uint64_t model, uint32_t attachment, ext_stage_point* out) {
        ModelStage* const stage = StageOf(model);
        const std::optional<StagePoint> point = stage && out && out->struct_size >= offsetof(ext_stage_point, scale) ? stage->PointOf(model, attachment) : std::nullopt;

        if (!point) {
            return 0;
        }

        // Member by member: a caller of the first form of it has no room for the last.
        out->x = point->position.x;
        out->y = point->position.y;
        out->z = point->position.z;
        out->forward_x = point->forward.x;
        out->forward_y = point->forward.y;
        out->forward_z = point->forward.z;
        out->up_x = point->up.x;
        out->up_y = point->up.y;
        out->up_z = point->up.z;

        if (EXT_TABLE_NEEDS(ext_stage_point, scale) <= out->struct_size) {
            out->scale = point->scale;
        }

        return 1;
    }

    static int ApiSequence(uint64_t model, uint32_t animation, int32_t variation, uint32_t* ms) {
        ModelStage* const stage = StageOf(model);

        if (!stage || !ms || animation > UINT16_MAX || variation < -1 || variation > UINT16_MAX) {
            return 0;
        }

        const std::optional<uint32_t> length = stage->LengthOf(model, static_cast<uint16_t>(animation), variation == -1 ? M2_RANDOM_VARIATION : static_cast<uint32_t>(variation));

        if (!length) {
            return 0;
        }

        *ms = *length;
        return 1;
    }

    static int ApiHasBone(uint64_t model, uint32_t keyBone) {
        ModelStage* const stage = StageOf(model);
        return stage && stage->HasBone(model, keyBone);
    }

    static int ApiClientModel(uint64_t stage, uint32_t which, uint64_t* model) {
        ModelStage* const found = FindStage(stage);

        if (!found || !model || (which != EXT_STAGE_BACKGROUND && which != EXT_STAGE_CHARACTER)) {
            return 0;
        }

        const std::optional<uint64_t> number = found->AskFor(which == EXT_STAGE_BACKGROUND ? ClientModel::Background : ClientModel::Character);

        if (!number) {
            return 0;
        }

        *model = *number;
        return 1;
    }

    static int ApiWear(uint64_t model, const ext_stage_clothes* clothes) {
        ModelStage* const stage = StageOf(model);

        if (!stage || (clothes && !AreClothes(*clothes))) {
            return 0;
        }

        if (!clothes) {
            return stage->Wear(model, nullptr);
        }

        CharacterClothes given;
        std::ranges::copy(clothes->items, given.items.begin());
        std::ranges::transform(clothes->weapons, given.weapons.begin(), [](const ext_stage_weapon& weapon) { return CharacterClothes::Weapon{ weapon.display, weapon.inventory_type }; });
        return stage->Wear(model, &given);
    }

    static int ApiSetBlur(uint64_t stage, const uint64_t* behind, uint32_t count, float strength) {
        ModelStage* const found = FindStage(stage);

        if (!found || (count && !behind) || !std::isfinite(strength) || strength < 0.0f) {
            return 0;
        }

        return found->SetBlur({ behind, count }, std::min(strength, 1.0f));
    }

    // ---- What the client tells

    static uint32_t WhatOf(StageNotice::What what) {
        switch (what) {
            case StageNotice::What::Ready:
                return EXT_STAGE_READY;
            case StageNotice::What::Never:
                return EXT_STAGE_NEVER;
            case StageNotice::What::Gone:
                return EXT_STAGE_GONE;
            default:
                return EXT_STAGE_ENDED;
        }
    }

    static void ToldBody(void* user) {
        const StageNotice& notice = *static_cast<const StageNotice*>(user);
        s_told(notice.model, WhatOf(notice.what), notice.keyBone == M2_KEY_BONE_NONE ? -1 : static_cast<int32_t>(notice.keyBone));
    }

    void StagesWork() {
        for (const Stage& stage : s_stages) {
            if (stage.stage) {
                stage.stage->Update();
            }
        }

        Refresh();

        for (size_t slot = 0, slots = s_stages.size(); slot < slots; slot++) {
            // What the function brings about in this stage is told in the next frame.
            for (size_t left = StageAt(slot) ? StageAt(slot)->GetNoticeCount() : 0; left; left--) {
                // It may open and close stages, take models away, have them play something else and give another function.
                std::optional<StageNotice> notice = StageAt(slot) ? StageAt(slot)->TakeNotice() : std::nullopt;

                if (notice && s_told && (notice->what == StageNotice::What::Gone || StageOf(notice->model))) {
                    RunFunction("stages", "set_told", ToldBody, &*notice);
                }
            }
        }
    }

    void StagesContextClosed() {
        s_stages.clear();
        Refresh();
    }

    void StagesForget() {
        StopServing();
        s_told = nullptr;
        StagesContextClosed();
    }

    const ext_stages_api g_stages = {
        sizeof(ext_stages_api),
        EXT_STAGES_VERSION,
        ApiOpen,
        ApiClose,
        ApiSetCamera,
        ApiAdd,
        ApiPlace,
        ApiAnimate,
        ApiRemove,
        ApiSetTold,
        ApiCamera,
        ApiPoint,
        ApiSequence,
        ApiHasBone,
        ApiClientModel,
        ApiWear,
        ApiSetBlur,
    };
}
