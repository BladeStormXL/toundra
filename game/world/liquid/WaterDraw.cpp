#include "game/world/liquid/WaterDraw.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <limits>
#include <vector>
#include "engine/base/Status.h"
#include "engine/core/files/SFile2-Core.h"
#include "engine/console/ConsoleVar.h"
#include "engine/console/Types.h"
#include "engine/graphics/device/CGxDevice.h"
#include "engine/graphics/device/WaterRenderer.h"
#include "engine/graphics/device/gpu-resources/CGxBuf.h"
#include "engine/graphics/device/gpu-resources/CGxPool.h"
#include "engine/graphics/device/gpu-resources/CGxTexFlags.h"
#include "engine/graphics/textures/Texture.h"
#include "engine/math/C44Matrix.h"
#include "engine/platform/TimeManager.h"
#include "engine/storm/storm.h"
#include "game/data/Tables.h"
#include "game/data/db2/LiquidRows.h"
#include "game/world/World.h"
#include "game/world/buildings/MapObjDef.h"
#include "game/world/lighting/DayNight.h"
#include "game/world/lighting/DayNight__DNInfo.h"
#include "game/world/lighting/ViewFrame.h"
#include "game/world/liquid/CChunkLiquid.h"
#include "game/world/liquid/Liquid.h"
#include "game/world/liquid/LiquidGeomFactories.h"
#include "game/world/map/CMap.h"
#include "game/world/map/MapDefs.h"
#include "game/world/visibility/MirrorDraw.h"
#include "game/world/visibility/SortTable.h"
#include "game/world/visibility/WorldScene.h"

