#include "game/spells/MaterialEffects.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <memory>
#include <unordered_map>
#include <utility>
#include <vector>
#include "engine/graphics/SurfaceEffects.h"
#include "engine/graphics/device/CGxDevice.h"
#include "engine/models/M2Model.h"
#include "engine/platform/TimeManager.h"
#include "game/data/Tables.h"
#include "game/data/db2/Curves.h"
#include "game/data/db2/MaterialEffectRows.h"
#include "game/data/db2/SpellVisualRows.h"
#include "game/entities/effects/Effect_C.h"
#include "game/entities/manager/ObjectMgrClient.h"
#include "game/entities/objects/Object_C.h"
#include "game/spells/SpellTextures.h"

namespace {

using MaterialEffects::Answer;
using MaterialEffects::Origin;
using ModernPrograms::ModelCover;
using ModernPrograms::ModelEdgeGlow;
using ModernPrograms::ModelShadowLook;

/// Seconds, but for the curve.
struct Times {
    float delay = 0.0f;
    float fadeIn = 0.0f;
    /// 0: none.
    float duration = 0.0f;
    float fadeOut = 0.0f;
    /// A curve that can be followed; 0: none.
    uint32_t curve = 0;
};

/// What a cover is when it is whole, and how it moves.
struct Cover {
    ModelCover whole;
    float startValue = 0.0f;
    float endValue = 0.0f;
    /// Whole pictures a second.
    std::array<ModernPrograms::Vector2, ModernPrograms::MODEL_COVER_PICTURES> scroll;
    std::array<std::shared_ptr<HTEXTURE__>, ModernPrograms::MODEL_COVER_PICTURES> pictures;
    int32_t attachment = -1;
};

/// The picture of the light over a body: near white, and what counts is its alpha, faint in the middle and stronger toward the edge. No row
/// names it.
constexpr uint32_t BODY_LIGHT_PICTURE = 449495;

struct Effect {
    Origin origin;
    uint32_t type = 0; ///< SpellVisualKitEffectRow::Type
    uint32_t rowId = 0;
    uint32_t priority = 0;
    /// Its place among all that started.
    uint32_t number = 0;
    Times times;
    /// By the type, with a share of 1.
    ModelEdgeGlow glow;
    ModelShadowLook look;
    Cover cover;
    ModernPrograms::ModelBodyLight light;
    std::shared_ptr<HTEXTURE__> lightPicture;

