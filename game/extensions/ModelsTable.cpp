#include "game/extensions/Common.h"
#include <algorithm>
#include <cmath>
#include <initializer_list>
#include "engine/models/M2Model.h"
#include "engine/models/PlayedAnimation.h"
#include "game/entities/effects/WorldModels.h"
#include "game/entities/units/Unit.h"

// The table "models": models of an extension in the world. The numbers and what is refused are here; the models themselves are WorldModels.

namespace ExtensionTables {
    static constexpr int DONE = 1;
    static constexpr int NOT_SERVED = 0;

    static void (*s_frame)(void* user);
    static void* s_frameUser;

    // ---- What is given

    static bool AreFinite(std::initializer_list<float> numbers) {
        return std::ranges::all_of(numbers, [](float number) { return std::isfinite(number); });
    }

    static bool AreNear(std::initializer_list<float> coordinates) {
        return std::ranges::all_of(coordinates, [](float coordinate) { return std::fabs(coordinate) <= EXT_MODEL_FARTHEST; });
    }

    static bool IsPlace(const ext_model_place& place) {
        return place.struct_size >= sizeof(ext_model_place) && !place.reserved && AreNear({ place.x, place.y, place.z }) && AreFinite({ place.yaw, place.pitch, place.roll });
    }

    // Two are numbers of 16 bits in the files.
    static bool IsSequence(uint32_t animation, int32_t variation) {
        return animation <= UINT16_MAX && variation >= -1 && variation <= UINT16_MAX;
    }

    static bool IsAnimation(const ext_model_animation& what) {
        return what.struct_size >= sizeof(ext_model_animation) && !what.reserved && IsSequence(what.animation, what.variation) && what.speed >= 0.01f && what.speed <= 100.0f && !(what.flags & ~(EXT_MODEL_BLEND | EXT_MODEL_ONCE));
    }

    static uint32_t VariationOf(int32_t variation) {
        return variation == -1 ? M2_RANDOM_VARIATION : static_cast<uint32_t>(variation);
    }

    // Why a function that is about a model does nothing, or DONE.
    static int CheckModel(uint64_t model) {
        if (!IsInWorld()) {
            return EXT_REFUSED_MOMENT;
        }

        return WorldModels::Has(model) ? DONE : EXT_REFUSED_UNKNOWN;
    }

    static int RefusalOf(WorldModels::PointAnswer answer) {
        switch (answer) {
            case WorldModels::PointAnswer::Found:
                return DONE;
            case WorldModels::PointAnswer::NotLoaded:
                return EXT_REFUSED_NOT_LOADED;
            case WorldModels::PointAnswer::Missing:
                return EXT_REFUSED_MISSING;
            case WorldModels::PointAnswer::Unseen:
                return EXT_REFUSED_UNSEEN;
        }

        return NOT_SERVED;
    }

    // ---- The table

    static int ApiAdd(uint64_t unit, uint32_t display, float scale, uint32_t flags, uint64_t* model) {
        if (model) {
            *model = 0;
        }

        if (!OnMainThread()) {
            return NOT_SERVED;
        }

        if (!model || flags || !(scale >= EXT_MODEL_SMALLEST && scale <= EXT_MODEL_LARGEST)) {
            return EXT_REFUSED_ARGUMENT;
        }

        if (!IsInWorld()) {
            return EXT_REFUSED_MOMENT;
        }

        if (!WorldModels::HasLook(display)) {
            return EXT_REFUSED_UNKNOWN;
        }

        const WOWGUID guid{ unit };

        if (unit && !Unit::Find(guid)) {
            return EXT_REFUSED_NO_UNIT;
        }

        if (WorldModels::Count() >= EXT_MODELS_MOST || (unit && WorldModels::CountOf(guid) >= EXT_MODELS_OF_UNIT)) {
            return EXT_REFUSED_FULL;
        }

        const uint64_t number = NewNumber(0);
        WorldModels::Add(number, guid, display, scale);
        *model = number;
        return DONE;
    }

    static int ApiRemove(uint64_t model) {
        if (!OnMainThread()) {
            return NOT_SERVED;
        }

        if (!WorldModels::Has(model)) {
            return EXT_REFUSED_UNKNOWN;
        }

        WorldModels::Remove(model);
        return DONE;
    }

    static int ApiSeat(uint64_t model, uint32_t attachment, float x, float y, float z) {
        if (!OnMainThread()) {
            return NOT_SERVED;
        }

        if (!AreNear({ x, y, z })) {
            return EXT_REFUSED_ARGUMENT;
        }

        if (const int answer = CheckModel(model); answer != DONE) {
            return answer;
        }

        if (!WorldModels::UnitOf(model)) {
            return EXT_REFUSED_NO_UNIT;
        }

        WorldModels::Seat(model, attachment, C3Vector(x, y, z));
        return DONE;
    }

    static int ApiPlace(uint64_t model, const ext_model_place* place) {
        if (!OnMainThread()) {
            return NOT_SERVED;
        }

        if (!place || !IsPlace(*place)) {
            return EXT_REFUSED_ARGUMENT;
        }

        if (const int answer = CheckModel(model); answer != DONE) {
            return answer;
        }

        WorldModels::Put(model, { .position = C3Vector(place->x, place->y, place->z), .yaw = place->yaw, .pitch = place->pitch, .roll = place->roll });
        return DONE;
    }