namespace {

namespace Modern = ModernPrograms;

CVar* s_waterDetail;
CVar* s_reflectionMode;
CVar* s_rippleDetail;
CVar* s_refraction;

/// The names of the pictures of a liquid in its row.
constexpr size_t DEPTH_NAME = 1;
constexpr size_t WAVES_NAME = 2;
constexpr size_t FOAM_NAME = 3;
/// The depth name of the liquids that have the far colour of the rivers at every depth.
constexpr char ONE_COLOUR_NAME[] = "proceduralWmoWaterTex";
/// How sharp the glint of the sun is.
constexpr float GLINT_POWER = 50.0f;
/// The depth byte at which the far colour is whole, as the tables of depths of the client have it (CMap::InitializeLiquidTables): the one
/// of the rivers, and that of the liquids whose first whole number is 1.
constexpr float RIVER_DEPTH = 42.0f;
constexpr float OCEAN_DEPTH = 255.0f;
/// The places of the meshes are counted from a corner of a grid of this many yards, 85 turns: the foam sways by the sine of the place of a vertex,
/// and goes on from one mesh to the next so.
constexpr double PLACE_SIDE = 85.0 * 6.283185307179586;

/** A liquid of the files, as the newer tables have it, with its pictures. */
struct Look {
    uint32_t type = 0;
    uint32_t object = 0;
    /// Not of a liquid these programs do not draw.
    bool isWater = false;
    Modern::WaterLiquid liquid;
    Modern::WaterValues values;
    /// That of buildings.
    bool hasOneColour = false;
    HTEXTURE waves = nullptr;
    HTEXTURE foam = nullptr;
    /// It shows the second picture at the highest level (Reflects).
    bool reflects = false;
};

/// It only grows, until Close: a sheet keeps the place of its own.
std::deque<Look> s_looks;

CVar* Add(const char* name, const char* help, const char* value, const CVarLimits& limits) {
    return CVar::Register(name, help, CVAR_FLAGS::CVAR_ARCHIVE, value, nullptr, CATEGORY_GRAPHICS, false, nullptr, false, limits);
}

WaterRenderer* Renderer() {
    return g_theGxDevicePtr ? g_theGxDevicePtr->Water() : nullptr;
}

Modern::WaterSettings ReadSettings() {
    const auto level = [](const CVar* var) { return static_cast<uint32_t>(var->m_intValue); };
    Modern::WaterSettings settings;
    settings.waterDetail = level(s_waterDetail);
    settings.reflectionMode = level(s_reflectionMode);
    settings.rippleDetail = level(s_rippleDetail);
    settings.refraction = level(s_refraction);
    return settings;
}

/// For a player without the programs the settings of this water mean nothing.
bool IsWanted() {
    return s_waterDetail && s_waterDetail->m_intValue > 0 && CMap::DrawsNewer() && Renderer() && Renderer()->HasPrograms();
}

bool Exists(const char* path) {
    SFileImpl* file = nullptr;

    if (!path[0] || !SFileOpenFile(path, &file)) {
        return false;
    }

    SFileCloseFile(file);
    return true;
}

/// A picture that repeats, null for a name that is no file.
HTEXTURE OpenPicture(const char* name) {
    if (!Exists(name)) {
        return nullptr;
    }

    CStatus status;
    return TextureCreate(name, CGxTexFlags(GxTex_LinearMipLinear, 1, 1, 0, 0, 0, 1, 0, 0, 0), &status, 0);
}

/// @param row  null for a liquid the newer tables do not have
Modern::LiquidKind KindOf(const LiquidTypeRow* row) {
    const LiquidMaterialRow* const material = row ? g_table<LiquidMaterialRow>.Find(row->materialId) : nullptr;
    return material ? Modern::KindOfLiquid({ row->materialId, material->flags, static_cast<uint32_t>(material->vertexFormat), row->texture[DEPTH_NAME] }) : Modern::LiquidKind::Other;
}

/**
 * Whether a sheet reflects what stands around it, thing by thing, where the others mirror what is on the screen.
 *
 * Deduced, not known: from the column of that name, and from the still image in a sea whose sheets name no row. A sheet that names one does
 * what it says, one that names none reflects where it is a sea.
 *
 * @param object  its row of LiquidObject, 0 for none
 */
bool Reflects(const Modern::WaterLiquid& liquid, uint32_t object) {
    const LiquidObjectRow* const row = object ? g_table<LiquidObjectRow>.Find(object) : nullptr;
    return row ? row->reflection != 0 : liquid.kind == Modern::LiquidKind::Ocean;
}

/// Reads a liquid from the rows of the newer files: those of the 3.3.5 files say nothing of its waves.
Look ReadLook(uint32_t type, uint32_t object) {
    Look look;
    look.type = type;
    look.object = object;
    const LiquidTypeRow* const row = g_table<LiquidTypeRow>.FindNewer(type);
    look.liquid.kind = KindOf(row);

    if (look.liquid.kind == Modern::LiquidKind::Other) {
        return look;
    }

    look.waves = OpenPicture(row->texture[WAVES_NAME]);
    look.isWater = look.waves != nullptr;

    if (!look.isWater) {
        return look;
    }

    look.foam = OpenPicture(row->texture[FOAM_NAME]);
    std::copy_n(row->floats, look.liquid.numbers.size(), look.liquid.numbers.begin());
    look.values.glintPower = GLINT_POWER;
    look.values.wavesOfRow = true;
    look.hasOneColour = SStrCmpI(row->texture[DEPTH_NAME], ONE_COLOUR_NAME, STORM_MAX_STR) == 0;
    look.values.fullDepth = row->ints[0] == 1 ? OCEAN_DEPTH : RIVER_DEPTH;

    if (const LiquidObjectRow* const flow = object ? g_table<LiquidObjectRow>.Find(object) : nullptr) {
        look.liquid.flowDirection = flow->flowDirection;
        look.liquid.flowSpeed = flow->flowSpeed;
    }

    look.reflects = Reflects(look.liquid, object);

    return look;
}

Look& FindLook(uint32_t type, uint32_t object) {
    const auto found = std::ranges::find_if(s_looks, [&](const Look& look) { return look.type == type && look.object == object; });
    return found != s_looks.end() ? *found : s_looks.emplace_back(ReadLook(type, object));
}

/// The corner of the grid of places next to a place of the world.
float PlaceOf(float value) {
    return static_cast<float>(std::round(value / PLACE_SIDE) * PLACE_SIDE);
}

/** A mesh of water on the card, and what draws it. */
class Sheet : public Liquid::ISheet {
    public:
    /// @param place  from the space of the vertices to the world
    /// @param isOpen  it is under the sky
    Sheet(const Look& look, const C44Matrix& place, bool isOpen = true) : m_look(look), m_place(place), m_isOpen(isOpen) {}
    virtual ~Sheet() { this->Sheet::Purge(); }

    void Release() override { delete this; }
    void Purge() override;

    /// Has its mesh on the card. @return false without cells or without memory
    bool Build();

