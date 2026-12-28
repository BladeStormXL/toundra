#pragma once

#include <cstdint>
#include "engine/ui/script/FrameScript.h"
#include "engine/ui/widgets/CSimpleModel.h"
#include "game/extensions/Common.h"
#include "third-party/lua-5.1/src/lua.h"

// How the scenes ask the table "stages".

inline uint64_t WidgetOf(const char* name) {
    lua_State* L = FrameScript_GetContext();
    lua_getfield(L, LUA_GLOBALSINDEX, name);
    const uint64_t widget = ExtensionTables::g_widgets.from_script(L, -1);
    lua_pop(L, 1);
    return widget;
}

inline uint64_t AddFile(uint64_t stage, const char* file) {
    const ext_stage_model what = { .struct_size = sizeof(ext_stage_model), .file_id = 0, .file = file, .outfit = nullptr, .display = 0, .reserved = 0 };
    uint64_t model = 0;
    return ExtensionTables::g_stages.add(stage, &what, &model) ? model : 0;
}

inline uint64_t AddDisplay(uint64_t stage, uint32_t display, const ext_model_outfit* outfit) {
    const ext_stage_model what = { .struct_size = sizeof(ext_stage_model), .file_id = 0, .file = nullptr, .outfit = outfit, .display = display, .reserved = 0 };
    uint64_t model = 0;
    return ExtensionTables::g_stages.add(stage, &what, &model) ? model : 0;
}

inline ext_stage_place At(float x, float y, float z, float yaw = 0.0f, float scale = 1.0f) {
    return { .struct_size = sizeof(ext_stage_place), .flags = 0, .parent = 0, .point = 0, .x = x, .y = y, .z = z, .yaw = yaw, .pitch = 0.0f, .roll = 0.0f, .scale = scale, .alpha = 1.0f, .reserved = 0 };
}

inline ext_stage_place On(uint64_t parent, uint32_t point, float scale = 1.0f) {
    ext_stage_place place = At(0.0f, 0.0f, 0.0f, 0.0f, scale);
    place.parent = parent;
    place.point = point;
    return place;
}

inline bool Put(uint64_t model, const ext_stage_place& place) {
    return ExtensionTables::g_stages.place(model, &place) == 1;
}

inline bool Play(uint64_t model, int32_t animation, uint32_t start, float speed, uint32_t flags = 0, int32_t keyBone = -1) {
    // The first of the variations: the same each time.
    const ext_stage_animation what = { .struct_size = sizeof(ext_stage_animation), .animation = animation, .variation = 0, .key_bone = keyBone, .start = start, .speed = speed, .flags = flags };
    return ExtensionTables::g_stages.animate(model, &what) == 1;
}
