#include "game/world/post-effects/Outlines.h"

#include <algorithm>
#include <array>
#include <vector>
#include "engine/console/ConsoleVar.h"
#include "engine/console/Types.h"
#include "engine/graphics/device/CGxDevice.h"
#include "engine/math/Color.h"
#include "engine/math/geometry/CBoundingBox.h"
#include "engine/models/ModelOutlines.h"
#include "game/entities/corpses/Corpses.h"
#include "game/entities/manager/ObjectMgrClient.h"
#include "game/entities/objects/Object_C.h"
#include "game/entities/objects/Types.h"
#include "game/entities/objects/WGUID.h"
#include "game/entities/units/Unit.h"
#include "game/ui/framework/GameUI.h"
#include "game/world/time/FrameTime.h"

namespace {

using ModernPrograms::Vector3;

/// Why an object has a line. It may have several reasons, and shows the strongest one.
enum Reason : uint32_t {
    UNDER_POINTER,
    TARGET,
    USABLE,
    ONESELF,
    REASONS,
};

struct Outlined {
    WOWGUID guid;
    std::array<float, REASONS> strengths = {};
    /// Whether each is there in this frame. The others fade.
    std::array<bool, REASONS> isWanted = {};
};

/// In yards: the programs make a line thinner from 20 on, and no thinner past this.
constexpr float USABLE_REACH = 40.0f;
constexpr size_t MOST_USABLE = 16;
/// After a stop as long as this nothing is left to fade.
constexpr float LONGEST_STEP = 1.0f;
constexpr Vector3 GOLD = { 1.0f, 0.82f, 0.0f };
/// How much of the shape of oneself behind a wall is seen.
constexpr float SHAPE_STRENGTH = 0.5f;

CVar* s_mode;
CVar* s_ofOneself;
CVar* s_shapeOfOneself;
/// By Reason: the seconds a line takes to go.
std::array<CVar*, REASONS> s_fades;

std::vector<Outlined> s_outlined;
std::vector<WOWGUID> s_usable;
uint32_t s_lastTime = 0;

CVar* Add(const char* name, const char* help, const char* value, const CVarLimits& limits) {
    return CVar::Register(name, help, CVAR_FLAGS::CVAR_ARCHIVE, value, nullptr, CATEGORY_GRAPHICS, false, nullptr, false, limits);
}

CGObject_C* Find(const WOWGUID& guid) {
    return ClntObjMgrObjectPtr(guid, TYPE_OBJECT, __FILE__, __LINE__);
}

/// What had the sparkle of loot put on it, by the fields that ask for it.
bool IsUsable(CGObject_C& object) {
    if (object.m_obj->m_type & TYPE_UNIT) {
        return Unit::From(&object).Fields().unitDynamicFlags & UNIT_DYNAMIC_FLAGS::UNIT_DYNFLAG_LOOTABLE;
    }

    if (object.m_obj->m_type & TYPE_CORPSE) {
        return Corpse::From(&object).Fields().IsLootable();
    }

    return object.m_modelFlags & OBJECT_MODEL_FLAGS::OBJECT_MODEL_FLAG_PASSIVE_HIGHLIGHT;
}

bool IsKnownUsable(const WOWGUID& guid) {
    return std::ranges::find(s_usable, guid) != s_usable.end();
}

Vector3 ColourOf(CGObject_C& object) {
    CImVector colour;

    // What a click opens is gold, a dead creature with loot too.
    if (IsKnownUsable(object.m_obj->m_guid) || !object.GetSelectionHighlightColor(&colour)) {
        return GOLD;
    }

    return { static_cast<float>(colour.r) / 255.0f, static_cast<float>(colour.g) / 255.0f, static_cast<float>(colour.b) / 255.0f };
}

void Want(const WOWGUID& guid, Reason reason) {
    auto known = std::ranges::find(s_outlined, guid, &Outlined::guid);

    if (known == s_outlined.end()) {
        s_outlined.push_back({ .guid = guid });
        known = s_outlined.end() - 1;
    }

    known->isWanted[reason] = true;
}

/// Of the pointer and of the target, which the interface marks on the objects while it shows them.
void WantMarked(const WOWGUID& guid, uint32_t mark, Reason reason) {
    const CGObject_C* const object = guid ? Find(guid) : nullptr;

    if (!object || !(object->m_modelFlags & mark)) {
        return;
    }

    // One that does not answer the pointer, or that its data keeps from being shown.
    if ((object->m_obj->m_type & TYPE_GAMEOBJECT) && (!object->CanHighlight() || object->IsHighlightSuppressed())) {
        return;
    }

    Want(guid, reason);
}

void WantUsable(const CGObject_C& player) {
    struct Near {
        WOWGUID guid;
        float distance;
    };
    std::vector<Near> usable;
    std::erase_if(s_usable, [](const WOWGUID& guid) {
        CGObject_C* const object = Find(guid);
        return !object || !IsUsable(*object);
    });

    for (const WOWGUID& guid : s_usable) {
        const C3Vector way = Find(guid)->GetPosition() - player.GetPosition();
        const float distance = way.x * way.x + way.y * way.y + way.z * way.z;

        if (distance < USABLE_REACH * USABLE_REACH) {
            usable.push_back({ guid, distance });
        }
    }

    std::ranges::sort(usable, {}, &Near::distance);

    for (size_t i = 0; i < std::min(usable.size(), MOST_USABLE); i++) {
        Want(usable[i].guid, USABLE);
    }
}

/// A line is there at once but for what can be used, which comes as it goes: it may enter the reach at any time.
void Fade(float seconds) {
    for (Outlined& outlined : s_outlined) {
        for (uint32_t reason = 0; reason < REASONS; reason++) {
            const float fade = s_fades[reason] ? s_fades[reason]->m_floatValue : 0.0f;
            const float step = fade > 0.0f ? seconds / fade : 1.0f;
            float& strength = outlined.strengths[reason];
            strength = !outlined.isWanted[reason] ? std::max(strength - step, 0.0f) : reason == USABLE ? std::min(strength + step, 1.0f) : 1.0f;
        }
    }

    std::erase_if(s_outlined, [](const Outlined& outlined) {
        const bool isGone = std::ranges::all_of(outlined.strengths, [](float strength) { return strength <= 0.0f; }) && std::ranges::none_of(outlined.isWanted, [](bool isWanted) { return isWanted; });
        return isGone || !Find(outlined.guid);
    });
}

} // namespace