    const Look& Kind() const { return this->m_look; }
    const C44Matrix& Place() const { return this->m_place; }
    /// The heights of the world it lies between.
    float Lowest() const { return this->m_bounds.lowest.z; }
    float Highest() const { return this->m_bounds.highest.z; }
    /// Where it is in the world, once Build said yes.
    const ReflectingSheet& Bounds() const { return this->m_bounds; }
    bool IsOpen() const { return this->m_isOpen; }
    /// OpenWater::pieces.
    std::span<const ReflectingSheet> Pieces() const { return this->m_pieces; }
    /// SetMirroring had it in this frame.
    bool Mirrors() const { return this->m_mirrorsIn == g_theGxDevicePtr->m_frameCount; }
    /// Or in the one before.
    bool Mirrored() const { return this->m_mirrorsIn >= 0 && g_theGxDevicePtr->m_frameCount - this->m_mirrorsIn <= 1; }
    void SetMirrors() { this->m_mirrorsIn = g_theGxDevicePtr->m_frameCount; }
    CGxBuf* Vertices() const { return this->m_vertices; }
    CGxBuf* Indices() const { return this->m_indices; }
    uint32_t IndexCount() const { return this->m_indexCount; }

    protected:
    /// Writes the mesh to two empty lists: three indices a triangle, 16 bits at most.
    virtual void Fill(std::vector<Modern::WaterVertex>& vertices, std::vector<uint16_t>& indices) const = 0;

    private:
    void FindPieces(std::span<const Modern::WaterVertex> vertices, std::span<const uint16_t> indices);

    const Look& m_look;
    const C44Matrix m_place;
    const bool m_isOpen;
    int32_t m_mirrorsIn = -1;
    CGxPool* m_vertexPool = nullptr;
    CGxPool* m_indexPool = nullptr;
    CGxBuf* m_vertices = nullptr;
    CGxBuf* m_indices = nullptr;
    uint32_t m_indexCount = 0;
    /// Its liquid has no cell: nothing to make again each frame.
    bool m_isEmpty = false;
    ReflectingSheet m_bounds;
    std::vector<ReflectingSheet> m_pieces;
};

/// The matrix that moves alone.
C44Matrix MoveTo(const C3Vector& place) {
    C44Matrix matrix;
    matrix.Translate(place);
    return matrix;
}

/** The liquids of a batch of chunks. Its vertices are counted from a corner of the grid of places. */
class GroundWater final : public Sheet {
    public:
    GroundWater(const Look& look, std::span<CChunkLiquid* const> liquids) : GroundWater(look, liquids, CornerOf(liquids.front()->topLeftCoords)) {}

    protected:
    void Fill(std::vector<Modern::WaterVertex>& vertices, std::vector<uint16_t>& indices) const override;

    private:
    GroundWater(const Look& look, std::span<CChunkLiquid* const> liquids, const C3Vector& origin) : Sheet(look, MoveTo(origin)), m_values(look.values), m_liquids(liquids.begin(), liquids.end()), m_origin(origin) {}
    static C3Vector CornerOf(const C3Vector& place) { return C3Vector(PlaceOf(place.x), PlaceOf(place.y), 0.0f); }

    const Modern::WaterValues m_values;
    std::vector<CChunkLiquid*> m_liquids;
    C3Vector m_origin;
};

/** The liquid of a group of a building. */
class BuildingWater final : public Sheet {
    public:
    BuildingWater(const Look& look, const Liquid::CMeshGeomFactory& surface, const C44Matrix& place, bool isOpen) : Sheet(look, place, isOpen), m_surface(surface) {}

    protected:
    void Fill(std::vector<Modern::WaterVertex>& vertices, std::vector<uint16_t>& indices) const override;