    uint32_t started = 0; ///< on the clock of the frames, in milliseconds
    bool isEnding = false;
    uint32_t ended = 0;
    float shareAtEnd = 0.0f;
};

struct Body {
    std::vector<Effect> effects;
    /// It never moves, and changes in Update alone.
    std::unique_ptr<SurfaceEffects> shown = std::make_unique<SurfaceEffects>();
};

std::unordered_map<uint64_t, Body> s_bodies;
/// The covers of the models of effects.
struct Covered {
    Effect cover;
    /// As that of a body.
    std::unique_ptr<SurfaceEffects> shown = std::make_unique<SurfaceEffects>();
};

std::unordered_map<const CEffect*, Covered> s_models;
/// The records of those that left since the last Update.
std::vector<std::unique_ptr<SurfaceEffects>> s_leaving;
uint32_t s_started = 0;

// ---- What the rows say.

float Number(float value, float most = 1.0e6f) {
    return std::isfinite(value) ? std::clamp(value, -most, most) : 0.0f;
}

/// A time of a row: an hour at most.
float Seconds(float value) {
    return std::max(Number(value, 3600.0f), 0.0f);
}

uint32_t FollowedCurve(uint32_t curveId) {
    return curveId && Curves::IsPlayable(curveId) ? curveId : 0;
}

ModernPrograms::Vector3 ColourOf(uint32_t packed) {
    const auto part = [&](uint32_t shift) { return static_cast<float>(packed >> shift & 0xFF) / 255.0f; };
    return { part(16), part(8), part(0) };
}

Answer Read(const EdgeGlowEffectRow& row, Effect& effect) {
    effect.priority = row.priority;
    effect.times = { Seconds(row.initialDelay), Seconds(row.fadeIn), Seconds(row.duration), Seconds(row.fadeOut), FollowedCurve(row.curveId) };
    effect.glow.colour = { Number(row.glowRed), Number(row.glowGreen), Number(row.glowBlue) };
    effect.glow.power = std::max(Number(row.fresnelCoefficient), 0.0f);
    effect.glow.strength = std::max(Number(row.glowAlpha) * Number(row.glowMultiplier), 0.0f);
    return Answer::Started;
}

Answer Read(const ShadowyEffectRow& row, Effect& effect) {
    effect.priority = row.priority;
    effect.times = { Seconds(row.initialDelay), Seconds(row.fadeInTime), Seconds(row.duration), Seconds(row.fadeOutTime), FollowedCurve(row.curveId) };
    effect.look.middle = ColourOf(row.primaryColor);
    effect.look.middleStrength = Number(row.innerStrength) * Number(row.value);
    effect.look.edge = ColourOf(row.secondaryColor);
    effect.look.edgeStrength = Number(row.outerStrength) * Number(row.value);
    return Answer::Started;
}

Answer Read(const DissolveEffectRow& row, Effect& effect) {
    const TextureBlendSetRow* const set = g_table<TextureBlendSetRow>.Find(static_cast<int32_t>(row.textureBlendSetId));

    if (!set) {
        return Answer::NoRow;
    }

    effect.priority = row.priority;
    effect.times = { 0.0f, Seconds(row.fadeInTime), Seconds(row.duration), Seconds(row.fadeOutTime), FollowedCurve(row.curveId) };
    Cover& cover = effect.cover;
    cover.startValue = Number(row.startValue);
    cover.endValue = Number(row.endValue);
    cover.attachment = row.attachId;
    cover.whole.isLaidOver = (row.flags & DissolveEffectRow::FLAG_LAID_OVER) != 0;
    cover.whole.ramp = std::max(Number(row.ramp), 0.0f);
    cover.whole.lay = row.projectionType;
    cover.whole.edgePower = std::max(Number(row.fresnelIntensity), 0.0f);
    cover.whole.hasEdge = (row.flags & DissolveEffectRow::FLAG_EDGE) != 0;
    cover.whole.edgeColour = { Number(row.edgeRed), Number(row.edgeGreen), Number(row.edgeBlue) };
    cover.whole.edgeAlpha = Number(row.edgeAlpha);
    cover.whole.edgeStrength = Number(row.edgeMultiplier);

    // Chosen: the scale of the row multiplies those of the set, and one of 0, which would lay a single point, counts for none.
    const float scale = Number(row.scale) != 0.0f ? Number(row.scale) : 1.0f;

    for (uint32_t i = 0; i < TextureBlendSetRow::NUM_TEXTURES; i++) {
        cover.whole.pictures[i].scale = { Number(set->scaleU[i]) * scale, Number(set->scaleV[i]) * scale };
        cover.scroll[i] = { Number(set->scrollU[i]), Number(set->scrollV[i]) };

        if (set->textureFile[i]) {
            cover.pictures[i] = SpellTextures::Open(set->textureFile[i]);

            if (!cover.pictures[i]) {
                return Answer::NoPicture;
            }
        }
    }

    for (uint32_t i = 0; i < std::size(set->swizzle); i++) {
        cover.whole.factors[i] = Number(set->modX[i]);
        cover.whole.channels[i] = static_cast<uint8_t>(std::min(set->swizzle[i], 3u));
    }

    return Answer::Started;
}

Answer Read(const SpellProceduralEffectRow& row, Effect& effect) {
    if (row.type != SpellProceduralEffectRow::TYPE_BODY_LIGHT) {
        return Answer::NoTable;
    }

    effect.times = { .fadeIn = Seconds(row.value[0]), .fadeOut = Seconds(row.value[1]) };
    effect.light.amount = std::clamp(Number(row.value[2]), 0.0f, 1.0f);
    // A whole number of 24 bits, which a float holds as it is.
    effect.light.colour = ColourOf(static_cast<uint32_t>(std::max(Number(row.value[3], 16777215.0f), 0.0f)));
    effect.lightPicture = SpellTextures::Open(BODY_LIGHT_PICTURE);
    return effect.lightPicture ? Answer::Started : Answer::NoPicture;
}

template <class Row>
Answer ReadRow(uint32_t rowId, Effect& effect) {
    if (g_table<Row>.NewerRows().empty()) {
        return Answer::NoTable;
    }

    const Row* const row = g_table<Row>.Find(static_cast<int32_t>(rowId));
    return row ? Read(*row, effect) : Answer::NoRow;
}

Answer ReadRow(uint32_t effectType, uint32_t rowId, Effect& effect) {
    switch (effectType) {
        case SpellVisualKitEffectRow::TYPE_EDGE_GLOW:
            return ReadRow<EdgeGlowEffectRow>(rowId, effect);
        case SpellVisualKitEffectRow::TYPE_SHADOWY:
            return ReadRow<ShadowyEffectRow>(rowId, effect);
        case SpellVisualKitEffectRow::TYPE_DISSOLVE:
            return ReadRow<DissolveEffectRow>(rowId, effect);
        case SpellVisualKitEffectRow::TYPE_PROCEDURE:
            return ReadRow<SpellProceduralEffectRow>(rowId, effect);
        default:
            return Answer::NoTable;
    }
}

// ---- How it runs: chosen, as MaterialEffects.h says.

/// Since a time of the clock, in seconds; the clock goes round.
float Since(uint32_t time, uint32_t now) {
    return static_cast<float>(std::max(static_cast<int32_t>(now - time), 0)) * 0.001f;
}

/// How far a fade is after some seconds: a fade that takes no time is over at once.
float Faded(float seconds, float fade) {
    return fade > 0.0f ? std::clamp(seconds / fade, 0.0f, 1.0f) : 1.0f;
}

/// Since its delay is over, in seconds: below 0 before.
float Shown(const Effect& effect, uint32_t now) {
    return Since(effect.started, now) - effect.times.delay;
}

/// Whether its duration is over: it fades out by itself.
bool IsPast(const Effect& effect, uint32_t now) {
    return effect.times.duration > 0.0f && Shown(effect, now) >= effect.times.duration;
}

/// The share before the curve bends it; below 0: the effect is over.
float ShareAt(const Effect& effect, uint32_t now) {
    const float seconds = Shown(effect, now);

    if (!effect.isEnding && !IsPast(effect, now)) {
        return seconds < 0.0f ? 0.0f : Faded(seconds, effect.times.fadeIn);
    }

    const float from = effect.isEnding ? effect.shareAtEnd : Faded(effect.times.duration, effect.times.fadeIn);
    const float gone = Faded(effect.isEnding ? Since(effect.ended, now) : seconds - effect.times.duration, effect.times.fadeOut);
    return gone < 1.0f && from > 0.0f ? from * (1.0f - gone) : -1.0f;
}

/// Whether a unit shows the first one of two of a kind.
bool Before(const Effect& first, const Effect& second) {
    return first.priority != second.priority ? first.priority > second.priority : first.number > second.number;
}

/// Writes the values of an effect that shows into the record.
void ValuesOf(const Effect& effect, uint32_t now, SurfaceEffects& shown) {
    // Below 0 it is over, which only the model of an effect still shows.
    const float plain = std::max(ShareAt(effect, now), 0.0f);
    // Before its delay is over it does not show, whatever the curve starts with.
    const bool waits = Since(effect.started, now) < effect.times.delay;
    const float share = waits ? 0.0f : effect.times.curve ? Number(Curves::At(effect.times.curve, plain)) : plain;

    switch (effect.type) {
        case SpellVisualKitEffectRow::TYPE_EDGE_GLOW:
            if (share > 0.0f && effect.glow.strength > 0.0f) {
                shown.values.glow = effect.glow;
                shown.values.glow->strength *= share * effect.origin.seen;
            }

            break;

        case SpellVisualKitEffectRow::TYPE_SHADOWY:
            if (share > 0.0f) {
                shown.values.look = effect.look;
                shown.values.look->middleStrength *= share * effect.origin.seen;
                shown.values.look->edgeStrength *= share * effect.origin.seen;
            }

            break;

        case SpellVisualKitEffectRow::TYPE_DISSOLVE: {
            const float value = effect.cover.startValue + (effect.cover.endValue - effect.cover.startValue) * share;
            const bool hasEdge = effect.cover.whole.isLaidOver && effect.cover.whole.hasEdge && share > 0.0f;

            if (waits || (value <= 0.0f && !hasEdge)) {
                break;
            }

            ModelCover& cover = shown.values.cover.emplace(effect.cover.whole);
            const float seconds = Shown(effect, now);
            const float seen = cover.isLaidOver ? effect.origin.seen : 1.0f;
            cover.share = std::max(value, 0.0f) * seen;
            cover.edgeStrength *= share * seen;

            for (size_t i = 0; i < cover.pictures.size(); i++) {
                // The pictures repeat: only the part of a whole one counts, and stays exact however long it lasts.
                const auto moved = [&](float scroll) { return static_cast<float>(std::fmod(static_cast<double>(scroll) * seconds, 1.0)); };
                cover.pictures[i].move = { moved(effect.cover.scroll[i].x), moved(effect.cover.scroll[i].y) };
            }

            shown.pictures = effect.cover.pictures;
            shown.attachment = effect.cover.attachment;
            break;
        }

        case SpellVisualKitEffectRow::TYPE_PROCEDURE: {
            const ModernPrograms::Vector3& colour = effect.light.colour;
            const float amount = effect.light.amount * share * effect.origin.seen;

            if (amount > 0.0f && std::max({ colour.x, colour.y, colour.z }) > 0.0f) {
                shown.values.light = { colour, amount };
                shown.lightPicture = effect.lightPicture;
            }

            break;
        }
    }
}

bool IsEndless(const Effect& effect) {
    return effect.times.duration <= 0.0f;
}

/// @return false for one that fades out already, which goes on as it was
bool BeginEnd(Effect& effect, uint32_t now) {
    if (effect.isEnding || IsPast(effect, now)) {
        return false;
    }

    effect.shareAtEnd = ShareAt(effect, now);
    effect.isEnding = true;
    effect.ended = now;
    return true;
}

/// Has the model of a unit drawn with what shows on it, for this frame: CM2Model forgets it with the frame.
void GiveToModel(uint64_t guid, const SurfaceEffects& shown) {
    const CGObject_C* const object = shown.values.IsNone() ? nullptr : ClntObjMgrObjectPtr(WOWGUID{ guid }, TYPE_OBJECT, __FILE__, __LINE__);

    if (object && object->GetModel()) {
        object->GetModel()->SetSurfaceEffects(shown, g_theGxDevicePtr->m_frameCount);
    }
}

void GiveToModel(const CEffect& on, Covered& covered, uint32_t now) {
    *covered.shown = SurfaceEffects();
    ValuesOf(covered.cover, now, *covered.shown);

    if (on.m_model && !covered.shown->values.IsNone()) {
        on.m_model->SetSurfaceEffects(*covered.shown, g_theGxDevicePtr->m_frameCount);
    }
}

bool IsGone(WOWGUID object) {
    return object && !ClntObjMgrObjectPtr(object, TYPE_OBJECT, __FILE__, __LINE__);
}

void UpdateBody(Body& body, uint32_t now) {
    for (Effect& effect : body.effects) {
        if (IsGone(effect.origin.starter)) {
            BeginEnd(effect, now);
        }
    }

    std::erase_if(body.effects, [&](const Effect& effect) { return ShareAt(effect, now) < 0.0f; });
    *body.shown = SurfaceEffects();

    for (const uint32_t type : { SpellVisualKitEffectRow::TYPE_EDGE_GLOW, SpellVisualKitEffectRow::TYPE_SHADOWY, SpellVisualKitEffectRow::TYPE_DISSOLVE, SpellVisualKitEffectRow::TYPE_PROCEDURE }) {
        const Effect* first = nullptr;

        for (const Effect& effect : body.effects) {
            if (effect.type == type && (!first || Before(effect, *first))) {
                first = &effect;
            }
        }

        if (first) {
            ValuesOf(*first, now, *body.shown);
        }
    }
}

} // namespace