    static int ApiSetOpacity(uint64_t model, float opacity) {
        if (!OnMainThread()) {
            return NOT_SERVED;
        }

        if (!(opacity >= 0.0f && opacity <= 1.0f)) {
            return EXT_REFUSED_ARGUMENT;
        }

        if (const int answer = CheckModel(model); answer != DONE) {
            return answer;
        }

        WorldModels::SetOpacity(model, opacity);
        return DONE;
    }

    static int ApiAnimate(uint64_t model, const ext_model_animation* what) {
        if (!OnMainThread()) {
            return NOT_SERVED;
        }

        if (!what || !IsAnimation(*what)) {
            return EXT_REFUSED_ARGUMENT;
        }

        if (const int answer = CheckModel(model); answer != DONE) {
            return answer;
        }

        WorldModels::Animate(model, {
            .id = static_cast<uint16_t>(what->animation),
            .variation = VariationOf(what->variation),
            .speed = what->speed,
            .isBlended = (what->flags & EXT_MODEL_BLEND) != 0,
            .isOnce = (what->flags & EXT_MODEL_ONCE) != 0,
        });
        return DONE;
    }

    static int ApiLength(uint64_t model, uint32_t animation, int32_t variation, uint32_t* ms) {
        if (!OnMainThread()) {
            return NOT_SERVED;
        }

        if (!ms || !IsSequence(animation, variation)) {
            return EXT_REFUSED_ARGUMENT;
        }

        if (const int answer = CheckModel(model); answer != DONE) {
            return answer;
        }

        const WorldModels::Length length = WorldModels::LengthOf(model, static_cast<uint16_t>(animation), VariationOf(variation));
        *ms = length.ms;
        return RefusalOf(length.answer);
    }

    static int ApiState(uint64_t model, ext_model_state* out) {
        if (!OnMainThread()) {
            return NOT_SERVED;
        }

        if (!out || out->struct_size < sizeof(ext_model_state)) {
            return EXT_REFUSED_ARGUMENT;
        }

        if (const int answer = CheckModel(model); answer != DONE) {
            return answer;
        }

        const WorldModels::State state = WorldModels::StateOf(model);
        out->what = state.what == WorldModels::State::What::Ready ? EXT_MODEL_READY : state.what == WorldModels::State::What::Never ? EXT_MODEL_NEVER : EXT_MODEL_LOADING;
        out->flags = (state.isSeated ? EXT_MODEL_SEATED : 0u) | (state.hasNoSeat ? EXT_MODEL_NO_SEAT : 0u) | (state.isEnded ? EXT_MODEL_ENDED : 0u) | (state.isDrawn ? EXT_MODEL_DRAWN : 0u);
        out->animation = state.animation;
        return DONE;
    }

    static int ApiPoint(uint64_t unit, uint32_t attachment, ext_model_place* out) {
        if (!OnMainThread()) {
            return NOT_SERVED;
        }

        if (!out || out->struct_size < sizeof(ext_model_place)) {
            return EXT_REFUSED_ARGUMENT;
        }

        if (!IsInWorld()) {
            return EXT_REFUSED_MOMENT;
        }

        const Unit found = Unit::Find(WOWGUID{ unit });

        if (!found) {
            return EXT_REFUSED_NO_UNIT;
        }

        WorldModels::Place place;
        const WorldModels::PointAnswer answer = WorldModels::FindPoint(found, attachment, place);

        if (answer == WorldModels::PointAnswer::Found) {
            *out = { out->struct_size, place.position.x, place.position.y, place.position.z, place.yaw, place.pitch, place.roll, 0 };
        }

        return RefusalOf(answer);
    }

    static int ApiUnit(uint64_t unit, ext_model_unit* out) {
        if (!OnMainThread()) {
            return NOT_SERVED;
        }

        if (!out || out->struct_size < sizeof(ext_model_unit)) {
            return EXT_REFUSED_ARGUMENT;
        }

        if (!IsInWorld()) {
            return EXT_REFUSED_MOMENT;
        }

        const Unit found = Unit::Find(WOWGUID{ unit });

        if (!found) {
            return EXT_REFUSED_NO_UNIT;
        }

        const WorldModels::UnitLook look = WorldModels::LookOf(found);
        *out = { out->struct_size, look.feet.x, look.feet.y, look.feet.z, look.yaw, look.height, look.scale, look.opacity };
        return DONE;
    }

    static void CallFrame() {
        if (IsInWorld()) {
            RunFunction("models", "set_frame", s_frame, s_frameUser);
        }
    }

    static int ApiSetFrame(void (*fn)(void* user), void* user) {
        if (!OnMainThread()) {
            return NOT_SERVED;
        }

        s_frame = fn;
        s_frameUser = user;
        WorldModels::SetBeforeDrawn(fn ? &CallFrame : nullptr);
        return DONE;
    }

    void ModelsForget() {
        s_frame = nullptr;
        s_frameUser = nullptr;
        WorldModels::SetBeforeDrawn(nullptr);
        WorldModels::Clear();
    }

    const ext_models_api g_models = {
        .struct_size = sizeof(ext_models_api),
        .version = EXT_MODELS_VERSION,
        .add = ApiAdd,
        .remove = ApiRemove,
        .seat = ApiSeat,
        .place = ApiPlace,
        .set_opacity = ApiSetOpacity,
        .animate = ApiAnimate,
        .length = ApiLength,
        .state = ApiState,
        .point = ApiPoint,
        .unit = ApiUnit,
        .set_frame = ApiSetFrame,
    };
}
