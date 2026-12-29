#include "game/entities/effects/NewerTrails.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <memory>
#include <span>
#include <utility>
#include <windows.h>
#include "engine/blizzard-core/files/SFile2-Core.h"
#include "engine/graphics/device/CGxDevice.h"
#include "engine/graphics/device/FileRibbonRenderer.h"
#include "engine/graphics/device/Gx.h"
#include "engine/graphics/device/WorldRenderer.h"
#include "engine/graphics/device/gpu-resources/CGxBuf.h"
#include "engine/graphics/device/gpu-resources/CGxTex.h"
#include "engine/graphics/device/gpu-resources/CGxTexFlags.h"
#include "engine/graphics/device/gpu-resources/CGxVertexPCT.h"
#include "engine/graphics/device/world-programs/Records.h"
#include "engine/graphics/shader-effects/Types.h"
#include "engine/graphics/textures/Texture.h"
#include "engine/math/C3Vector.h"
#include "engine/math/C44Matrix.h"
#include "engine/models/M2Model.h"
#include "engine/models/M2Scene.h"
#include "engine/models/M2Shared.h"
#include "engine/models/ModelFileParticles.h"
#include "engine/models/ModelFilePrograms.h"
#include "engine/base/HookPoint.h"
#include "engine/base/Status.h"
#include "engine/services/WorldFileNames.h"
#include "engine/storm/storm.h"
#include "game/data/Tables.h"
#include "game/data/db2/RowLists.h"
#include "game/data/db2/WeaponTrailRows.h"
#include "game/entities/effects/WTOBJECT.h"
#include "game/entities/manager/ObjectMgrClient.h"
#include "game/entities/objects/Object_C.h"
#include "game/entities/units/Unit.h"
#include "game/entities/units/UnitAppearance.h"
#include "game/entities/units/UnitKeyBones.h"
#include "game/entities/units/UnitReplacedAnims.h"
#include "game/entities/units/UnitState.h"
#include "game/world/time/FrameTime.h"

namespace {

namespace Modern = ModernPrograms;

constexpr uint32_t HANDS = 2;
/// The hand of a row that means both.
constexpr uint32_t BOTH_HANDS = 2;

/// An edge is kept each hundredth of a second at most, as the ribbons of the trail models of the newer files have them.
constexpr uint32_t EDGE_TIME = 10;
/// The most edges of a strip, and the most strips of a unit: the oldest go first.
constexpr size_t MOST_EDGES = 1024;
constexpr size_t MOST_STRIPS = 16;
/// A look whose strike does not come in this time is forgotten, in milliseconds.
constexpr uint32_t LONGEST_WAIT = 1500;
/// No time of a row is longer, in seconds: what it counts stays far from the end of a whole number of milliseconds.
constexpr float LONGEST_TIME = 600.0f;

/** A texture that is held for as long as this lives. */
class HeldTexture {
    public:
    HeldTexture() = default;
    explicit HeldTexture(HTEXTURE texture) : m_texture(texture) {}
    HeldTexture(HeldTexture&& other) noexcept : m_texture(std::exchange(other.m_texture, nullptr)) {}

    HeldTexture& operator=(HeldTexture&& other) noexcept {
        std::swap(this->m_texture, other.m_texture);
        return *this;
    }

    ~HeldTexture() {
        if (this->m_texture) {
            TextureClose(this->m_texture);
        }
    }

    HTEXTURE Get() const {
        return this->m_texture;
    }