    private:
    const Liquid::CMeshGeomFactory& m_surface;
};

void Sheet::Purge() {
    if (this->m_vertices) {
        g_theGxDevicePtr->BufDestroy(this->m_vertices);
    }

    if (this->m_indices) {
        g_theGxDevicePtr->BufDestroy(this->m_indices);
    }

    if (this->m_vertexPool) {
        g_theGxDevicePtr->PoolDestroy(this->m_vertexPool);
    }

    if (this->m_indexPool) {
        g_theGxDevicePtr->PoolDestroy(this->m_indexPool);
    }

    this->m_vertices = this->m_indices = nullptr;
    this->m_vertexPool = this->m_indexPool = nullptr;
    this->m_indexCount = 0;
    this->m_isEmpty = false;
}

constexpr float FARTHEST = std::numeric_limits<float>::max();
const ReflectingSheet NOWHERE = { C3Vector(FARTHEST, FARTHEST, FARTHEST), C3Vector(-FARTHEST, -FARTHEST, -FARTHEST) };

void Add(ReflectingSheet& sheet, const C3Vector& place) {
    sheet.lowest = C3Vector(std::min(sheet.lowest.x, place.x), std::min(sheet.lowest.y, place.y), std::min(sheet.lowest.z, place.z));
    sheet.highest = C3Vector(std::max(sheet.highest.x, place.x), std::max(sheet.highest.y, place.y), std::max(sheet.highest.z, place.z));
}

void Sheet::FindPieces(std::span<const Modern::WaterVertex> vertices, std::span<const uint16_t> indices) {
    /// Yards between its lowest and its highest from which a sheet has more pieces than one.
    constexpr float SLOPES = 0.1f;
    constexpr uint32_t SIDE = 4;
    const auto& [from, to] = this->m_bounds;

    if (!(to.z - from.z > SLOPES)) {
        this->m_pieces.assign(1, this->m_bounds);
        return;
    }

    this->m_pieces.assign(static_cast<size_t>(SIDE) * SIDE, NOWHERE);
    const auto number = [](float share) { return std::min(static_cast<uint32_t>(std::max(share, 0.0f) * SIDE), SIDE - 1); };

    // A triangle is of the piece its first corner is in.
    for (size_t i = 0; i + 2 < indices.size(); i += 3) {
        ReflectingSheet* piece = nullptr;

        for (const uint16_t index : indices.subspan(i, 3)) {
            const auto& [x, y, z] = vertices[index].place;
            const C3Vector place = C3Vector(x, y, z) * this->m_place;

            if (!piece) {
                piece = &this->m_pieces[number((place.y - from.y) / (to.y - from.y)) * SIDE + number((place.x - from.x) / (to.x - from.x))];
            }

            Add(*piece, place);
        }
    }

    std::erase_if(this->m_pieces, [](const ReflectingSheet& piece) { return piece.lowest.z > piece.highest.z; });
}

bool Sheet::Build() {
    const auto holds = [](const CGxBuf* buffer) { return buffer && buffer->m_hasData && buffer->m_valid; };

    if (this->m_isEmpty || (holds(this->m_vertices) && holds(this->m_indices))) {
        return this->m_indexCount != 0;
    }

    static std::vector<Modern::WaterVertex> s_vertices;
    static std::vector<uint16_t> s_indices;
    s_vertices.clear();
    s_indices.clear();
    this->Fill(s_vertices, s_indices);
    this->m_bounds = NOWHERE;

    // The corners no cell touches are not of the surface.
    for (const uint16_t index : s_indices) {
        const auto& [x, y, z] = s_vertices[index].place;
        Add(this->m_bounds, C3Vector(x, y, z) * this->m_place);
    }

    this->FindPieces(s_vertices, s_indices);
    this->Purge();

    if (s_indices.empty()) {
        this->m_isEmpty = true;
        return false;
    }

    const uint32_t vertexBytes = static_cast<uint32_t>(s_vertices.size() * sizeof(Modern::WaterVertex));
    const uint32_t indexBytes = static_cast<uint32_t>(s_indices.size() * sizeof(uint16_t));
    this->m_vertexPool = g_theGxDevicePtr->PoolCreate(GxPoolTarget_Vertex, GxPoolUsage_Static, static_cast<int32_t>(vertexBytes), GxPoolHintBit_Unk3, "Water_Vertex");
    this->m_indexPool = g_theGxDevicePtr->PoolCreate(GxPoolTarget_Index, GxPoolUsage_Static, static_cast<int32_t>(indexBytes), GxPoolHintBit_Unk3, "Water_Index");
    this->m_vertices = g_theGxDevicePtr->BufCreate(this->m_vertexPool, sizeof(Modern::WaterVertex), static_cast<uint32_t>(s_vertices.size()), 0);
    this->m_indices = g_theGxDevicePtr->BufCreate(this->m_indexPool, sizeof(uint16_t), static_cast<uint32_t>(s_indices.size()), 0);

    const auto fill = [](CGxBuf* buffer, const void* data, uint32_t bytes) {
        char* const to = g_theGxDevicePtr->BufLock(buffer);

        if (!to) {
            return false;
        }

        memcpy(to, data, bytes);
        g_theGxDevicePtr->BufUnlock(buffer, 0);
        buffer->m_hasData = 1;
        return true;
    };

    if (!fill(this->m_vertices, s_vertices.data(), vertexBytes) || !fill(this->m_indices, s_indices.data(), indexBytes)) {
        return false;
    }

    this->m_indexCount = static_cast<uint32_t>(s_indices.size());
    return true;
}

void GroundWater::Fill(std::vector<Modern::WaterVertex>& vertices, std::vector<uint16_t>& indices) const {
    for (const CChunkLiquid* const liquid : this->m_liquids) {
        std::array<float, Modern::GROUND_SHEET_VERTICES> heights;
        std::array<uint8_t, Modern::GROUND_SHEET_VERTICES> depths;
        std::array<uint8_t, Modern::GROUND_SHEET_SIDE * Modern::GROUND_SHEET_SIDE / 8> cells = {};
        Modern::GroundSheet sheet;
        sheet.corner = { liquid->topLeftCoords.x, liquid->topLeftCoords.y };
        sheet.column = static_cast<uint8_t>(liquid->tileBegin.y);
        sheet.row = static_cast<uint8_t>(liquid->tileBegin.x);
        sheet.columns = static_cast<uint8_t>(liquid->tileEnd.y - liquid->tileBegin.y);
        sheet.rows = static_cast<uint8_t>(liquid->tileEnd.x - liquid->tileBegin.x);
        sheet.level = liquid->m_height.l;
        sheet.origin = { this->m_origin.x, this->m_origin.y, this->m_origin.z };
        Modern::WaterMesh mesh;
        uint32_t vertexCount = 0;
        uint32_t indexCount = 0;

        if (!Modern::GroundSheetSize(sheet, vertexCount, indexCount) || vertices.size() + vertexCount > UINT16_MAX) {
            continue;
        }

        for (uint32_t i = 0; i < vertexCount; i++) {
            heights[i] = liquid->FileHeight(i);
            depths[i] = liquid->FileDepth(i);
        }

        for (uint32_t cell = 0; cell < static_cast<uint32_t>(sheet.columns) * sheet.rows; cell++) {
            if (liquid->TileExists(sheet.column + cell % sheet.columns, sheet.row + cell / sheet.columns)) {
                cells[cell / 8] |= static_cast<uint8_t>(1 << cell % 8);
            }
        }

        sheet.heights = std::span(heights).first(vertexCount);
        sheet.depths = std::span(depths).first(vertexCount);
        sheet.cells = cells;
        const size_t firstVertex = vertices.size();
        const size_t firstIndex = indices.size();
        vertices.resize(firstVertex + vertexCount);
        indices.resize(firstIndex + indexCount);

        if (!Modern::BuildGroundSheet(sheet, this->m_values, std::span(vertices).subspan(firstVertex), std::span(indices).subspan(firstIndex), mesh)) {
            mesh = {};
        }

        vertices.resize(firstVertex + mesh.vertices);
        indices.resize(firstIndex + mesh.indices);

        for (uint16_t& index : std::span(indices).subspan(firstIndex)) {
            index = static_cast<uint16_t>(index + firstVertex);
        }
    }
}

void BuildingWater::Fill(std::vector<Modern::WaterVertex>& vertices, std::vector<uint16_t>& indices) const {
    // The coordinates of the game's own water of buildings: four times those of the ground, and the rows of these liquids have sizes four
    // times smaller for it.
    static std::vector<Liquid::MeshCorner> s_corners;
    static std::vector<uint16_t> s_strip;
    this->m_surface.GetSurface(s_corners, s_strip);

    for (const auto& [place, depth] : s_corners) {
        vertices.push_back({ { place.x, place.y, place.z }, { 1.0f, 1.0f, 1.0f, 1.0f }, { place.x * OO_COORD_TO_SUBCHUNK, place.y * OO_COORD_TO_SUBCHUNK }, { 0.0f, std::clamp(depth.y, 0.0f, 1.0f) } });
    }

    for (size_t i = 2; i < s_strip.size(); i++) {
        const uint16_t a = s_strip[i - 2];
        const uint16_t b = s_strip[i - 1];
        const uint16_t c = s_strip[i];

        // Two corners alike join two pieces of the strip.
        if (a != b && b != c && a != c) {
            indices.insert(indices.end(), { a, b, c });
        }
    }
}

Modern::Vector3 Values(const CImVector& colour) {
    return { colour.r / 255.0f, colour.g / 255.0f, colour.b / 255.0f };
}

/// The colours of the light tables at this hour and place, and the one of the sky the water mirrors where the scene has nothing to mirror.
Modern::WaterLight ReadLight() {
    const DayNight::CurrentLight& bands = DayNight::GetInfo()->bands;
    // The middle of the sky: a flat water seen from some way above mirrors about there.
    constexpr size_t MIRRORED_BAND = 2;
    Modern::WaterLight light;
    light.oceanClose = Values(bands.waterColors[0]);
    light.oceanFar = Values(bands.waterColors[1]);
    light.riverClose = Values(bands.waterColors[2]);
    light.riverFar = Values(bands.waterColors[3]);
    light.oceanCloseOpacity = bands.oceanShallowAlpha;
    light.oceanFarOpacity = bands.oceanDeepAlpha;
    light.riverCloseOpacity = bands.waterShallowAlpha;
    light.riverFarOpacity = bands.waterDeepAlpha;
    light.glint = Values(bands.givenSun);
    light.reflected = Values(bands.skyColors[MIRRORED_BAND]);
    return light;
}

/// The place the matrix of the view was made from: a point is a row to the left of it, and it turns and moves alone.
Modern::Vector3 EyeOf(const Modern::Matrix& toView) {
    const std::array<float, 16>& m = toView.m;
    const auto along = [&](size_t axis) { return -(m[12] * m[axis] + m[13] * m[axis + 1] + m[14] * m[axis + 2]); };
    return { along(0), along(4), along(8) };
}

/** A sheet of the view that is drawn now. */
struct Seen {
    Liquid::CInstance* instance = nullptr;
    Sheet* sheet = nullptr;
    float distance = 0.0f;
};

/// Those of the last MakeReady.
std::vector<Seen> s_seen;
/// How many of them could be drawn then.
uint32_t s_readyCount = 0;
/// The frame CopyBeforeFog made them ready in, -1 for none.
int32_t s_copiedIn = -1;

/// From under it these programs only bend what is over it, and the game draws no sky there: its own surface is what is to be seen.
bool IsEyeUnder(const Sheet& sheet, bool isInLiquid) {
    const float eye = CWorldScene::s_activeWorldView.z;
    return eye < sheet.Lowest() || (isInLiquid && eye < sheet.Highest());
}

/**
 * Finds the liquids of the queue these programs may draw, and has the renderer make them ready.
 *
 * @param hasLitFog  they read the grid of the lit fog
 * @return whether one can be drawn
 */
bool MakeReady(Liquid::CRenderer& renderer, bool hasLitFog);

} // namespace

