/*
 * An extension host that lets the scripts ask for what the table "drawing" does: DrawingClip(frame, flags),
 * DrawingLevel(frame, level, flags), DrawingSubLevel(region, number) and DrawingCan(), each with the answer of the
 * table. It sees the public headers alone. ExtHostTest gives it tables of its own, ExtTablesTest those of the client.
 */
#include "ext_host_api.h"
#include "ext_tables.h"

static const ext_lua_api* s_lua;
static const ext_interface_api* s_interface;
static const ext_widgets_api* s_widgets;
static const ext_drawing_api* s_drawing;

static int Answer(void* state, int value) {
    s_lua->push_number(state, value);
    return 1;
}

static int Can(void* state, void* user) {
    (void)user;
    return Answer(state, (int)s_drawing->can());
}

static int Clip(void* state, void* user) {
    (void)user;
    return Answer(state, s_drawing->set_clip(s_widgets->from_script(state, 1), (uint32_t)s_lua->to_number(state, 2)));
}

static int Level(void* state, void* user) {
    (void)user;
    return Answer(state, s_drawing->set_level(s_widgets->from_script(state, 1), (int32_t)s_lua->to_number(state, 2), (uint32_t)s_lua->to_number(state, 3)));
}

static int SubLevel(void* state, void* user) {
    (void)user;
    return Answer(state, s_drawing->set_sub_level(s_widgets->from_script(state, 1), (int32_t)s_lua->to_number(state, 2)));
}

int32_t ext_host_start(const ext_host_api* api) {
    if (api->abi != EXT_HOST_ABI || api->struct_size < EXT_HOST_NEEDS(get)) {
        return 0;
    }

    s_lua = (const ext_lua_api*)api->get("lua", EXT_LUA_VERSION);
    s_interface = (const ext_interface_api*)api->get("interface", EXT_INTERFACE_VERSION);
    s_widgets = (const ext_widgets_api*)api->get("widgets", EXT_WIDGETS_VERSION);
    s_drawing = (const ext_drawing_api*)api->get("drawing", EXT_DRAWING_VERSION);

    if (!s_lua || !s_interface || !s_widgets || !s_drawing || s_drawing->struct_size < EXT_TABLE_NEEDS(ext_drawing_api, set_sub_level)) {
        return 0;
    }

    return s_interface->register_function("DrawingCan", Can, 0) && s_interface->register_function("DrawingClip", Clip, 0) && s_interface->register_function("DrawingLevel", Level, 0) && s_interface->register_function("DrawingSubLevel", SubLevel, 0);
}

void ext_host_stop(void) {
}