bool MaterialEffects::Plays(uint32_t effectType, uint32_t rowId) {
    switch (effectType) {
        case SpellVisualKitEffectRow::TYPE_EDGE_GLOW:
            return !g_table<EdgeGlowEffectRow>.NewerRows().empty();
        case SpellVisualKitEffectRow::TYPE_SHADOWY:
            return !g_table<ShadowyEffectRow>.NewerRows().empty();
        case SpellVisualKitEffectRow::TYPE_DISSOLVE:
            return !g_table<DissolveEffectRow>.NewerRows().empty();
        case SpellVisualKitEffectRow::TYPE_PROCEDURE: {
            const SpellProceduralEffectRow* const row = g_table<SpellProceduralEffectRow>.Find(static_cast<int32_t>(rowId));
            return row && row->type == SpellProceduralEffectRow::TYPE_BODY_LIGHT;
        }
        default:
            return false;
    }
}

Answer MaterialEffects::Start(const CGObject_C* unit, uint32_t effectType, uint32_t rowId, const Origin& origin) {
    Effect effect;
    const Answer answer = ReadRow(effectType, rowId, effect);

    if (answer != Answer::Started) {
        return answer;
    }

    if (IsEndless(effect) && !origin.isEnded) {
        return Answer::NoEnd;
    }

    effect.origin = origin;
    effect.type = effectType;
    effect.rowId = rowId;
    effect.number = ++s_started;
    effect.started = OsGetAsyncTimeMs();

    Body& body = s_bodies[unit->m_obj->m_guid.m_guid];
    std::erase_if(body.effects, [&](const Effect& other) {
        return other.type == effectType && other.rowId == rowId && other.origin.event == origin.event && other.origin.spellId == origin.spellId && other.origin.caster == origin.caster;
    });
    body.effects.push_back(std::move(effect));
    return answer;
}