void WaterDraw::Register() {
    s_waterDetail = Add("waterDetail", "With the newer water: 0 for the water of the game, 1 mirrors the colour of the sky alone, 2 and 3 what is on the screen too (0-3)", "3", CVarLimits::Whole(0, 3));
    s_reflectionMode = Add("reflectionMode", "With the newer water: lowers what the water mirrors, on the scale of waterDetail (0-3). 0 mirrors nothing", "3", CVarLimits::Whole(0, 3));
    s_rippleDetail = Add("rippleDetail", "With the newer water: the ripples on the water (0-2). Those of the game are drawn at every level", "2", CVarLimits::Whole(0, 2));
    s_refraction = Add("refraction", "What lies under the water, with the newer water, and behind the particles that bend it is seen bent through them (0-2). 0 for a water nothing is seen through and particles that bend nothing, 1 from a smaller picture", "2", CVarLimits::Whole(0, 2));
}

bool WaterDraw::IsWater(uint32_t type) {
    return KindOf(g_table<LiquidTypeRow>.FindNewer(type)) != Modern::LiquidKind::Other;
}

Liquid::ISheet* WaterDraw::MakeSheet(std::span<CChunkLiquid* const> liquids) {
    if (liquids.empty()) {
        return nullptr;
    }

    const Look& look = FindLook(liquids.front()->fileType, liquids.front()->fileObject);
    return look.isWater ? new GroundWater(look, liquids) : nullptr;
}