void Outlines::Register() {
    s_mode = Add("OutlineEngineMode", "Lines around what the pointer is over, the target, and what can be looted or used, by the programs of the newer client: 0 none, 1 on, 2 on and where two of them meet the nearer one keeps its line. At once", "2", CVarLimits::Whole(0, 2));
    s_fades[UNDER_POINTER] = Add("outlineMouseOverFadeDuration", "The seconds a line takes to go once the pointer has left (0-10). At once", "0.9", CVarLimits::Between(0.0f, 10.0f));
    s_fades[TARGET] = Add("outlineSelectionFadeDuration", "The seconds the line of a target takes to go once it is no longer one (0-10). At once", "0.32", CVarLimits::Between(0.0f, 10.0f));
    s_fades[USABLE] = Add("outlineSoftInteractFadeDuration", "The seconds the line of what can be looted or used takes to come and to go (0-10). At once", "0.3", CVarLimits::Between(0.0f, 10.0f));
    s_ofOneself = Add("findYourselfModeOutline", "A line around the character of the player (0-1). At once", "0", CVarLimits::Switch());
    s_shapeOfOneself = Add("occludedSilhouettePlayer", "Where something stands before the character of the player, its shape is seen through it (0-1). At once", "0", CVarLimits::Switch());
}

void Outlines::AddUsable(const WOWGUID& guid) {
    if (!IsKnownUsable(guid)) {
        s_usable.push_back(guid);
    }
}

void Outlines::Draw(const CBoundingBox& viewport) {
    const uint32_t time = FrameTime::s_curTimeMs;
    const float seconds = std::min(static_cast<float>(time - s_lastTime) * 0.001f, LONGEST_STEP);
    s_lastTime = time;
    CGObject_C* const player = s_mode ? Find(ClntObjMgrGetActivePlayer()) : nullptr;

    if (!player) {
        s_outlined.clear();
        return;
    }

    for (Outlined& outlined : s_outlined) {
        outlined.isWanted = {};
    }

    if (s_mode->m_intValue) {
        WantUsable(*player);
        WantMarked(CGGameUI::m_lockedTarget, OBJECT_MODEL_FLAGS::OBJECT_MODEL_FLAG_HIGHLIGHT_OBJSELECTION, TARGET);
        WantMarked(CGGameUI::m_currentObjectTrack, OBJECT_MODEL_FLAGS::OBJECT_MODEL_FLAG_HIGHLIGHT_MOUSEOVER, UNDER_POINTER);
    }

    if (s_ofOneself->m_intValue) {
        Want(player->m_obj->m_guid, ONESELF);
    }

    Fade(seconds);
    std::vector<ModelOutlines::Line> lines;

    if (s_shapeOfOneself->m_intValue) {
        lines.push_back({ player->GetObjectModel(), ColourOf(*player), SHAPE_STRENGTH, OutlineWay::HiddenShape });
    }

    for (const Outlined& outlined : s_outlined) {
        CGObject_C* const object = Find(outlined.guid);
        lines.push_back({ object->GetObjectModel(), ColourOf(*object), *std::ranges::max_element(outlined.strengths), OutlineWay::Around });
    }

    if (lines.empty()) {
        return;
    }

    const CBoundingBox before = g_theGxDevicePtr->m_viewport;
    g_theGxDevicePtr->XformSetViewport(viewport.x.l, viewport.x.h, viewport.y.l, viewport.y.h, viewport.z.l, viewport.z.h);
    ModelOutlines::Draw(lines, s_mode->m_intValue != 1);
    g_theGxDevicePtr->XformSetViewport(before.x.l, before.x.h, before.y.l, before.y.h, before.z.l, before.z.h);
}