uint32_t MaterialEffects::End(const CGObject_C* object, const std::function<bool(const Origin&, bool endless)>& isOver) {
    const auto body = s_bodies.find(object->m_obj->m_guid.m_guid);
    uint32_t count = 0;

    if (body == s_bodies.end()) {
        return count;
    }

    const uint32_t now = OsGetAsyncTimeMs();

    for (Effect& effect : body->second.effects) {
        if (isOver(effect.origin, IsEndless(effect)) && BeginEnd(effect, now)) {
            count++;
        }
    }

    return count;
}

Answer MaterialEffects::StartOnModel(const CEffect& effect, uint32_t dissolveId) {
    Covered covered;
    const Answer answer = ReadRow(SpellVisualKitEffectRow::TYPE_DISSOLVE, dissolveId, covered.cover);

    if (answer == Answer::Started) {
        covered.cover.type = SpellVisualKitEffectRow::TYPE_DISSOLVE;
        covered.cover.rowId = dissolveId;
        covered.cover.started = OsGetAsyncTimeMs();
        Gone(effect);
        // The frame that shows the model first may have had its Update already.
        GiveToModel(effect, s_models.emplace(&effect, std::move(covered)).first->second, OsGetAsyncTimeMs());
    }

    return answer;
}

void MaterialEffects::EndOnModel(const CEffect& effect) {
    if (const auto cover = s_models.find(&effect); cover != s_models.end()) {
        BeginEnd(cover->second.cover, OsGetAsyncTimeMs());
    }
}