Liquid::ISheet* WaterDraw::MakeSheet(uint32_t type, const Liquid::CMeshGeomFactory& surface, const C44Matrix& place, bool isOpen) {
    const Look& look = FindLook(type, 0);
    return look.isWater ? new BuildingWater(look, surface, place, isOpen) : nullptr;
}

namespace {

bool MakeReady(Liquid::CRenderer& renderer, bool hasLitFog) {
    TSGrowableArray<Liquid::CInstance*>& queued = renderer.Blended();
    static std::vector<const Look*> s_looksSeen;
    static std::vector<WaterLook> s_looksDrawn;
    static std::vector<C44Matrix> s_worldPlaces;
    static std::vector<Modern::WaterPlace> s_places;
    static std::vector<WaterPart> s_parts;
    s_seen.clear();
    s_looksSeen.clear();
    s_looksDrawn.clear();
    s_worldPlaces.clear();
    s_places.clear();
    s_parts.clear();
    const C3Vector& eye = CWorldScene::s_activeWorldView;
    const bool isInLiquid = World::SceneCamLiquidStatus(nullptr) != 0;

    for (uint32_t i = 0; i < queued.Count(); i++) {
        Liquid::CInstance* const instance = queued[i];
        // Nobody else makes one.
        Sheet* const sheet = static_cast<Sheet*>(instance->m_sheet);

        if (sheet && sheet->Build() && !IsEyeUnder(*sheet, isInLiquid)) {
            const C3Vector way = instance->m_bounds.c - eye;
            s_seen.push_back({ instance, sheet, way.x * way.x + way.y * way.y + way.z * way.z });
        }
    }

    if (s_seen.empty()) {
        return false;
    }

    std::ranges::stable_sort(s_seen, [](const Seen& a, const Seen& b) { return a.distance > b.distance; });
    const CGxMatrixStack& toView = g_theGxDevicePtr->m_xforms[GxXform_View];
    WaterPicture picture;
    picture.settings = ReadSettings();
    picture.frame = ViewFrame::OfView(toView.m_mtx[toView.m_level]).Frame();
    picture.view.eye = EyeOf(picture.frame.frame.groundToView);
    picture.light = ReadLight();
    picture.moment.time = OsGetAsyncTimeMs() / 1000.0;
    const MirrorReading* const mirror = MirrorDraw::Reading();

    if (mirror) {
        picture.mirror = mirror->picture;
        picture.view.mirror = mirror->groundToView;
    }

    for (const Seen& seen : s_seen) {
        const Look& look = seen.sheet->Kind();
        const C44Matrix& world = seen.sheet->Place();
        WaterPart& part = s_parts.emplace_back();
        part.vertices = seen.sheet->Vertices();
        part.indices = seen.sheet->Indices();
        part.indexCount = seen.sheet->IndexCount();
        part.mirrors = mirror && (mirror->isOfAllWater ? seen.sheet->Mirrors() : look.reflects && mirror->IsOf(seen.sheet->Lowest(), seen.sheet->Highest()));
        part.look = static_cast<uint32_t>(std::ranges::find(s_looksSeen, &look) - s_looksSeen.begin());
        part.place = static_cast<uint32_t>(std::ranges::find(s_worldPlaces, world) - s_worldPlaces.begin());

        if (part.look == s_looksSeen.size()) {
            s_looksSeen.push_back(&look);
            s_looksDrawn.push_back({ look.liquid, look.values, look.hasOneColour, TextureGetGxTex(look.waves, 0, nullptr), look.foam ? TextureGetGxTex(look.foam, 0, nullptr) : nullptr });
        }

        if (part.place == s_worldPlaces.size()) {
            s_worldPlaces.push_back(world);
            const Modern::Vector3& origin = picture.frame.frame.origin;
            Modern::WaterPlace& place = s_places.emplace_back();
            place.toGround.m = { world.a0, world.a1, world.a2, 0.0f, world.b0, world.b1, world.b2, 0.0f, world.c0, world.c1, world.c2, 0.0f, world.d0 - origin.x, world.d1 - origin.y, world.d2 - origin.z, 1.0f };
        }
    }

    picture.looks = s_looksDrawn;
    picture.places = s_places;
    picture.parts = s_parts;
    picture.hasLitFog = hasLitFog;
    s_readyCount = Renderer()->Prepare(picture);
    return s_readyCount != 0;
}

/// Whether those the last MakeReady could draw still can: what they are drawn with is of one submission and one kind of target.
bool AreStillReady() {
    uint32_t count = 0;

    for (uint32_t i = 0; i < s_seen.size(); i++) {
        count += Renderer()->CanDraw(i);
    }

    return count && count == s_readyCount;
}

} // namespace

