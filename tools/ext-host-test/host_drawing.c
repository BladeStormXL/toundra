/*
 * An extension host that lets the scripts ask for what the table "drawing" does: DrawingClip(frame, flags),
 * DrawingLevel(frame, level, flags), DrawingSubLevel(region, number) and DrawingCan(), each with the answer of the
 * table. From a client whose table goes that far also DrawingPicture(texture, flags, left, top, right, bottom, margin left,
 * top, right, bottom, scale), stock with a scale of 0, and DrawingTurn(texture, turns, x, y); further on
 * DrawingMasks(texture, count, mask, outside x, outside y, mask...), DrawingEffect(texture, grey, sharp, from, to, soft, left,
 * top, right, bottom), stock with a grey under 0, and DrawingOwn(frame, on); then DrawingAnimation(animation, property,
 * target or nil, flags, x, y, columns, rows, frames, four numbers of from, four of to), stock with the property 0, and
 * DrawingGroupEnd(group, flags). The last are DrawingText(text, lines, scale, fade start, fade length), stock with a scale of 0,
 * DrawingLook(widget, flags) and DrawingScale(region, scale), then DrawingCorners(texture, eight numbers), stock without them.
 * It sees the public headers alone. ExtHostTest gives it tables of its own, ExtTablesTest those of the client.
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

static float Number(void* state, int index) {
    return (float)s_lua->to_number(state, index);
}

static int Picture(void* state, void* user) {
    const uint64_t texture = s_widgets->from_script(state, 1);
    ext_drawing_picture picture;
    (void)user;
    picture.struct_size = sizeof(picture);
    picture.flags = (uint32_t)s_lua->to_number(state, 2);
    picture.left = Number(state, 3);
    picture.top = Number(state, 4);
    picture.right = Number(state, 5);
    picture.bottom = Number(state, 6);
    picture.margin_left = Number(state, 7);
    picture.margin_top = Number(state, 8);
    picture.margin_right = Number(state, 9);
    picture.margin_bottom = Number(state, 10);
    picture.scale = Number(state, 11);
    picture.zero = 0;
    return Answer(state, s_drawing->set_picture(texture, picture.scale == 0.0f ? 0 : &picture));
}

static int Turn(void* state, void* user) {
    (void)user;
    return Answer(state, s_drawing->set_turn(s_widgets->from_script(state, 1), Number(state, 2), Number(state, 3), Number(state, 4)));
}

static int Masks(void* state, void* user) {
    ext_drawing_mask masks[EXT_MASKS_MOST + 1];
    const uint32_t count = (uint32_t)s_lua->to_number(state, 2);
    uint32_t i;
    (void)user;

    for (i = 0; i < count && i <= EXT_MASKS_MOST; i++) {
        masks[i].texture = s_widgets->from_script(state, 3 + 3 * (int)i);
        masks[i].outside_x = (uint32_t)s_lua->to_number(state, 4 + 3 * (int)i);
        masks[i].outside_y = (uint32_t)s_lua->to_number(state, 5 + 3 * (int)i);
    }

    return Answer(state, s_drawing->set_masks(s_widgets->from_script(state, 1), masks, count));
}

static int Effect(void* state, void* user) {
    ext_drawing_effect effect;
    (void)user;
    effect.struct_size = sizeof(effect);
    effect.flags = 0;
    effect.grey = Number(state, 2);
    effect.sharp = Number(state, 3);
    effect.angle_from = Number(state, 4);
    effect.angle_to = Number(state, 5);
    effect.angle_soft = Number(state, 6);
    effect.zero = 0;
    effect.soft_left = Number(state, 7);
    effect.soft_top = Number(state, 8);
    effect.soft_right = Number(state, 9);
    effect.soft_bottom = Number(state, 10);
    return Answer(state, s_drawing->set_effect(s_widgets->from_script(state, 1), effect.grey < 0.0f ? 0 : &effect));
}

static int Own(void* state, void* user) {
    (void)user;
    return Answer(state, s_drawing->set_own_drawing(s_widgets->from_script(state, 1), (int)s_lua->to_number(state, 2)));
}

static int Animation(void* state, void* user) {
    ext_drawing_animation change;
    int i;
    (void)user;
    change.struct_size = sizeof(change);
    change.property = (uint32_t)s_lua->to_number(state, 2);
    change.target = s_widgets->from_script(state, 3);
    change.flags = (uint32_t)s_lua->to_number(state, 4);
    change.origin_x = Number(state, 5);
    change.origin_y = Number(state, 6);
    change.columns = (uint32_t)s_lua->to_number(state, 7);
    change.rows = (uint32_t)s_lua->to_number(state, 8);
    change.frames = (uint32_t)s_lua->to_number(state, 9);

    for (i = 0; i < 4; i++) {
        change.from[i] = Number(state, 10 + i);
        change.to[i] = Number(state, 14 + i);
    }

    return Answer(state, s_drawing->set_animation(s_widgets->from_script(state, 1), change.property ? &change : 0));
}

static int GroupEnd(void* state, void* user) {
    (void)user;
    return Answer(state, s_drawing->set_group_end(s_widgets->from_script(state, 1), (uint32_t)s_lua->to_number(state, 2)));
}

static int Text(void* state, void* user) {
    ext_drawing_text text;
    (void)user;
    text.struct_size = sizeof(text);
    text.max_lines = (uint32_t)s_lua->to_number(state, 2);
    text.scale = Number(state, 3);
    text.fade_start = (int32_t)s_lua->to_number(state, 4);
    text.fade_length = (int32_t)s_lua->to_number(state, 5);
    text.flags = 0;
    return Answer(state, s_drawing->set_text(s_widgets->from_script(state, 1), text.scale == 0.0f ? 0 : &text));
}

static int Look(void* state, void* user) {
    (void)user;
    return Answer(state, s_drawing->set_look(s_widgets->from_script(state, 1), (uint32_t)s_lua->to_number(state, 2)));
}

static int Scale(void* state, void* user) {
    (void)user;
    return Answer(state, s_drawing->set_scale(s_widgets->from_script(state, 1), Number(state, 2)));
}

static int Corners(void* state, void* user) {
    float offsets[8];
    int i;
    (void)user;

    for (i = 0; i < 8; i++) {
        offsets[i] = Number(state, 2 + i);
    }

    return Answer(state, s_drawing->set_corners(s_widgets->from_script(state, 1), offsets));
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

    if (!s_interface->register_function("DrawingCan", Can, 0) || !s_interface->register_function("DrawingClip", Clip, 0) || !s_interface->register_function("DrawingLevel", Level, 0) || !s_interface->register_function("DrawingSubLevel", SubLevel, 0)) {
        return 0;
    }

    /* A client whose table ends before these two still has the others. */
    if (s_drawing->struct_size < EXT_TABLE_NEEDS(ext_drawing_api, set_turn)) {
        return 1;
    }

    if (!s_interface->register_function("DrawingPicture", Picture, 0) || !s_interface->register_function("DrawingTurn", Turn, 0)) {
        return 0;
    }

    if (s_drawing->struct_size < EXT_TABLE_NEEDS(ext_drawing_api, set_own_drawing)) {
        return 1;
    }

    if (!s_interface->register_function("DrawingMasks", Masks, 0) || !s_interface->register_function("DrawingEffect", Effect, 0) || !s_interface->register_function("DrawingOwn", Own, 0)) {
        return 0;
    }

    if (s_drawing->struct_size < EXT_TABLE_NEEDS(ext_drawing_api, set_group_end)) {
        return 1;
    }

    if (!s_interface->register_function("DrawingAnimation", Animation, 0) || !s_interface->register_function("DrawingGroupEnd", GroupEnd, 0)) {
        return 0;
    }

    if (s_drawing->struct_size < EXT_TABLE_NEEDS(ext_drawing_api, set_scale)) {
        return 1;
    }

    if (!s_interface->register_function("DrawingText", Text, 0) || !s_interface->register_function("DrawingLook", Look, 0) || !s_interface->register_function("DrawingScale", Scale, 0)) {
        return 0;
    }

    return s_drawing->struct_size < EXT_TABLE_NEEDS(ext_drawing_api, set_corners) || s_interface->register_function("DrawingCorners", Corners, 0);
}

void ext_host_stop(void) {
}