void MaterialEffects::Gone(const CEffect& effect) {
    if (const auto cover = s_models.find(&effect); cover != s_models.end()) {
        s_leaving.push_back(std::move(cover->second.shown));
        s_models.erase(cover);
    }
}

void MaterialEffects::Update() {
    s_leaving.clear();
    const uint32_t now = OsGetAsyncTimeMs();

    for (auto& [effect, covered] : s_models) {
        GiveToModel(*effect, covered, now);
    }

    for (auto body = s_bodies.begin(); body != s_bodies.end();) {
        UpdateBody(body->second, now);
        GiveToModel(body->first, *body->second.shown);
        body = body->second.effects.empty() ? s_bodies.erase(body) : std::next(body);
    }
}

void MaterialEffects::Gone(const CGObject_C* object) {
    const auto body = s_bodies.find(object->m_obj->m_guid.m_guid);

    if (body != s_bodies.end()) {
        s_leaving.push_back(std::move(body->second.shown));
        s_bodies.erase(body);
    }
}

void MaterialEffects::Clear() {
    s_bodies.clear();
    s_models.clear();
    s_leaving.clear();
}

const SurfaceEffects* MaterialEffects::On(const CGObject_C* object) {
    const auto body = s_bodies.find(object->m_obj->m_guid.m_guid);
    return body != s_bodies.end() && !body->second.shown->values.IsNone() ? body->second.shown.get() : nullptr;
}