void WaterDraw::FindReflecting(Liquid::CRenderer& renderer, std::vector<ReflectingSheet>& sheets) {
    TSGrowableArray<Liquid::CInstance*>& queued = renderer.Blended();

    if (!queued.Count() || !IsWanted() || Modern::WantedMirror(ReadSettings()) != Modern::WaterMirror::Scene) {
        return;
    }

    for (uint32_t i = 0; i < queued.Count(); i++) {
        // Nobody else makes one.
        Sheet* const sheet = static_cast<Sheet*>(queued[i]->m_sheet);

        if (sheet && sheet->Kind().reflects && sheet->Build()) {
            sheets.push_back(sheet->Bounds());
        }
    }
}

void WaterDraw::FindAll(Liquid::CRenderer& renderer, std::vector<OpenWater>& waters) {
    if (!IsWanted() || Modern::WantedMirror(ReadSettings()) != Modern::WaterMirror::Scene) {
        return;
    }

    const bool isInLiquid = World::SceneCamLiquidStatus(nullptr) != 0;

    const auto add = [&waters, isInLiquid](const Liquid::CInstance& instance) {
        // Nobody else makes one.
        Sheet* const sheet = static_cast<Sheet*>(instance.m_sheet);

        if (sheet && sheet->IsOpen() && sheet->Build() && !IsEyeUnder(*sheet, isInLiquid)) {
            waters.push_back({ sheet, sheet->Bounds(), sheet->Pieces(), sheet->Mirrored() });
        }
    };

    TSGrowableArray<Liquid::CInstance*>& queued = renderer.Blended();

    for (uint32_t i = 0; i < queued.Count(); i++) {
        add(*queued[i]);
    }

    // Those of buildings are queued later, and have a sheet from the first time they were.
    auto& groups = CWorldScene::sortTable.visMapObjDefGroupLiquidList;

    for (CMapObjDefGroup* group = groups.Head(); CWorld::enables & Enables::Enable_MapObjs && group; group = groups.Next(group)) {
        if (group->liquidInstance) {
            add(*group->liquidInstance);
        }
    }
}