    private:
    HTEXTURE m_texture = nullptr;
};

/// The one place that opens a texture by its file number. Holds nothing when the player's files have none.
HeldTexture OpenTexture(uint32_t file) {
    char path[MAX_PATH] = "";
    WorldFileNames::Find(file, "blp", path, sizeof(path));
    SFileImpl* opened = nullptr;

    if (!SFileOpenFile(path, &opened)) {
        return {};
    }

    SFileCloseFile(opened);
    CStatus status;
    return HeldTexture(TextureCreate(path, CGxTexFlags(GxTex_LinearMipLinear, 1, 1), &status, 0));
}

/** What a trail looks like: shared by its strips. */
struct Look {
    const WeaponTrailRow* row = nullptr;
    /// One or three, as the ribbon programs take them.
    std::array<HeldTexture, Modern::RIBBON_MOST_TEXTURES> textures;
    uint32_t textureCount = 0;
};

struct Edge {
    C3Vector top;
    C3Vector bottom;
    /// When the weapon was there, by the clock of the frames.
    uint32_t time = 0;
};

/** One strip of a trail, on one hand. */
struct Strip {
    std::shared_ptr<const Look> look;
    uint32_t hand = 0;
    int32_t topAttachment = 0;
    int32_t bottomAttachment = 0;
    /// When it begins to take edges, and for how long. In milliseconds, as the others.
    uint32_t start = 0;
    uint32_t duration = 0;
    uint32_t fadeOut = 0;
    float edgeLife = 0.0f;
    /// From the oldest to the newest.
    std::vector<Edge> edges;
    uint32_t frames = 0;
};

/** A look that waits for the animation that gives it its times. */
struct Waiting {
    std::shared_ptr<const Look> look;
    uint32_t since = 0;
};

struct OnUnit {
    WOWGUID unit;
    std::vector<Strip> strips;
    std::vector<Waiting> waiting;
};

std::vector<OnUnit> s_units;

/// The rows of a trail, and those of an animation.
struct Lists {
    RowLists::RowsBy params;
    RowLists::RowsBy models;
};

const Lists& TheLists() {
    static const Lists lists = [] {
        Lists made;
        RowLists::List(g_table<WeaponTrailParamRow>, made.params, [](const WeaponTrailParamRow& row) { return row.trailId; });
        RowLists::List(g_table<WeaponTrailModelRow>, made.models, [](const WeaponTrailModelRow& row) { return row.animationId; });
        return made;
    }();
    return lists;
}

inline uint32_t Now() {
    return FrameTime::s_curTimeMs;
}

inline float Seconds(uint32_t milliseconds) {
    return static_cast<float>(milliseconds) * 0.001f;
}

uint32_t Milliseconds(float seconds) {
    return std::isfinite(seconds) ? static_cast<uint32_t>(std::clamp(seconds, 0.0f, LONGEST_TIME) * 1000.0f + 0.5f) : 0;
}

inline bool IsFinite(const C3Vector& place) {
    return std::isfinite(place.x) && std::isfinite(place.y) && std::isfinite(place.z);
}

inline float Finite(float value, float otherwise) {
    return std::isfinite(value) ? value : otherwise;
}

Unit UnitAt(WOWGUID guid) {
    CGObject_C* const object = ClntObjMgrObjectPtr(guid, TYPE_UNIT, __FILE__, __LINE__);
    return object ? Unit::From(object) : nullptr;
}

std::shared_ptr<const Look> OpenLook(const WeaponTrailRow& row) {
    auto look = std::make_shared<Look>();
    look->row = &row;
    const size_t named = std::ranges::find(row.textureFile, 0u) - std::ranges::begin(row.textureFile);
    look->textureCount = Modern::RibbonTextures(named);

    for (uint32_t i = 0; i < look->textureCount; i++) {
        look->textures[i] = OpenTexture(row.textureFile[i]);

        // The others are masks of each other: with one of them missing it would be another picture.
        if (!look->textures[i].Get()) {
            return nullptr;
        }
    }

    return look;
}

/// Adds the strips of a trail that has rows of its own to a unit. @param timing  whose times and hands they take
void AddStrips(OnUnit& on, const std::shared_ptr<const Look>& look, uint32_t timing) {
    const std::span<const WeaponTrailParamRow> rows = g_table<WeaponTrailParamRow>.NewerRows();

    for (const auto& [trail, place] : RowLists::Of(TheLists().params, timing)) {
        const WeaponTrailParamRow& row = rows[place];

        for (uint32_t hand = 0; hand < HANDS; hand++) {
            if (row.hand != hand && row.hand != BOTH_HANDS) {
                continue;
            }

            Strip strip;
            strip.look = look;
            strip.hand = hand;
            strip.topAttachment = row.topAttachment;
            strip.bottomAttachment = row.bottomAttachment;
            strip.start = Now() + Milliseconds(row.initialDelay);
            strip.duration = Milliseconds(row.duration);
            strip.fadeOut = Milliseconds(row.fadeOutTime);
            strip.edgeLife = Seconds(Milliseconds(row.edgeLifeSpan));

            if (strip.edgeLife > 0.0f && strip.duration) {
                on.strips.push_back(std::move(strip));
            }
        }
    }

    if (on.strips.size() > MOST_STRIPS) {
        on.strips.erase(on.strips.begin(), on.strips.end() - MOST_STRIPS);
    }
}

/// Whether a file number names the model, whose name the tables of names or its number give.
bool IsModel(const CM2Model& model, uint32_t file) {
    char path[MAX_PATH] = "";
    WorldFileNames::Find(file, "m2", path, sizeof(path));
    const char* a = path;
    const char* b = model.m_shared->m_fileName;
    // The extension is .mdx for some who ask, which is the same file.
    const auto plain = [](char letter) { return letter == '/' ? '\\' : static_cast<char>(std::tolower(static_cast<unsigned char>(letter))); };

    for (; *a && *b && *a != '.' && *b != '.'; a++, b++) {
        if (plain(*a) != plain(*b)) {
            return false;
        }
    }

    return *a == *b;
}

/**
 * The trail the strike of an animation has by itself, 0 for none: that of the model that plays it, else that of any model. A model the
 * table does not know takes the first row of the animation: the strike is the same one, and the times of the others are near it.
 */
uint32_t TrailOfAnimation(const CM2Model& model, uint32_t animation) {
    const std::span<const WeaponTrailModelRow> rows = g_table<WeaponTrailModelRow>.NewerRows();
    const auto found = RowLists::Of(TheLists().models, animation);
    uint32_t ofAny = 0;

    for (const auto& [number, place] : found) {
        const WeaponTrailModelRow& row = rows[place];

        if (!row.modelFile) {
            ofAny = ofAny ? ofAny : row.trailId;
        } else if (IsModel(model, row.modelFile)) {
            return row.trailId;
        }
    }

    return ofAny || found.empty() ? ofAny : rows[found.front().second].trailId;
}

/// Gives the looks that wait the times of the strike the unit plays, when it plays one.
HOOK_KEPT // each strip of each frame
void Begin(Unit unit, OnUnit& on) {
    std::erase_if(on.waiting, [](const Waiting& waiting) { return Now() - waiting.since > LONGEST_WAIT; });

    if (on.waiting.empty() || !unit->m_worldModel || !unit->m_worldModel->IsLoaded(0, 0)) {
        return;
    }

    const uint32_t played = Units::GetTorsoSequenceId(unit);
    uint32_t timing = TrailOfAnimation(*unit->m_worldModel, played);

    // What the model plays may stand for another animation it lacks.
    if (!timing) {
        timing = TrailOfAnimation(*unit->m_worldModel, Units::SourceOf(unit, played));
    }

    if (timing) {
        for (const Waiting& waiting : on.waiting) {
            AddStrips(on, waiting.look, timing);
        }

        on.waiting.clear();
    }
}

/// Where one end of the weapon is: an attachment of the unit that takes its place, or a point of the model of the weapon.
HOOK_KEPT // each strip of each frame
bool FindEnd(CGObject_C& body, CM2Model* weapon, int32_t attachment, uint32_t event, C3Vector& place) {
    if (attachment > 0) {
        if (!body.m_worldModel->HasAttachment(static_cast<uint32_t>(attachment))) {
            return false;
        }

        place = body.m_worldModel->GetAttachmentPosition(static_cast<uint32_t>(attachment));
    } else {
        if (!weapon || !weapon->IsLoaded(0, 0) || !weapon->HasEvent(event)) {
            return false;
        }

        place = weapon->GetEventPosition(event);
    }

    return IsFinite(place);
}

HOOK_KEPT // each strip of each frame
void TakeEdge(Unit unit, Strip& strip) {
    const uint32_t now = Now();
    CGObject_C& body = *unit.operator->();
    const bool isPosed = body.m_worldModel && body.m_worldModel->IsLoaded(0, 0) && !(body.m_worldModel->m_runtimeFlags & M2_FLAGS::M2_CULLED);

    if (!isPosed) {
        // It would go on in one straight line from here to where the weapon is seen again.
        strip.edges.clear();
        return;
    }

    // Before its time the difference is far beyond any duration.
    if (now - strip.start > strip.duration) {
        return;
    }

    const bool isDrawn = unit.State().m_appearance->m_sheatheState == WEAPONMODE_NORMALMODE;
    const WTOBJECT* const held = unit.State().m_weapons.m_weaponTrails[strip.hand];
    CM2Model* const weapon = held && isDrawn ? held->m_model : nullptr;
    Edge edge;
    edge.time = now;

    if (!FindEnd(body, weapon, strip.topAttachment, M2_EVENT_ID::WeaponTrailTop_WTT, edge.top) || !FindEnd(body, weapon, strip.bottomAttachment, M2_EVENT_ID::WeaponTrailBottom_WTB, edge.bottom)) {
        return;
    }

    // The newest edge is always where the weapon is. It gives way to the next one until it is old enough to stay.
    if (strip.edges.size() >= 2 && now - strip.edges[strip.edges.size() - 2].time < EDGE_TIME) {
        strip.edges.back() = edge;
    } else {
        strip.edges.push_back(edge);
    }
}

/// How much of a strip shows, from 1 to 0 in the time it fades out in. Without such a time its edges alone go.
HOOK_KEPT // each strip of each frame
float FadeOf(const Strip& strip) {
    const uint32_t end = strip.start + strip.duration;
    const int32_t past = static_cast<int32_t>(Now() - end);

    if (past <= 0 || !strip.fadeOut) {
        return 1.0f;
    }

    return std::max(0.0f, 1.0f - static_cast<float>(past) / static_cast<float>(strip.fadeOut));
}

/// Lets go of the edges at the end of their life, all but the one the last piece leads to. @return whether the strip is over
HOOK_KEPT // each strip of each frame
bool Age(Strip& strip) {
    const uint32_t now = Now();
    const auto isOld = [&](const Edge& edge) { return Seconds(now - edge.time) >= strip.edgeLife; };
    const auto alive = std::ranges::find_if_not(strip.edges, isOld);

    if (alive == strip.edges.end()) {
        strip.edges.clear();
    } else if (alive - strip.edges.begin() > 1) {
        strip.edges.erase(strip.edges.begin(), alive - 1);
    }

    if (strip.edges.size() > MOST_EDGES) {
        strip.edges.erase(strip.edges.begin(), strip.edges.end() - MOST_EDGES);
    }

    const bool hasRun = static_cast<int32_t>(now - strip.start - strip.duration) > 0;
    return hasRun && (strip.edges.empty() || FadeOf(strip) <= 0.0f);
}

/** A strip that is to be drawn in this frame. */
struct Drawn {
    Strip* strip = nullptr;
    float alpha = 1.0f;
    float distance = 0.0f;
};

HOOK_KEPT // each strip of each frame
Modern::Vector3 From(const C3Vector& eye, const C3Vector& place) {
    return { place.x - eye.x, place.y - eye.y, place.z - eye.z };
}

/// How a texture lies on a strip at this moment.
HOOK_KEPT // each strip of each frame
Modern::RibbonLayer LayerOf(const Strip& strip, uint32_t number) {
    const WeaponTrailRow& row = *strip.look->row;
    const float seconds = Seconds(Now() - strip.start);
    const float scrollU = Finite(row.scrollU[number], 0.0f);
    const float scrollV = Finite(row.scrollV[number], 0.0f);
    Modern::RibbonLayer layer;
    layer.scale = { Finite(row.scaleU[number], 1.0f), Finite(row.scaleV[number], 1.0f) };
    // Whole turns show nothing, and a small number is an exact one.
    layer.move = { std::fmod(scrollU * seconds, 1.0f), std::fmod(scrollV * seconds, 1.0f) };
    // What moves goes round. What lies still ends where its picture ends, as the ribbons of the trail models of the newer files.
    layer.clampU = scrollU == 0.0f;
    layer.clampV = scrollV == 0.0f;
    return layer;
}

HOOK_KEPT // each strip of each frame
bool AreTexturesLoaded(const Look& look) {
    return std::ranges::all_of(look.textures, [](const HeldTexture& texture) { return !texture.Get() || TextureIsLoaded(texture.Get()); });
}

/** The strips of a frame, for the ribbon programs of the player's files. */
struct Pass {
    std::vector<FileRibbonDraw> draws;
    std::vector<Modern::RibbonCut> cuts;
    std::vector<Modern::RibbonPiece> pieces;
    std::vector<Modern::RibbonPart> parts;
    std::vector<Modern::RibbonPoint> points;
    std::vector<Strip*> strips;
};

HOOK_KEPT // each strip of each frame
void MakeDraw(Pass& pass, WorldRenderer& world, const Drawn& drawn, const C3Vector& eye) {
    const Look& look = *drawn.strip->look;
    FileRibbonDraw draw;
    draw.look.textures = look.textureCount;
    // As the materials of the trail models of the newer files: blended, tested against the depth, not written to it.
    draw.blend = Modern::ModelBlend::Blended;
    draw.fades = drawn.alpha < CM2Model::WHOLE_ALPHA;

    for (uint32_t i = 0; i < look.textureCount; i++) {
        CGxTex* const texture = TextureGetGxTex(look.textures[i].Get(), 0, nullptr);
        draw.textures[i] = texture ? world.TextureWord(texture) : 0;

        if (!(draw.textures[i] & GXVK_TEXTURE_NUMBER_MASK)) {
            return;
        }

        draw.look.layers[i] = LayerOf(*drawn.strip, i);
    }

    pass.points.clear();

    for (auto edge = drawn.strip->edges.rbegin(); edge != drawn.strip->edges.rend(); ++edge) {
        pass.points.push_back({ { From(eye, edge->top), From(eye, edge->bottom) }, Seconds(Now() - edge->time), { 1.0f, 1.0f, 1.0f, drawn.alpha } });
    }

    Modern::RibbonCut cut;
    cut.firstPiece = static_cast<uint32_t>(pass.pieces.size());
    cut.pieceCount = Modern::MakeRibbonCurve(pass.points, drawn.strip->edgeLife, pass.pieces);

    if (cut.pieceCount) {
        pass.draws.push_back(draw);
        pass.cuts.push_back(cut);
        pass.strips.push_back(drawn.strip);
    }
}

/// @return false when the player has no such programs: the strips are then drawn by the stock ones
HOOK_KEPT // each strip of each frame
bool DrawByFile(const CM2Scene& scene, const C44Matrix& toView, std::span<const Drawn> strips) {
    FileRibbonRenderer* const renderer = g_theGxDevicePtr->FileRibbons();
    WorldRenderer* const world = g_theGxDevicePtr->World();

    // The setting of the particles is theirs too, as for the ribbons of the models.
    if (!renderer || !world || !ModelFileParticles::IsWanted() || !renderer->HasPrograms()) {
        return false;
    }

    if (std::ranges::any_of(strips, [&](const Drawn& drawn) { return renderer->Refuses(drawn.strip->look->textureCount, Modern::ModelBlend::Blended); })) {
        return false;
    }

    Modern::SceneFrame frame;

    if (!renderer->HasFrame() || !ModelFilePrograms::FindFrame(scene, toView, frame)) {
        return true;
    }

    static Pass s_pass;
    s_pass.draws.clear();
    s_pass.cuts.clear();
    s_pass.pieces.clear();
    s_pass.parts.clear();
    s_pass.strips.clear();
    // The places are taken from the eye, so that they are exact far from the middle of the world.
    const C3Vector eye(scene.m_viewInv.d0, scene.m_viewInv.d1, scene.m_viewInv.d2);

    for (const Drawn& drawn : strips) {
        MakeDraw(s_pass, *world, drawn, eye);
    }

    if (s_pass.draws.empty()) {
        return true;
    }

    Modern::CutRibbons(s_pass.pieces, s_pass.cuts, renderer->Room(), s_pass.parts);
    C44Matrix view = scene.m_view;
    view.Translate(eye);
    FileRibbonView ribbons;
    ribbons.toView.m = { view.a0, view.a1, view.a2, view.a3, view.b0, view.b1, view.b2, view.b3, view.c0, view.c1, view.c2, view.c3, view.d0, view.d1, view.d2, view.d3 };
    ribbons.pieces = s_pass.pieces;
    ribbons.parts = s_pass.parts;
    ribbons.draws = s_pass.draws;
    ribbons.cuts = s_pass.cuts;
    renderer->Prepare(ribbons);

    for (uint32_t draw = 0; draw < s_pass.draws.size(); draw++) {
        if (renderer->CanDraw(draw) && renderer->Draw(draw)) {
            s_pass.strips[draw]->frames++;
        }
    }

    return true;
}

/// With the states of the stock effects, in straight pieces. The first of three textures may be the mask of the others: those are left out.
HOOK_KEPT // each strip of each frame
void DrawByStock(const CM2Scene& scene, std::span<const Drawn> strips) {
    const C3Vector eye(scene.m_viewInv.d0, scene.m_viewInv.d1, scene.m_viewInv.d2);
    static std::vector<CGxVertexPCT0> s_vertices;
    g_theGxDevicePtr->XformPushAndSet(GxXform_World, C44Matrix());
    g_theGxDevicePtr->RsPush();
    GxRsSet(GxRs_Culling, 0);
    GxRsSet(GxRs_Fog, 0);
    GxRsSet(GxRs_Lighting, 0);
    GxRsSet(GxRs_BlendingMode, GxBlend_Alpha);
    GxRsSet(GxRs_AlphaRef, 0);
    GxRsSet(GxRs_DepthWrite, 0);
    GxRsSet(GxRs_DepthTest, 1);
    GxRsSet(GxRs_ColorOp0, GxTexOp_Mod);
    GxRsSet(GxRs_AlphaOp0, GxTexOp_Mod);
    g_theGxDevicePtr->RsSet(GxRs_VertexShader, nullptr);
    g_theGxDevicePtr->RsSet(GxRs_PixelShader, nullptr);

    for (const Drawn& drawn : strips) {
        CGxTex* const texture = drawn.strip->look->textureCount == 1 ? TextureGetGxTex(drawn.strip->look->textures[0].Get(), 0, nullptr) : nullptr;

        if (!texture) {
            continue;
        }

        const Modern::RibbonLayer layer = LayerOf(*drawn.strip, 0);
        CImVector colour;
        colour.Set(drawn.alpha, 1.0f, 1.0f, 1.0f);
        s_vertices.clear();

        for (const Edge& edge : drawn.strip->edges) {
            const float u = std::min(Seconds(Now() - edge.time) / drawn.strip->edgeLife, 1.0f) * layer.scale.x + layer.move.x;
            s_vertices.push_back({ edge.top - eye, GxSwizzleColor(colour), { u, layer.move.y } });
            s_vertices.push_back({ edge.bottom - eye, GxSwizzleColor(colour), { u, layer.scale.y + layer.move.y } });
        }

        const uint32_t count = static_cast<uint32_t>(s_vertices.size());
        g_theGxDevicePtr->RsSet(GxRs_Texture0, texture);
        GxTexSetWrap(texture, layer.clampU ? GxTex_Clamp : GxTex_Wrap, layer.clampV ? GxTex_Clamp : GxTex_Wrap);
        CGxBuf* const buffer = g_theGxDevicePtr->BufStream(GxPoolTarget_Vertex, sizeof(CGxVertexPCT0), count);
        GxBufData(buffer, s_vertices.data(), sizeof(CGxVertexPCT0) * count, 0);
        GxPrimVertexPtr(buffer, GxVBF_PCT);
        CGxBatch batch;
        batch.m_primType = GxPrim_TriangleStrip;
        batch.m_start = 0;
        batch.m_count = count;
        batch.m_minIndex = 0;
        batch.m_maxIndex = count - 1;
        g_theGxDevicePtr->Draw(&batch, 0);
        drawn.strip->frames++;
    }

    g_theGxDevicePtr->RsPop();
    GxXformPop(GxXform_World);
}

} // namespace