void WaterDraw::SetMirroring(std::span<const OpenWater> waters) {
    for (const OpenWater& water : waters) {
        // Nobody else makes one.
        static_cast<Sheet*>(water.sheet)->SetMirrors();
    }
}

void WaterDraw::CopyBeforeFog(Liquid::CRenderer& renderer) {
    s_copiedIn = -1;

    if (renderer.Blended().Count() && IsWanted() && MakeReady(renderer, true)) {
        Renderer()->CopyScene();
        s_copiedIn = g_theGxDevicePtr->m_frameCount;
    }
}

void WaterDraw::Draw(Liquid::CRenderer& renderer) {
    TSGrowableArray<Liquid::CInstance*>& queued = renderer.Blended();
    const bool wasCopied = s_copiedIn >= 0 && s_copiedIn == g_theGxDevicePtr->m_frameCount;
    s_copiedIn = -1;

    if (!queued.Count() || !IsWanted()) {
        return;
    }

    WaterRenderer& water = *Renderer();

    if (!wasCopied || !AreStillReady()) {
        // What is seen through them has a lit fog already: the surface alone goes without.
        if (!MakeReady(renderer, false)) {
            return;
        }

        water.CopyScene();
    }

    for (uint32_t i = 0; i < s_seen.size(); i++) {
        if (water.CanDraw(i)) {
            s_seen[i].instance->m_queued = 0;
        }
    }

    // What is no longer queued is drawn here.
    uint32_t left = 0;

    for (uint32_t i = 0; i < queued.Count(); i++) {
        if (queued[i]->m_queued) {
            queued[left++] = queued[i];
        }
    }

    queued.SetCount(left);
    water.Draw();
}

void WaterDraw::Close() {
    for (const Look& look : s_looks) {
        for (const HTEXTURE texture : { look.waves, look.foam }) {
            if (texture) {
                TextureClose(texture);
            }
        }
    }

    s_looks.clear();
}