bool NewerTrails::Has(uint32_t trail) {
    const WeaponTrailRow* const row = g_table<WeaponTrailRow>.Find(trail);
    return row && row->textureFile[0];
}

void NewerTrails::Show(Unit unit, uint32_t trail) {
    if (!unit || !Has(trail)) {
        return;
    }

    const std::shared_ptr<const Look> look = OpenLook(*g_table<WeaponTrailRow>.Find(trail));

    if (!look) {
        return;
    }

    const WOWGUID guid = unit->m_obj->m_guid;
    auto on = std::ranges::find(s_units, guid, &OnUnit::unit);

    if (on == s_units.end()) {
        on = s_units.insert(s_units.end(), OnUnit{ .unit = guid });
    }

    if (!RowLists::Of(TheLists().params, trail).empty()) {
        AddStrips(*on, look, trail);
    } else {
        // A strike has one look: the last one asked for.
        on->waiting.clear();
        on->waiting.push_back({ look, Now() });
    }
}

HOOK_KEPT // each strip of each frame
void NewerTrails::Draw(const CM2Scene& scene) {
    if (s_units.empty()) {
        return;
    }

    const C3Vector eye(scene.m_viewInv.d0, scene.m_viewInv.d1, scene.m_viewInv.d2);
    static std::vector<Drawn> s_drawn;
    s_drawn.clear();

    std::erase_if(s_units, [&](OnUnit& on) {
        const Unit unit = UnitAt(on.unit);

        if (!unit) {
            return true;
        }

        Begin(unit, on);
        std::erase_if(on.strips, [&](Strip& strip) {
            TakeEdge(unit, strip);
            return Age(strip);
        });
        return on.strips.empty() && on.waiting.empty();
    });

    for (OnUnit& on : s_units) {
        const CM2Model* const model = UnitAt(on.unit)->m_worldModel;
        const float seen = model ? std::clamp(Finite(model->m_effectiveAlpha, 1.0f), 0.0f, 1.0f) : 0.0f;

        for (Strip& strip : on.strips) {
            const float alpha = FadeOf(strip) * seen;

            if (strip.edges.size() >= 2 && alpha > 0.0f && AreTexturesLoaded(*strip.look)) {
                s_drawn.push_back({ &strip, alpha, (strip.edges.back().top - eye).Mag() });
            }
        }
    }

    if (s_drawn.empty()) {
        return;
    }

    // What is blended is drawn from the furthest to the nearest.
    std::ranges::stable_sort(s_drawn, std::ranges::greater(), &Drawn::distance);
    const CGxMatrixStack& views = g_theGxDevicePtr->m_xforms[GxXform_View];

    if (!DrawByFile(scene, views.m_mtx[views.m_level], s_drawn)) {
        DrawByStock(scene, s_drawn);
    }
}

void NewerTrails::Clear() {
    s_units.clear();
}

std::vector<NewerTrails::Shown> NewerTrails::ShownOn(WOWGUID unit) {
    std::vector<Shown> shown;

    if (const auto on = std::ranges::find(s_units, unit, &OnUnit::unit); on != s_units.end()) {
        for (const Strip& strip : on->strips) {
            shown.push_back({ strip.look->row->id, strip.hand, false, strip.edges.size(), strip.frames });
        }

        for (const Waiting& waiting : on->waiting) {
            shown.push_back({ .trail = waiting.look->row->id, .waits = true });
        }
    }

    return shown;
}
